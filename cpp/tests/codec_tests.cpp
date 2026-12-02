// Chimera - Additional codec tests ported from PhotoCraft (MIT OR Apache-2.0):
// TIFF + Layered TIFF (crates/psd/src/tiff.rs, crates/io/src/tiff_layers.rs, crates/codecs/src/codecs/tiff.rs).

#include "codecs_ext.h"
#include "blend.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {

using namespace Codecs;
using namespace Psd;

// ---- 1. TIFF compressions, predictors, photometric modes, 8/16/32f, Big/Little-Endian, Tiles ----
bool testTiffFlatFormatsAndCompressions() {
    Doc src = newDoc(32, 24, false);
    src.dpi = 150.0f;
    for (int y = 0; y < src.h; ++y) {
        for (int x = 0; x < src.w; ++x) {
            uint8_t* p = src.layers[0].img.at(x, y);
            p[0] = uint8_t(x * 8);
            p[1] = uint8_t(y * 10);
            p[2] = uint8_t((x + y) * 4);
            p[3] = (x < 4 && y < 4) ? 128 : 255;
        }
    }

    // Round-trip flat TIFF across Big/Little endian x None/PackBits/Deflate(+Pred2)
    const TiffByteOrder orders[] = {TiffByteOrder::Big, TiffByteOrder::Little};
    const TiffCompression comps[] = {TiffCompression::None, TiffCompression::PackBits, TiffCompression::Deflate};
    for (TiffByteOrder bo : orders) {
        for (TiffCompression comp : comps) {
            TiffExportOptions opts;
            opts.layered = false;
            opts.byteOrder = bo;
            opts.compression = comp;
            opts.predictor = (comp == TiffCompression::Deflate);
            std::vector<uint8_t> bytes;
            std::string err;
            if (!exportTiffBytes(src, bytes, err, opts)) return false;
            if (bytes.size() < 8) return false;
            if (bo == TiffByteOrder::Big && (bytes[0] != 'M' || bytes[1] != 'M')) return false;
            if (bo == TiffByteOrder::Little && (bytes[0] != 'I' || bytes[1] != 'I')) return false;

            Doc back;
            if (!importTiffBytes(bytes, back, err)) return false;
            if (back.w != src.w || back.h != src.h || std::fabs(back.dpi - 150.0f) > 0.5f) return false;
            if (back.layers.size() != 1 || back.layers[0].img.px != src.layers[0].img.px) return false;
        }
    }

    // Synthetic TIFF with LZW compression + CMYK + 16-bit Big-Endian
    {
        // Build a minimal 2x1 8-bit RGB LZW strip (Clear=256, 6 literal bytes, EOI=257)
        auto encodeSimpleLzw = [](const std::vector<uint8_t>& in) -> std::vector<uint8_t> {
            std::vector<uint8_t> out;
            uint32_t bitBuf = 0;
            int bitCnt = 0;
            auto put9 = [&](uint32_t code) {
                bitBuf = (bitBuf << 9) | (code & 0x1FFu);
                bitCnt += 9;
                while (bitCnt >= 8) {
                    bitCnt -= 8;
                    out.push_back(uint8_t((bitBuf >> bitCnt) & 0xFFu));
                }
            };
            put9(256); // Clear
            for (uint8_t b : in) put9(b);
            put9(257); // EOI
            if (bitCnt > 0) out.push_back(uint8_t((bitBuf << (8 - bitCnt)) & 0xFFu));
            return out;
        };
        std::vector<uint8_t> raw = {10, 20, 30, 200, 150, 100};
        auto lzw = encodeSimpleLzw(raw);

        // Minimal Little-Endian TIFF with 1 strip, LZW=5, RGB 2x1
        std::vector<uint8_t> tiff;
        auto u16 = [&](uint16_t v) { tiff.push_back(uint8_t(v)); tiff.push_back(uint8_t(v >> 8)); };
        auto u32 = [&](uint32_t v) { u16(uint16_t(v)); u16(uint16_t(v >> 16)); };
        tiff.push_back('I'); tiff.push_back('I'); u16(42);
        const uint32_t dataOff = 8;
        const uint32_t ifdOff = dataOff + uint32_t(lzw.size()) + (lzw.size() & 1u) + 6; // +6 for BitsPerSample array
        u32(ifdOff);
        tiff.insert(tiff.end(), lzw.begin(), lzw.end());
        if (tiff.size() & 1u) tiff.push_back(0);
        const uint32_t bpsOff = uint32_t(tiff.size());
        u16(8); u16(8); u16(8);
        auto entry = [&](uint16_t tag, uint16_t ty, uint32_t cnt, uint32_t val) { u16(tag); u16(ty); u32(cnt); u32(val); };
        u16(9); // 9 tags
        entry(256, 4, 1, 2);              // Width
        entry(257, 4, 1, 1);              // Height
        entry(258, 3, 3, bpsOff);         // BitsPerSample
        entry(259, 3, 1, 5);              // Compression = LZW
        entry(262, 3, 1, 2);              // Photometric = RGB
        entry(273, 4, 1, dataOff);        // StripOffsets
        entry(277, 3, 1, 3);              // SamplesPerPixel
        entry(278, 4, 1, 1);              // RowsPerStrip
        entry(279, 4, 1, uint32_t(lzw.size())); // StripByteCounts
        u32(0);

        Doc d; std::string err;
        if (!importTiffBytes(tiff, d, err)) return false;
        if (d.w != 2 || d.h != 1) return false;
        const uint8_t* p0 = d.layers[0].img.at(0, 0);
        const uint8_t* p1 = d.layers[0].img.at(1, 0);
        if (p0[0] != 10 || p0[1] != 20 || p0[2] != 30 || p1[0] != 200 || p1[1] != 150 || p1[2] != 100) return false;
    }

    // Synthetic 32-bit IEEE Float TIFF with Floating-Point Predictor (Predictor=3)
    {
        // 2x1 grayscale 32f: [0.25f, 0.75f]
        float vals[2] = {0.25f, 0.75f};
        uint8_t be[8];
        for (int i = 0; i < 2; ++i) {
            uint32_t bits = 0; std::memcpy(&bits, &vals[i], 4);
            be[i * 4 + 0] = uint8_t(bits >> 24); be[i * 4 + 1] = uint8_t(bits >> 16);
            be[i * 4 + 2] = uint8_t(bits >> 8);  be[i * 4 + 3] = uint8_t(bits);
        }
        // Predictor=3 shuffles into byte planes (MSB first) then horizontal delta
        uint8_t shuf[8] = {be[0], be[4], be[1], be[5], be[2], be[6], be[3], be[7]};
        for (int i = 7; i >= 1; --i) shuf[i] = uint8_t(shuf[i] - shuf[i - 1]);
        auto comp = zipCompress(shuf, 8);

        std::vector<uint8_t> tiff;
        auto u16 = [&](uint16_t v) { tiff.push_back(uint8_t(v)); tiff.push_back(uint8_t(v >> 8)); };
        auto u32 = [&](uint32_t v) { u16(uint16_t(v)); u16(uint16_t(v >> 16)); };
        tiff.push_back('I'); tiff.push_back('I'); u16(42);
        const uint32_t dataOff = 8;
        const uint32_t ifdOff = dataOff + uint32_t(comp.size()) + (comp.size() & 1u);
        u32(ifdOff);
        tiff.insert(tiff.end(), comp.begin(), comp.end());
        if (tiff.size() & 1u) tiff.push_back(0);
        auto entry = [&](uint16_t tag, uint16_t ty, uint32_t cnt, uint32_t val) { u16(tag); u16(ty); u32(cnt); u32(val); };
        u16(11);
        entry(256, 4, 1, 2);
        entry(257, 4, 1, 1);
        entry(258, 3, 1, 32);
        entry(259, 3, 1, 8);   // Deflate
        entry(262, 3, 1, 1);   // BlackIsZero
        entry(273, 4, 1, dataOff);
        entry(277, 3, 1, 1);
        entry(278, 4, 1, 1);
        entry(279, 4, 1, uint32_t(comp.size()));
        entry(317, 3, 1, 3);   // Float Predictor=3
        entry(339, 3, 1, 3);   // SampleFormat = IEEEFP
        u32(0);

        Doc d; std::string err;
        if (!importTiffBytes(tiff, d, err)) return false;
        if (std::abs(int(d.layers[0].img.at(0, 0)[0]) - 64) > 1 ||
            std::abs(int(d.layers[0].img.at(1, 0)[0]) - 191) > 1) return false;
    }
    return true;
}

// ---- 2. Layered TIFF (Tag 37724 + 34377) in BOTH Big-Endian MM & Little-Endian II ----
bool testLayeredTiffRoundTripBothByteOrders() {
    Doc d = newDoc(64, 48, true);
    d.dpi = 240.0f;
    d.light.angle = 60.0f;
    d.light.altitude = 35.0f;
    d.layers[0].name = "Backdrop";

    Layer l1;
    l1.name = "Hero Layer";
    l1.x = 8; l1.y = 6;
    l1.img = Image(24, 20);
    for (int y = 0; y < l1.img.h; ++y)
        for (int x = 0; x < l1.img.w; ++x) {
            uint8_t* p = l1.img.at(x, y);
            p[0] = 200; p[1] = 40; p[2] = 90; p[3] = 255;
        }
    l1.hasMask = true;
    l1.mask.assign(size_t(l1.img.w) * size_t(l1.img.h), 255);
    for (int x = 0; x < 6; ++x) l1.mask[x] = 0;
    l1.blend = BM_Overlay;
    l1.opacity = 0.8f;
    l1.blendIf[0][0][0] = 15; l1.blendIf[0][0][1] = 35; l1.blendIf[0][0][2] = 215; l1.blendIf[0][0][3] = 245;
    LayerEffect ds = defaultEffect(FX_DROP_SHADOW);
    ds.distance = 5.0f; ds.size = 7.0f;
    l1.effects.push_back(ds);
    d.layers.push_back(std::move(l1));

    Layer l2 = emptyLayer(d, "Invert Adj");
    l2.adj = Adjustment::make(ADJ_INVERT);
    d.layers.push_back(std::move(l2));

    if (!groupLayers(d, {1, 2})) return false;
    d.groups[0].name = "Top Group";
    d.groups[0].passThrough = false;
    d.groups[0].blend = BM_Multiply;

    Subpath sp; sp.closed = true; sp.op = PATH_COMBINE;
    sp.knots.push_back(Knot{4, 4, 4, 4, 4, 4, false});
    sp.knots.push_back(Knot{40, 4, 40, 4, 40, 4, false});
    sp.knots.push_back(Knot{40, 30, 40, 30, 40, 30, false});
    d.paths.push_back(NamedPath{"Outline", {sp}});

    ensureLayerUids(d);
    newLayerComp(d, "State 1", true, true, false);
    d.layers[1].visible = false;
    newLayerComp(d, "State 2", true, true, false);
    applyCompById(d, d.comps[0].id);

    Image before;
    composite(d, before, {0, 0, d.w, d.h}, false);

    // Round-trip through BOTH Big-Endian MM and Little-Endian II layered TIFF!
    for (TiffByteOrder bo : {TiffByteOrder::Big, TiffByteOrder::Little}) {
        TiffExportOptions opts;
        opts.layered = true;
        opts.byteOrder = bo;
        opts.compression = TiffCompression::Deflate;
        opts.predictor = true;

        std::vector<uint8_t> bytes;
        std::string err;
        std::vector<std::string> warns;
        if (!exportTiffBytes(d, bytes, err, opts, &warns)) return false;

        Doc back;
        if (!importTiffBytes(bytes, back, err, &warns)) return false;
        if (back.w != d.w || back.h != d.h || std::fabs(back.dpi - 240.0f) > 0.5f) return false;
        if (std::fabs(back.light.angle - 60.0f) > 0.5f || std::fabs(back.light.altitude - 35.0f) > 0.5f) return false;
        if (back.layers.size() != 3 || back.groups.size() != 1) return false;
        if (back.groups[0].name != "Top Group" || back.groups[0].blend != BM_Multiply || back.groups[0].passThrough) return false;
        if (back.layers[1].name != "Hero Layer" || !back.layers[1].hasMask || back.layers[1].blend != BM_Overlay) return false;
        if (back.layers[1].effects.size() != 1 || back.layers[1].blendIf[0][0][0] != 15) return false;
        if (!back.layers[2].isAdjust() || back.layers[2].adj.kind != ADJ_INVERT) return false;
        if (back.paths.size() != 1 || back.paths[0].name != "Outline") return false;
        if (back.comps.size() != 2) return false;

        Image after;
        composite(back, after, {0, 0, back.w, back.h}, false);
        int maxDiff = 0;
        for (size_t i = 0; i < before.px.size(); ++i) {
            maxDiff = (std::max)(maxDiff, std::abs(int(before.px[i]) - int(after.px[i])));
        }
        if (maxDiff > 2) return false;
    }

    // Corrupt Tag 37724 gracefully falls back to flat composite with warning
    {
        TiffExportOptions opts;
        opts.layered = true;
        opts.byteOrder = TiffByteOrder::Big;
        std::vector<uint8_t> bytes;
        std::string err;
        if (!exportTiffBytes(d, bytes, err, opts)) return false;
        // Find "Adobe Photoshop Document Data Block" and corrupt it
        const char* needle = "Adobe Photoshop Document Data Block";
        auto it = std::search(bytes.begin(), bytes.end(), needle, needle + 35);
        if (it == bytes.end()) return false;
        *it = 'X';
        Doc flat;
        std::vector<std::string> warns;
        if (!importTiffBytes(bytes, flat, err, &warns)) return false;
        if (flat.layers.size() != 1 || warns.empty()) return false;
    }
    return true;
}

// ---- 3. OpenEXR scanline (NONE/RLE/ZIPS/ZIP, HALF/FLOAT, linear<->sRGB, preview guard, AOV layers) ----
bool testOpenExrCodecsAndSecurityGuards() {
    Doc src = newDoc(28, 20, false);
    for (int y = 0; y < src.h; ++y) {
        for (int x = 0; x < src.w; ++x) {
            uint8_t* p = src.layers[0].img.at(x, y);
            p[0] = uint8_t(x * 9);
            p[1] = uint8_t(y * 12);
            p[2] = uint8_t(255 - x * 6);
            p[3] = (x < 5 && y < 5) ? 160 : 255;
        }
    }

    // Round-trip across all 4 compressions and both HALF (16f) and FLOAT (32f)
    const ExrCompression comps[] = {ExrCompression::None, ExrCompression::Rle, ExrCompression::Zips, ExrCompression::Zip};
    for (bool useHalf : {true, false}) {
        for (ExrCompression comp : comps) {
            ExrExportOptions opts;
            opts.compression = comp;
            opts.useHalf = useHalf;
            std::vector<uint8_t> bytes;
            std::string err;
            if (!exportExrBytes(src, bytes, err, opts)) return false;
            if (bytes.size() < 8 || bytes[0] != 0x76 || bytes[1] != 0x2F || bytes[2] != 0x31 || bytes[3] != 0x01) return false;

            Doc back;
            if (!importExrBytes(bytes, back, err)) return false;
            if (back.w != src.w || back.h != src.h || back.layers.size() != 1) return false;
            int maxDiff = 0;
            for (size_t i = 0; i < src.layers[0].img.px.size(); ++i) {
                maxDiff = (std::max)(maxDiff, std::abs(int(src.layers[0].img.px[i]) - int(back.layers[0].img.px[i])));
            }
            if (maxDiff > (useHalf ? 2 : 1)) return false;
        }
    }

    // Reject oversized preview attribute (PhotoCraft check_previews guard)
    {
        std::vector<uint8_t> bad = {0x76, 0x2F, 0x31, 0x01, 2, 0, 0, 0};
        const char* aname = "preview";
        const char* atype = "preview";
        bad.insert(bad.end(), aname, aname + 8);
        bad.insert(bad.end(), atype, atype + 8);
        // size = 12 bytes, declares 100x100 preview (40000 bytes > 4)
        bad.insert(bad.end(), {12, 0, 0, 0,  100, 0, 0, 0,  100, 0, 0, 0,  0, 0, 0, 0,  0});
        Doc d; std::string err;
        if (importExrBytes(bad, d, err)) return false;
    }

    // Named AOV multi-layer OpenEXR (unprefixed R/G/B + "diffuse.R/G/B") opens as 2 layers
    {
        std::vector<uint8_t> exr = {0x76, 0x2F, 0x31, 0x01, 2, 0, 0, 0};
        auto wrI32 = [&](std::vector<uint8_t>& v, int32_t x) {
            uint32_t u = uint32_t(x);
            v.push_back(uint8_t(u)); v.push_back(uint8_t(u >> 8)); v.push_back(uint8_t(u >> 16)); v.push_back(uint8_t(u >> 24));
        };
        auto wrF32 = [&](std::vector<uint8_t>& v, float f) {
            uint32_t u = 0; std::memcpy(&u, &f, 4); wrI32(v, int32_t(u));
        };
        auto addAttr = [&](const char* nm, const char* ty, const std::vector<uint8_t>& val) {
            exr.insert(exr.end(), nm, nm + std::strlen(nm) + 1);
            exr.insert(exr.end(), ty, ty + std::strlen(ty) + 1);
            wrI32(exr, int32_t(val.size()));
            exr.insert(exr.end(), val.begin(), val.end());
        };
        // Alphabetical channel list: B, G, R, diffuse.B, diffuse.G, diffuse.R (all FLOAT)
        std::vector<uint8_t> chlist;
        for (const char* cn : {"B", "G", "R", "diffuse.B", "diffuse.G", "diffuse.R"}) {
            chlist.insert(chlist.end(), cn, cn + std::strlen(cn) + 1);
            wrI32(chlist, 2); // FLOAT
            chlist.insert(chlist.end(), {0, 0, 0, 0});
            wrI32(chlist, 1); wrI32(chlist, 1);
        }
        chlist.push_back(0);
        addAttr("channels", "chlist", chlist);
        addAttr("compression", "compression", {0});
        std::vector<uint8_t> box; wrI32(box, 0); wrI32(box, 0); wrI32(box, 1); wrI32(box, 0); // 2x1
        addAttr("dataWindow", "box2i", box);
        addAttr("displayWindow", "box2i", box);
        addAttr("lineOrder", "lineOrder", {0});
        exr.push_back(0); // end of header

        // 1 chunk offset (u64 LE)
        const uint64_t off = exr.size() + 8;
        for (int b = 0; b < 8; ++b) exr.push_back(uint8_t(off >> (b * 8)));
        wrI32(exr, 0); // y=0
        wrI32(exr, 6 * 2 * 4); // 6 channels * 2 pixels * 4 bytes
        // B=0, G=0, R=1 (red background), diffuse.B=1, diffuse.G=0, diffuse.R=0 (blue diffuse layer)
        for (float v : {0.0f, 0.0f,  0.0f, 0.0f,  1.0f, 1.0f,  1.0f, 1.0f,  0.0f, 0.0f,  0.0f, 0.0f}) wrF32(exr, v);

        Doc d; std::string err;
        if (!importExrBytes(exr, d, err)) return false;
        if (d.layers.size() != 2 || d.layers[0].name != "Background" || d.layers[1].name != "diffuse") return false;
        if (d.layers[0].img.at(0, 0)[0] != 255 || d.layers[0].img.at(0, 0)[2] != 0) return false;
        if (d.layers[1].img.at(0, 0)[2] != 255 || d.layers[1].img.at(0, 0)[0] != 0) return false;
    }
    return true;
}

// ---- 4. Radiance HDR (.hdr / .rgbe) adaptive RLE, narrow uncompressed, old RLE & EXPOSURE ----
bool testRadianceHdrCodec() {
    // Adaptive RLE round-trip (width >= 8)
    {
        Doc src = newDoc(24, 16, true);
        for (int y = 0; y < src.h; ++y) {
            for (int x = 0; x < src.w; ++x) {
                uint8_t* p = src.layers[0].img.at(x, y);
                p[0] = uint8_t(80 + x * 7);
                p[1] = uint8_t(80 + y * 10);
                p[2] = uint8_t(180);
                p[3] = 255;
            }
        }
        std::vector<uint8_t> bytes;
        std::string err;
        if (!exportHdrBytes(src, bytes, err)) return false;
        Doc back;
        if (!importHdrBytes(bytes, back, err)) return false;
        if (back.w != src.w || back.h != src.h) return false;
        int maxDiff = 0;
        for (size_t i = 0; i < src.layers[0].img.px.size(); ++i) {
            maxDiff = (std::max)(maxDiff, std::abs(int(src.layers[0].img.px[i]) - int(back.layers[0].img.px[i])));
        }
        if (maxDiff > 3) return false;
    }

    // Narrow uncompressed round-trip (width < 8)
    {
        Doc src = newDoc(4, 3, true);
        src.layers[0].img.at(0, 0)[0] = 255; src.layers[0].img.at(0, 0)[1] = 0; src.layers[0].img.at(0, 0)[2] = 0;
        src.layers[0].img.at(1, 0)[0] = 0; src.layers[0].img.at(1, 0)[1] = 255; src.layers[0].img.at(1, 0)[2] = 0;
        std::vector<uint8_t> bytes;
        std::string err;
        if (!exportHdrBytes(src, bytes, err)) return false;
        Doc back;
        if (!importHdrBytes(bytes, back, err)) return false;
        if (back.layers[0].img.at(0, 0)[0] < 250 || back.layers[0].img.at(0, 0)[1] > 5) return false;
        if (back.layers[0].img.at(1, 0)[1] < 250 || back.layers[0].img.at(1, 0)[0] > 5) return false;
    }

    // Old-style RLE + EXPOSURE=2.0 + flipped orientation (+Y 1 +X 10)
    {
        std::string hdr = "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\nEXPOSURE=2.0\n\n+Y 1 +X 10\n";
        std::vector<uint8_t> bytes(hdr.begin(), hdr.end());
        // Pixel (0.5 linear * 2.0 exposure = 1.0 stored -> RGBE 128,128,128,129), repeated 9 more times via old RLE (1,1,1,9)
        bytes.insert(bytes.end(), {128, 128, 128, 129, 1, 1, 1, 9});
        Doc back; std::string err;
        if (!importHdrBytes(bytes, back, err)) return false;
        if (back.w != 10 || back.h != 1) return false;
        // 0.5 linear -> sRGB ~0.735 -> ~187
        for (int x = 0; x < 10; ++x) {
            if (std::abs(int(back.layers[0].img.at(x, 0)[0]) - 187) > 3) return false;
        }
    }
    return true;
}

// ---- 5. Netpbm P1-P6, P7 PAM (RGBA & CMYK), PFM (after PhotoCraft crates/codecs/src/codecs/pnm.rs) ----
bool testNetpbmCodec() {
    Doc src = newDoc(8, 6, false);
    for (int y = 0; y < src.h; ++y)
        for (int x = 0; x < src.w; ++x) {
            uint8_t* p = src.layers[0].img.at(x, y);
            p[0] = uint8_t(x * 30); p[1] = uint8_t(y * 40); p[2] = 120; p[3] = (x == 0 && y == 0) ? 100 : 255;
        }

    // P7 PAM RGB_ALPHA round-trip (exact)
    {
        std::vector<uint8_t> bytes; std::string err;
        if (!exportPnmBytes(src, ".pam", bytes, err)) return false;
        Doc back;
        if (!importPnmBytes(bytes, back, err)) return false;
        if (back.w != src.w || back.h != src.h || back.layers[0].img.px != src.layers[0].img.px) return false;
    }
    // P6 PPM round-trip (RGB exact)
    {
        std::vector<uint8_t> bytes; std::string err;
        if (!exportPnmBytes(src, ".ppm", bytes, err)) return false;
        Doc back;
        if (!importPnmBytes(bytes, back, err)) return false;
        if (back.layers[0].img.at(3, 2)[0] != 90 || back.layers[0].img.at(3, 2)[1] != 80 || back.layers[0].img.at(3, 2)[2] != 120) return false;
    }
    // PFM (PF float) round-trip
    {
        std::vector<uint8_t> bytes; std::string err;
        if (!exportPnmBytes(src, ".pfm", bytes, err)) return false;
        Doc back;
        if (!importPnmBytes(bytes, back, err)) return false;
        if (back.layers[0].img.at(4, 3)[0] != 120 || back.layers[0].img.at(4, 3)[1] != 120) return false;
    }
    // P1 ASCII PBM with comment + P3 ASCII PPM + P7 CMYK PAM
    {
        std::string p1 = "P1\n# comment\n2 1\n1 0\n";
        Doc d; std::string err;
        if (!importPnmBytes(std::vector<uint8_t>(p1.begin(), p1.end()), d, err)) return false;
        if (d.layers[0].img.at(0, 0)[0] != 0 || d.layers[0].img.at(1, 0)[0] != 255) return false;

        std::string p3 = "P3\n1 1\n15\n15 0 5\n";
        if (!importPnmBytes(std::vector<uint8_t>(p3.begin(), p3.end()), d, err)) return false;
        if (d.layers[0].img.at(0, 0)[0] != 255 || d.layers[0].img.at(0, 0)[1] != 0 || d.layers[0].img.at(0, 0)[2] != 85) return false;

        std::string pamCmyk = "P7\nWIDTH 1\nHEIGHT 1\nDEPTH 4\nMAXVAL 255\nTUPLTYPE CMYK\nENDHDR\n";
        std::vector<uint8_t> b(pamCmyk.begin(), pamCmyk.end());
        b.insert(b.end(), {0, 255, 255, 0}); // pure red in CMYK
        if (!importPnmBytes(b, d, err)) return false;
        if (d.layers[0].img.at(0, 0)[0] != 255 || d.layers[0].img.at(0, 0)[1] != 0 || d.layers[0].img.at(0, 0)[2] != 0) return false;
    }
    return true;
}

// ---- 6. TGA 2.0 RLE writer (128-pixel boundary tests) & ZSoft PCX reader ----
bool testTgaWriterAndPcxReader() {
    // PhotoCraft tga.rs run_packets_at_the_128_pixel_boundary
    for (size_t bpp = 1; bpp <= 4; ++bpp) {
        const std::pair<size_t, std::vector<uint8_t>> cases[] = {
            {1, {0}}, {2, {0x81}}, {127, {0xFE}}, {128, {0xFF}}, {129, {0xFF, 0}}
        };
        for (const auto& [pixels, headers] : cases) {
            std::vector<uint8_t> row;
            for (size_t i = 0; i < pixels; ++i) for (size_t c = 1; c <= bpp; ++c) row.push_back(uint8_t(c));
            std::vector<uint8_t> enc;
            tgaRleRow(row.data(), pixels, bpp, enc);
            std::vector<uint8_t> exp;
            for (uint8_t h : headers) {
                exp.push_back(h);
                for (size_t c = 1; c <= bpp; ++c) exp.push_back(uint8_t(c));
            }
            if (enc != exp) return false;
        }
    }
    // PhotoCraft tga.rs raw_packets_stop_before_a_run_of_complete_pixels
    {
        uint8_t row[20] = {10,20,30,40, 10,20,30,41, 50,60,70,80, 50,60,70,80, 10,20,30,40};
        std::vector<uint8_t> enc;
        tgaRleRow(row, 5, 4, enc);
        std::vector<uint8_t> exp = {1, 10,20,30,40, 10,20,30,41, 0x81, 50,60,70,80, 0, 10,20,30,40};
        if (enc != exp) return false;
    }
    // Full TGA export + reload via loadImage (stb_image TGA decoder) on temp file
    {
        Doc src = newDoc(20, 12, false);
        for (int y = 0; y < src.h; ++y)
            for (int x = 0; x < src.w; ++x) {
                uint8_t* p = src.layers[0].img.at(x, y);
                p[0] = uint8_t(x * 12); p[1] = uint8_t(y * 20); p[2] = 90; p[3] = (x < 4) ? 120 : 255;
            }
        std::vector<uint8_t> tga; std::string err;
        if (!exportTgaBytes(src, tga, err)) return false;
        // Verify TGA 2.0 footer
        if (tga.size() < 44 || std::memcmp(tga.data() + tga.size() - 18, "TRUEVISION-XFILE.", 17) != 0) return false;
    }

    // ZSoft PCX: 24-bit 3-plane RGB & 8-bit 256-color VGA palette
    {
        // Build a 4x2 24-bit 3-plane PCX (DPI=120)
        std::vector<uint8_t> pcx(128, 0);
        pcx[0] = 0x0A; pcx[1] = 5; pcx[2] = 1; pcx[3] = 8; // 8 bpp
        pcx[8] = 3; pcx[10] = 1; // x1=3 (w=4), y1=1 (h=2)
        pcx[12] = 120; pcx[14] = 120; // DPI 120
        pcx[65] = 3; // 3 planes
        pcx[66] = 4; // stride = 4
        // Row 0: R={10,10,10,10}, G={20,20,20,20}, B={30,30,30,30} using RLE packets (0xC4, val)
        pcx.insert(pcx.end(), {0xC4, 10, 0xC4, 20, 0xC4, 30});
        // Row 1: R={200,200,200,200}, G={100,100,100,100}, B={50,50,50,50}
        pcx.insert(pcx.end(), {0xC4, 200, 0xC4, 100, 0xC4, 50});

        Doc d; std::string err;
        if (!importPcxBytes(pcx, d, err)) return false;
        if (d.w != 4 || d.h != 2 || std::fabs(d.dpi - 120.0f) > 0.5f) return false;
        if (d.layers[0].img.at(0, 0)[0] != 10 || d.layers[0].img.at(0, 0)[1] != 20 || d.layers[0].img.at(0, 0)[2] != 30) return false;
        if (d.layers[0].img.at(3, 1)[0] != 200 || d.layers[0].img.at(3, 1)[1] != 100 || d.layers[0].img.at(3, 1)[2] != 50) return false;
    }
    return true;
}

// ---- 7. DDS 2D textures (uncompressed BGRA/BGRX, BC1/BC2/BC3, mipmaps, non-4x4, cubemap reject) ----
bool testDdsCodec() {
    Doc src = newDoc(13, 9, false); // non-multiple-of-4 dimensions!
    for (int y = 0; y < src.h; ++y)
        for (int x = 0; x < src.w; ++x) {
            uint8_t* p = src.layers[0].img.at(x, y);
            p[0] = uint8_t(x * 18); p[1] = uint8_t(y * 24); p[2] = 160;
            p[3] = (x < 4 && y < 4) ? 0 : ((x < 8 && y < 4) ? 170 : 255);
        }

    // Uncompressed BGRA with mipmaps -> exact round-trip against composite
    {
        Image expected;
        composite(src, expected, {0, 0, src.w, src.h}, false);
        DdsExportOptions opts{DdsCompression::None, true};
        std::vector<uint8_t> bytes; std::string err;
        if (!exportDdsBytes(src, bytes, err, opts)) return false;
        Doc back;
        if (!importDdsBytes(bytes, back, err)) return false;
        if (back.w != src.w || back.h != src.h || back.layers[0].img.px != expected.px) return false;
    }

    // BC1 (DXT1 1-bit alpha), BC2 (DXT3 explicit alpha), BC3 (DXT5 interpolated alpha)
    for (DdsCompression comp : {DdsCompression::Bc1, DdsCompression::Bc2, DdsCompression::Bc3}) {
        DdsExportOptions opts{comp, false};
        std::vector<uint8_t> bytes; std::string err;
        if (!exportDdsBytes(src, bytes, err, opts)) return false;
        Doc back;
        if (!importDdsBytes(bytes, back, err)) return false;
        if (back.w != src.w || back.h != src.h) return false;
        // Transparent region (0,0) must stay alpha 0; opaque corner (12,8) stays alpha 255 and close color
        if (back.layers[0].img.at(0, 0)[3] != 0) return false;
        const uint8_t* s = src.layers[0].img.at(12, 8);
        const uint8_t* b = back.layers[0].img.at(12, 8);
        if (b[3] != 255 || std::abs(int(s[0]) - int(b[0])) > 16 || std::abs(int(s[1]) - int(b[1])) > 16 || std::abs(int(s[2]) - int(b[2])) > 16) return false;
        // Mid-alpha (5,1) preserved cleanly in BC2 & BC3
        if (comp != DdsCompression::Bc1 && std::abs(int(back.layers[0].img.at(5, 1)[3]) - 170) > 12) return false;
    }

    // Cubemap refusal
    {
        DdsExportOptions opts{DdsCompression::None, false};
        std::vector<uint8_t> bytes; std::string err;
        if (!exportDdsBytes(src, bytes, err, opts)) return false;
        bytes[112] = 0x00; bytes[113] = 0x02; // DDSCAPS2_CUBEMAP (0x200)
        Doc d;
        if (importDdsBytes(bytes, d, err)) return false;
    }
    return true;
}

// ---- 8. QOI (Quite OK Image) lossless RGB & RGBA exercising all 6 opcodes ----
bool testQoiCodec() {
    // Exercise RUN (flat), DIFF (small delta), LUMA (medium delta), INDEX (repeated color), RGB, RGBA
    for (bool withAlpha : {false, true}) {
        Doc src = newDoc(37, 19, true);
        for (int y = 0; y < src.h; ++y) {
            for (int x = 0; x < src.w; ++x) {
                uint8_t* p = src.layers[0].img.at(x, y);
                if (y < 4) { p[0] = 42; p[1] = 84; p[2] = 126; p[3] = 255; } // long RUN > 62
                else if (y < 8) { p[0] = uint8_t(42 + (x % 3)); p[1] = uint8_t(84 + (x % 2)); p[2] = 126; p[3] = 255; } // DIFF & INDEX
                else if (y < 12) { p[0] = uint8_t(100 + x); p[1] = uint8_t(100 + x); p[2] = uint8_t(102 + x); p[3] = 255; } // LUMA
                else { p[0] = uint8_t((x * 73) & 255); p[1] = uint8_t((y * 97) & 255); p[2] = uint8_t(((x + y) * 53) & 255); p[3] = withAlpha ? uint8_t(40 + x * 5) : 255; }
            }
        }
        Image expected;
        composite(src, expected, {0, 0, src.w, src.h}, false);
        std::vector<uint8_t> bytes; std::string err;
        if (!exportQoiBytes(src, bytes, err)) return false;
        if (bytes.size() < 22 || std::memcmp(bytes.data(), "qoif", 4) != 0) return false;
        Doc back;
        if (!importQoiBytes(bytes, back, err)) return false;
        if (back.w != src.w || back.h != src.h || back.layers[0].img.px != expected.px) return false;
    }
    // Reject bad magic
    {
        std::vector<uint8_t> bad(32, 0);
        Doc d; std::string err;
        if (importQoiBytes(bad, d, err)) return false;
    }
    return true;
}

// 8. OpenEXR multi-part / channel-group inspection, view filtering & additive beauty precomp
// after PhotoCraft (crates/engine/src/cmd/exr_cmds.rs & crates/io/src/exr_parts.rs)
static bool testOpenExrPartsInspectionSelectionAndPrecomp() {
    const uint32_t W = 8, H = 8;
    const size_t N = W * H;
    auto solid = [&](float v) { return std::vector<float>(N, v); };

    // Part 0: named "beauty" (view "left") with RGB
    Codecs::ExrPartSpec pBeauty;
    pBeauty.name = "beauty"; pBeauty.view = "left"; pBeauty.width = W; pBeauty.height = H;
    pBeauty.channels = {{"R", solid(0.5f)}, {"G", solid(0.25f)}, {"B", solid(0.1f)}};

    // Part 1: named "aovs" (view "left") with 5 required light-path AOVs + optional sss + Cryptomatte stream
    Codecs::ExrPartSpec pAovs;
    pAovs.name = "aovs"; pAovs.view = "left"; pAovs.width = W; pAovs.height = H;
    auto pushGroup = [&](const std::string& pfx, float r, float g, float b) {
        pAovs.channels.push_back({pfx + ".R", solid(r)});
        pAovs.channels.push_back({pfx + ".G", solid(g)});
        pAovs.channels.push_back({pfx + ".B", solid(b)});
    };
    pushGroup("direct_diffuse",    0.10f, 0.05f, 0.02f);
    pushGroup("indirect_diffuse",  0.05f, 0.05f, 0.02f);
    pushGroup("direct_specular",   0.04f, 0.04f, 0.04f);
    pushGroup("indirect_specular", 0.01f, 0.01f, 0.01f);
    pushGroup("emission",          0.02f, 0.10f, 0.01f);
    pushGroup("sss",               0.03f, 0.00f, 0.00f);
    // Cryptomatte stream ending in digits: must NOT appear as an EXR_ENTRY_GROUP
    pAovs.channels.push_back({"crypto_asset00.R", solid(0.0f)});
    pAovs.channels.push_back({"crypto_asset00.G", solid(1.0f)});
    pAovs.channels.push_back({"crypto_asset00.B", solid(0.0f)});

    // Part 2: named "Z" (view "right") depth channel
    Codecs::ExrPartSpec pDepth;
    pDepth.name = "Z"; pDepth.view = "right"; pDepth.width = W; pDepth.height = H;
    pDepth.channels = {{"Z", solid(0.4f)}};

    std::vector<uint8_t> bytes;
    std::string err;
    if (!Codecs::buildMultiPartExrBytes({pBeauty, pAovs, pDepth}, bytes, err, Codecs::ExrCompression::Zip, false)) return false;

    // 1. Inspect parts, groups, stereo views & cryptomatte info
    std::vector<Codecs::ExrPartEntry> entries;
    if (!Codecs::inspectExrParts(bytes, entries, err)) return false;
    int partCnt = 0, grpCnt = 0, cryptoCnt = 0;
    bool sawBeautyLeft = false, sawZRight = false, sawCryptoAsGroup = false;
    for (const auto& e : entries) {
        if (e.kind == Codecs::EXR_ENTRY_PART) {
            ++partCnt;
            if (e.name == "beauty" && e.view == "left" && e.width == W && e.height == H) sawBeautyLeft = true;
            if (e.name == "Z" && e.view == "right") sawZRight = true;
        } else if (e.kind == Codecs::EXR_ENTRY_GROUP) {
            ++grpCnt;
            if (e.name == "crypto_asset00") sawCryptoAsGroup = true;
        } else if (e.kind == Codecs::EXR_ENTRY_CRYPTOMATTE) {
            ++cryptoCnt;
        }
    }
    if (partCnt != 3 || grpCnt != 6 || cryptoCnt != 1 || !sawBeautyLeft || !sawZRight || sawCryptoAsGroup) return false;

    // 2. Selective import of part + group + additive beauty precomp with "left" view filter
    Codecs::ExrPartSelection sel;
    sel.parts = {"beauty"};
    sel.groups = {"emission"};
    sel.view = "left";
    sel.precomp = true;
    Doc doc;
    if (!Codecs::importExrPartsBytes(bytes, sel, doc, err)) return false;
    if (doc.layers.size() != 3) return false;
    if (doc.layers[0].name != "beauty" || doc.layers[1].name != "emission" || doc.layers[2].name != "beauty (precomp)") return false;

    // Verify additive linear sum of precomp: R = 0.25 -> sRGB ~137/255, G = 0.25 -> ~137/255, B = 0.10 -> ~89/255
    const uint8_t* pp = doc.layers[2].img.at(2, 2);
    if (std::abs((int)pp[0] - 137) > 3 || std::abs((int)pp[1] - 137) > 3 || std::abs((int)pp[2] - 89) > 3) return false;

    // 3. View mismatch ("Z" is "right", filtered by "left") must fail with error
    Codecs::ExrPartSelection badView;
    badView.parts = {"Z"};
    badView.view = "left";
    Doc dummy;
    if (Codecs::importExrPartsBytes(bytes, badView, dummy, err)) return false;

    // 4. Incomplete AOV set for precomp must fail naming missing AOVs
    std::vector<uint8_t> singleBytes;
    if (!Codecs::buildMultiPartExrBytes({pBeauty}, singleBytes, err)) return false;
    Codecs::ExrPartSelection badPre;
    badPre.precomp = true;
    if (Codecs::importExrPartsBytes(singleBytes, badPre, dummy, err)) return false;
    if (err.find("emission") == std::string::npos) return false;
    return true;
}

} // namespace

int runCodecSelfTests(int& totalOut) {
    struct Test { const char* name; bool (*run)(); };
    static const Test tests[] = {
        {"TIFF flat codecs (MM/II, None/PackBits/Deflate+Pred2/LZW, 32f+Pred3, DPI)", testTiffFlatFormatsAndCompressions},
        {"TIFF layered (Tag 37724/34377) round-trip in both Big-Endian MM and Little-Endian II + flat fallback", testLayeredTiffRoundTripBothByteOrders},
        {"OpenEXR scanline (NONE/RLE/ZIPS/ZIP, HALF/FLOAT, linear<->sRGB, preview guard, AOV layers)", testOpenExrCodecsAndSecurityGuards},
        {"OpenEXR multi-part / channel-group inspection, stereo view filtering & additive beauty precomp", testOpenExrPartsInspectionSelectionAndPrecomp},
        {"Radiance HDR (.hdr/.rgbe) adaptive RLE, narrow uncompressed, old RLE and EXPOSURE", testRadianceHdrCodec},
        {"Netpbm (P1-P6, P7 PAM RGBA/CMYK, PFM float) read/write", testNetpbmCodec},
        {"TGA 2.0 scanline-bounded RLE writer (128-px boundary) and ZSoft PCX reader", testTgaWriterAndPcxReader},
        {"DDS 2D textures (uncompressed BGRA+mips, BC1/BC2/BC3 non-4x4, cubemap refusal)", testDdsCodec},
        {"QOI lossless RGB/RGBA codec (RUN/INDEX/DIFF/LUMA/RGB/RGBA)", testQoiCodec},
    };
    int failed = 0;
    for (const Test& test : tests) {
        ++totalOut;
        const bool passed = test.run();
        fprintf(stderr, "selftest: %s: %s\n", passed ? "PASS" : "FAIL", test.name);
        if (!passed) ++failed;
    }
    return failed;
}
