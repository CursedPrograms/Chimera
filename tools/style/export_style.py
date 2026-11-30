"""export_style.py - makes Chimera's style-transfer models (ONNX, any picture size) from the original weights.

    python export_style.py WEIGHTS_DIR OUT_DIR

WEIGHTS_DIR holds saved_models.zip (PyTorch's fast-neural-style examples, BSD-3: candy, mosaic, rain_princess,
udnie) and decoder.pth + vgg_normalised.pth (naoto0804/pytorch-AdaIN, MIT). Writes to OUT_DIR:
  style_candy.onnx, style_mosaic.onnx, style_rain_princess.onnx, style_udnie.onnx
        image (1,3,H,W) RGB 0..255 -> image (1,3,H,W) RGB 0..255
  style_adain.onnx
        content (1,3,H,W) RGB 0..1, style (1,3,h,w) RGB 0..1, alpha (1) -> image (1,3,H,W) RGB 0..1
and checks each against PyTorch with ONNX Runtime.
"""
import os
import re
import sys
import zipfile

import numpy as np
import torch
import torch.nn as nn
import torch.nn.functional as F


# ---- fast neural style (pytorch/examples/fast_neural_style/neural_style/transformer_net.py)
class ConvLayer(nn.Module):
    def __init__(self, cin, cout, k, stride):
        super().__init__()
        self.reflection_pad = nn.ReflectionPad2d(k // 2)
        self.conv2d = nn.Conv2d(cin, cout, k, stride)

    def forward(self, x):
        return self.conv2d(self.reflection_pad(x))


class ResidualBlock(nn.Module):
    def __init__(self, c):
        super().__init__()
        self.conv1, self.in1 = ConvLayer(c, c, 3, 1), nn.InstanceNorm2d(c, affine=True)
        self.conv2, self.in2 = ConvLayer(c, c, 3, 1), nn.InstanceNorm2d(c, affine=True)
        self.relu = nn.ReLU()

    def forward(self, x):
        return self.in2(self.conv2(self.relu(self.in1(self.conv1(x))))) + x


class UpsampleConvLayer(nn.Module):
    def __init__(self, cin, cout, k, stride, upsample=None):
        super().__init__()
        self.upsample = upsample
        self.reflection_pad = nn.ReflectionPad2d(k // 2)
        self.conv2d = nn.Conv2d(cin, cout, k, stride)

    def forward(self, x):
        if self.upsample:
            x = F.interpolate(x, mode="nearest", scale_factor=self.upsample)
        return self.conv2d(self.reflection_pad(x))


class TransformerNet(nn.Module):
    def __init__(self):
        super().__init__()
        self.conv1, self.in1 = ConvLayer(3, 32, 9, 1), nn.InstanceNorm2d(32, affine=True)
        self.conv2, self.in2 = ConvLayer(32, 64, 3, 2), nn.InstanceNorm2d(64, affine=True)
        self.conv3, self.in3 = ConvLayer(64, 128, 3, 2), nn.InstanceNorm2d(128, affine=True)
        self.res1, self.res2, self.res3, self.res4, self.res5 = (ResidualBlock(128) for _ in range(5))
        self.deconv1, self.in4 = UpsampleConvLayer(128, 64, 3, 1, upsample=2), nn.InstanceNorm2d(64, affine=True)
        self.deconv2, self.in5 = UpsampleConvLayer(64, 32, 3, 1, upsample=2), nn.InstanceNorm2d(32, affine=True)
        self.deconv3 = ConvLayer(32, 3, 9, 1)
        self.relu = nn.ReLU()

    def forward(self, x):
        h, w = x.shape[2], x.shape[3]
        # stride 2 twice then x2 twice: pad to a multiple of 4 and crop back, so any size comes out the same size
        ph, pw = (4 - h % 4) % 4, (4 - w % 4) % 4
        y = F.pad(x, (0, pw, 0, ph), mode="reflect")
        y = self.relu(self.in1(self.conv1(y)))
        y = self.relu(self.in2(self.conv2(y)))
        y = self.relu(self.in3(self.conv3(y)))
        y = self.res5(self.res4(self.res3(self.res2(self.res1(y)))))
        y = self.relu(self.in4(self.deconv1(y)))
        y = self.relu(self.in5(self.deconv2(y)))
        y = self.deconv3(y)
        return y[:, :, :h, :w].clamp(0, 255)


# ---- AdaIN (naoto0804/pytorch-AdaIN/net.py)
def pad():
    return nn.ReflectionPad2d((1, 1, 1, 1))


def vgg_full():
    L = [nn.Conv2d(3, 3, (1, 1))]
    plan = [(3, 64), (64, 64), "M", (64, 128), (128, 128), "M", (128, 256), (256, 256), (256, 256), (256, 256), "M",
            (256, 512), (512, 512), (512, 512), (512, 512), "M", (512, 512), (512, 512), (512, 512), (512, 512)]
    for p in plan:
        if p == "M":
            L.append(nn.MaxPool2d((2, 2), (2, 2), (0, 0), ceil_mode=True))
        else:
            L += [pad(), nn.Conv2d(p[0], p[1], (3, 3)), nn.ReLU()]
    return nn.Sequential(*L)


def decoder():
    L = []
    plan = [(512, 256), "U", (256, 256), (256, 256), (256, 256), (256, 128), "U", (128, 128), (128, 64), "U",
            (64, 64), (64, 3)]
    for i, p in enumerate(plan):
        if p == "U":
            L.append(nn.Upsample(scale_factor=2, mode="nearest"))
        else:
            L += [pad(), nn.Conv2d(p[0], p[1], (3, 3))]
            if i != len(plan) - 1:
                L.append(nn.ReLU())
    return nn.Sequential(*L)


def mean_std(f, eps=1e-5):
    n, c = f.shape[:2]
    v = f.reshape(n, c, -1)
    return v.mean(dim=2).reshape(n, c, 1, 1), (v.var(dim=2) + eps).sqrt().reshape(n, c, 1, 1)


class AdaIN(nn.Module):
    def __init__(self, vgg, dec):
        super().__init__()
        self.enc, self.dec = vgg, dec

    def forward(self, content, style, alpha):
        h, w = content.shape[2], content.shape[3]
        ph, pw = (8 - h % 8) % 8, (8 - w % 8) % 8      # three poolings: a multiple of 8 comes back the same size
        content = F.pad(content, (0, pw, 0, ph), mode="reflect")
        cf, sf = self.enc(content), self.enc(style)
        cm, cs = mean_std(cf)
        sm, ss = mean_std(sf)
        t = (cf - cm) / cs * ss + sm
        a = alpha.reshape(1, 1, 1, 1)
        return self.dec(a * t + (1 - a) * cf)[:, :, :h, :w].clamp(0, 1)


def check(path, feeds, ref):
    import onnxruntime as ort
    s = ort.InferenceSession(path, providers=["CPUExecutionProvider"])
    out = s.run(None, {k: v.numpy() for k, v in feeds.items()})[0]
    err = float(np.abs(out - ref.numpy()).max())
    print(f"  {os.path.basename(path)}: {os.path.getsize(path) / 2**20:.1f} MB, max difference from PyTorch {err:.4f}")
    return err


def main(wdir, out):
    os.makedirs(out, exist_ok=True)
    torch.manual_seed(0)
    with zipfile.ZipFile(os.path.join(wdir, "saved_models.zip")) as z:
        for name in ("candy", "mosaic", "rain_princess", "udnie"):
            member = next(n for n in z.namelist() if n.endswith(name + ".pth"))
            with z.open(member) as f:
                import io
                sd = torch.load(io.BytesIO(f.read()), map_location="cpu", weights_only=True)
            sd = {k: v for k, v in sd.items() if not re.search(r"in\d+\.running_(mean|var)$", k)}
            net = TransformerNet().eval()
            net.load_state_dict(sd)
            x = torch.rand(1, 3, 203, 301) * 255
            path = os.path.join(out, f"style_{name}.onnx")
            torch.onnx.export(net, (x,), path, input_names=["image"], output_names=["styled"], opset_version=17,
                              dynamic_axes={"image": {2: "h", 3: "w"}, "styled": {2: "h", 3: "w"}}, dynamo=False)
            with torch.no_grad():
                assert check(path, {"image": x}, net(x)) < 0.5
    vgg = vgg_full()
    vgg.load_state_dict(torch.load(os.path.join(wdir, "vgg_normalised.pth"), map_location="cpu", weights_only=True))
    dec = decoder()
    dec.load_state_dict(torch.load(os.path.join(wdir, "decoder.pth"), map_location="cpu", weights_only=True))
    net = AdaIN(nn.Sequential(*list(vgg.children())[:31]), dec).eval()
    c, s, a = torch.rand(1, 3, 203, 301), torch.rand(1, 3, 256, 256), torch.tensor([0.8])
    path = os.path.join(out, "style_adain.onnx")
    torch.onnx.export(net, (c, s, a), path, input_names=["content", "style", "alpha"], output_names=["styled"],
                      opset_version=17, dynamo=False,
                      dynamic_axes={"content": {2: "h", 3: "w"}, "style": {2: "sh", 3: "sw"}, "styled": {2: "h", 3: "w"}})
    with torch.no_grad():
        assert check(path, {"content": c, "style": s, "alpha": a}, net(c, s, a)) < 0.01


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
