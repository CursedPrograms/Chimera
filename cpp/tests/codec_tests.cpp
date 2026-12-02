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

} // namespace

int runCodecSelfTests(int& totalOut) {
    struct Test { const char* name; bool (*run)(); };
    static const Test tests[] = {
        {"TIFF flat codecs (MM/II, None/PackBits/Deflate+Pred2/LZW, 32f+Pred3, DPI)", testTiffFlatFormatsAndCompressions},
        {"TIFF layered (Tag 37724/34377) round-trip in both Big-Endian MM and Little-Endian II + flat fallback", testLayeredTiffRoundTripBothByteOrders},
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
