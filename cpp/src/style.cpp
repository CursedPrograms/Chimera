// Chimera - Style Transfer through ONNX Runtime's C API (the same runtime as Select Subject).
#include "style.h"
#include "segment.h"
#include "util.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <mutex>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <urlmon.h>
#pragma comment(lib, "urlmon.lib")
#endif
#include "onnxruntime_c_api.h"

namespace Style {

static const char* NAMES[COUNT] = {"Candy", "Mosaic", "Rain Princess", "Udnie", "From a picture"};
static const char* FILES[COUNT] = {"style_candy.onnx", "style_mosaic.onnx", "style_rain_princess.onnx", "style_udnie.onnx",
                                   "style_adain.onnx"};
static const char* BASE_URL = "https://github.com/CursedPrograms/Chimera/releases/download/style-models-v1/";

const char* name(int s) { return s >= 0 && s < COUNT ? NAMES[s] : "?"; }

static std::string modelPath(int s) {
    namespace fs = std::filesystem;
    std::error_code ec;
#ifdef _WIN32
    if (fs::exists("F:/AIModels", ec)) return std::string("F:/AIModels/style/") + FILES[s];
    const char* app = std::getenv("APPDATA");
    return std::string(app ? app : ".") + "/Chimera/models/" + FILES[s];
#else
    const char* home = std::getenv("HOME");
    return std::string(home ? home : ".") + "/.config/Chimera/models/" + FILES[s];
#endif
}

static bool fetch(int s, const std::string& path, std::string& err) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (fs::exists(u8path(path), ec) && fs::file_size(u8path(path), ec) > 1000000) return true;
    fs::create_directories(u8path(path).parent_path(), ec);
    const std::string url = std::string(BASE_URL) + FILES[s];
    const std::string part = path + ".part";
#ifdef _WIN32
    const bool ok = URLDownloadToFileW(nullptr, u8path(url).wstring().c_str(), u8path(part).wstring().c_str(), 0, nullptr) == S_OK;
#else
    const bool ok = std::system(("curl -sfL -o '" + part + "' " + url).c_str()) == 0;
#endif
    if (!ok || fs::file_size(u8path(part), ec) < 1000000) { fs::remove(u8path(part), ec); err = "Couldn't download the style model (" + url + ")"; return false; }
    fs::rename(u8path(part), u8path(path), ec);
    return !ec;
}

// bilinear resize of an RGB float plane set (3 x h x w), for scaling down to the working size and back up
static std::vector<float> resizePlanes(const std::vector<float>& src, int sw, int sh, int dw, int dh) {
    std::vector<float> dst((size_t)3 * dw * dh);
    for (int y = 0; y < dh; ++y) {
        const float fy = std::clamp((y + 0.5f) * sh / dh - 0.5f, 0.0f, sh - 1.0f);
        const int y0 = (int)fy, y1 = std::min(sh - 1, y0 + 1);
        const float ty = fy - y0;
        for (int x = 0; x < dw; ++x) {
            const float fx = std::clamp((x + 0.5f) * sw / dw - 0.5f, 0.0f, sw - 1.0f);
            const int x0 = (int)fx, x1 = std::min(sw - 1, x0 + 1);
            const float tx = fx - x0;
            for (int c = 0; c < 3; ++c) {
                const float* p = &src[(size_t)c * sw * sh];
                const float v = (p[y0 * sw + x0] * (1 - tx) + p[y0 * sw + x1] * tx) * (1 - ty) + (p[y1 * sw + x0] * (1 - tx) + p[y1 * sw + x1] * tx) * ty;
                dst[(size_t)c * dw * dh + (size_t)y * dw + x] = v;
            }
        }
    }
    return dst;
}

// the picture's RGB as planes 0..scale, scaled down so its longest side is at most `side` (and at least 64)
static std::vector<float> toPlanes(const Image& im, int side, float scale, int& w, int& h) {
    std::vector<float> full((size_t)3 * im.w * im.h);
    for (int y = 0; y < im.h; ++y)
        for (int x = 0; x < im.w; ++x)
            for (int c = 0; c < 3; ++c) full[(size_t)c * im.w * im.h + (size_t)y * im.w + x] = im.at(x, y)[c] * scale / 255.0f;
    const float k = std::min(1.0f, (float)side / std::max(im.w, im.h));
    w = std::max(16, (int)std::lround(im.w * k)); h = std::max(16, (int)std::lround(im.h * k));
    return (w == im.w && h == im.h) ? full : resizePlanes(full, im.w, im.h, w, h);
}

bool apply(const Image& in, Image& out, const Options& o, const Image* stylePic, std::string& err) {
    if (in.w <= 0 || in.h <= 0) { err = "Nothing to style"; return false; }
    if (o.style == FROM_PICTURE && (!stylePic || stylePic->w <= 0)) { err = "Pick a picture whose style to use"; return false; }
    const OrtApi* ort = loadOrt(err);
    if (!ort) return false;
    const std::string model = modelPath(o.style);
    if (!fetch(o.style, model, err)) return false;

    static std::mutex m;   // one style transfer at a time; the sessions stay loaded
    std::lock_guard<std::mutex> lock(m);
    static OrtEnv* env = nullptr;
    static std::map<int, OrtSession*> sessions;
    auto check = [&](OrtStatus* s) {
        if (!s) return true;
        err = std::string("ONNX Runtime: ") + ort->GetErrorMessage(s);
        ort->ReleaseStatus(s);
        return false;
    };
    if (!env && !check(ort->CreateEnv(ORT_LOGGING_LEVEL_WARNING, "Chimera", &env))) return false;
    OrtSession*& session = sessions[o.style];
    if (!session) {
        OrtSessionOptions* opts;
        if (!check(ort->CreateSessionOptions(&opts))) return false;
        ort->SetSessionGraphOptimizationLevel(opts, ORT_ENABLE_ALL);
#ifdef _WIN32
        const std::wstring wp = u8path(model).wstring();
        const bool ok = check(ort->CreateSession(env, wp.c_str(), opts, &session));
#else
        const bool ok = check(ort->CreateSession(env, model.c_str(), opts, &session));
#endif
        ort->ReleaseSessionOptions(opts);
        if (!ok) { session = nullptr; return false; }
    }

    const bool adain = o.style == FROM_PICTURE;
    const float scale = adain ? 1.0f : 255.0f;     // AdaIN works in 0..1, the fast styles in 0..255
    int w, h;
    std::vector<float> content = toPlanes(in, std::clamp(o.detail, 128, 4096), scale, w, h);
    std::vector<float> style;
    int sw = 0, sh = 0;
    if (adain) style = toPlanes(*stylePic, std::max(64, (int)(std::max(w, h) * std::clamp(o.styleScale, 0.1f, 2.0f))), 1.0f, sw, sh);
    float alpha = o.strength;

    OrtMemoryInfo* mem;
    if (!check(ort->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault, &mem))) return false;
    std::vector<OrtValue*> ins;
    auto tensor = [&](std::vector<float>& v, const int64_t* shape, size_t dims) {
        OrtValue* t = nullptr;
        if (check(ort->CreateTensorWithDataAsOrtValue(mem, v.data(), v.size() * sizeof(float), shape, dims, ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &t))) ins.push_back(t);
    };
    const int64_t cs[4] = {1, 3, h, w}, ss[4] = {1, 3, sh, sw}, as[1] = {1};
    std::vector<float> alphaV{alpha};
    tensor(content, cs, 4);
    if (adain) { tensor(style, ss, 4); tensor(alphaV, as, 1); }
    ort->ReleaseMemoryInfo(mem);
    const size_t nIn = adain ? 3 : 1;
    auto release = [&] { for (auto* t : ins) ort->ReleaseValue(t); };
    if (ins.size() != nIn) { release(); return false; }
    const char* inNames3[] = {"content", "style", "alpha"};
    const char* inNames1[] = {"image"};
    const char* outNames[] = {"styled"};
    OrtValue* result = nullptr;
    const bool ran = check(ort->Run(session, nullptr, adain ? inNames3 : inNames1, ins.data(), nIn, outNames, 1, &result));
    release();
    if (!ran) return false;
    float* res;
    if (!check(ort->GetTensorMutableData(result, (void**)&res))) { ort->ReleaseValue(result); return false; }
    std::vector<float> styled(res, res + (size_t)3 * w * h);
    ort->ReleaseValue(result);
    if (w != in.w || h != in.h) styled = resizePlanes(styled, w, h, in.w, in.h);

    // back together: the styled picture, its colours taken back towards the picture's own (keep colours: the
    // styled brightness with the original's colour, in YCbCr), then blended with the original by strength
    out = in;
    const size_t plane = (size_t)in.w * in.h;
    const float mix = adain ? 1.0f : std::clamp(o.strength, 0.0f, 1.0f);    // AdaIN's strength is inside the model
    const float keep = std::clamp(o.keepColours, 0.0f, 1.0f);
    for (int y = 0; y < in.h; ++y)
        for (int x = 0; x < in.w; ++x) {
            const size_t i = (size_t)y * in.w + x;
            float s[3], p[3];
            for (int c = 0; c < 3; ++c) { s[c] = std::clamp(styled[c * plane + i] / scale, 0.0f, 1.0f) * 255.0f; p[c] = in.at(x, y)[c]; }
            if (keep > 0) {
                const float ys = 0.299f * s[0] + 0.587f * s[1] + 0.114f * s[2], yp = 0.299f * p[0] + 0.587f * p[1] + 0.114f * p[2];
                for (int c = 0; c < 3; ++c) s[c] = s[c] * (1 - keep) + (p[c] - yp + ys) * keep;   // the original's colour on the styled light
            }
            uint8_t* q = out.at(x, y);
            for (int c = 0; c < 3; ++c) q[c] = (uint8_t)std::lround(std::clamp(p[c] * (1 - mix) + s[c] * mix, 0.0f, 255.0f));
        }
    return true;
}

}  // namespace Style
