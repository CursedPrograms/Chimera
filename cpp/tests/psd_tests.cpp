// PSD/PSB codec and importer self-tests ported from PhotoCraft
// (crates/psd/src/{header,blend,io,compression,descriptor,tagged,resources,layer,rows,pixels,tree,file}.rs,
//  crates/codecs/src/lab.rs, crates/io/src/psd_import/tests.rs).

#include "psd.h"
#include "blend.h"
#include "doc.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <set>
#include <string>
#include <vector>

using namespace Psd;

namespace {

// Helper: build a small multi-layer PSD/PSB file in memory (after PhotoCraft testgen::small / layered).
PsdFile makeTestPsd(Version version, ColorMode cm, uint16_t depth, Compression comp) {
    PsdFile f;
    const uint16_t cc = ColorModeValue(cm).colorChannels().value_or(3);
    const uint16_t ch = uint16_t(cc + 1);
    f.header = Header::make(version, 4, 3, ch, depth, cm);
    if (cm == ColorMode::Indexed) {
        f.colorModeData.resize(768, 0);
        for (int i = 0; i < 256; ++i) {
            f.colorModeData[i] = uint8_t(i);
            f.colorModeData[256 + i] = uint8_t(255 - i);
            f.colorModeData[512 + i] = uint8_t((i * 3) & 255);
        }
        f.header.channels = 1;
    }
    f.resources.push_back(ImageResource::make(ResId::RESOLUTION_INFO, ResolutionInfo::fromDpi(144.0).toBytes()));
    f.resources.push_back(ImageResource::versionInfoResource(true));

    auto makePlane = [&](size_t w, size_t h, uint8_t val) -> std::vector<uint8_t> {
        const size_t rb = Psd::rowBytes(w, depth);
        std::vector<uint8_t> out(rb * h, 0);
        if (depth == 1) {
            std::fill(out.begin(), out.end(), val ? 0xFF : 0x00);
        } else if (depth == 8) {
            std::fill(out.begin(), out.end(), val);
        } else if (depth == 16) {
            const uint16_t s = uint16_t((uint32_t(val) * 65535u + 127u) / 255u);
            for (size_t i = 0; i < w * h; ++i) {
                out[2 * i] = uint8_t(s >> 8);
                out[2 * i + 1] = uint8_t(s);
            }
        } else if (depth == 32) {
            const float fv = float(val) / 255.0f;
            uint32_t bits = 0;
            std::memcpy(&bits, &fv, 4);
            for (size_t i = 0; i < w * h; ++i) {
                out[4 * i] = uint8_t(bits >> 24);
                out[4 * i + 1] = uint8_t(bits >> 16);
                out[4 * i + 2] = uint8_t(bits >> 8);
                out[4 * i + 3] = uint8_t(bits);
            }
        }
        return out;
    };

    // Merged image data
    std::vector<uint8_t> merged;
    for (uint16_t c = 0; c < f.header.channels; ++c) {
        const uint8_t v = (c == cc) ? 255 : uint8_t(40 + c * 50);
        auto p = makePlane(4, 3, v);
        merged.insert(merged.end(), p.begin(), p.end());
    }
    ImageData::encode(comp, merged.data(), merged.size(), f.header, f.imageData);

    // Add 2 layers if layered color mode
    if (cm != ColorMode::Indexed && cm != ColorMode::Bitmap && cm != ColorMode::Multichannel && depth != 1) {
        LayerInfo li;
        li.mergedAlpha = true;
        for (int k = 0; k < 2; ++k) {
            LayerRecord rec;
            rec.rect = PsdRect::fromXYWH(k, 0, 3, 2);
            rec.blendMode = (k == 0) ? PsdBlendMode(BlendModeKind::Normal) : PsdBlendMode(BlendModeKind::Multiply);
            rec.opacity = (k == 0) ? 255 : 200;
            rec.name = encodeLegacyName(k == 0 ? "Base" : "Top");
            rec.blocks.push_back(TaggedBlock::unicodeName(k == 0 ? "Base" : "Top \xC3\xA9"));
            rec.blocks.push_back(TaggedBlock::layerId(uint32_t(k + 10)));
            rec.blocks.push_back(TaggedBlock::fillOpacity(k == 0 ? 255 : 128));
            rec.blendingRanges = BlendingRanges::full(cc);

            for (uint16_t c = 0; c < cc; ++c) {
                auto p = makePlane(3, 2, uint8_t(k == 0 ? (20 + c * 60) : (200 - c * 40)));
                ChannelData cd;
                ChannelData::encode(int16_t(c), comp, p.data(), p.size(), 3, 2, depth, version, cd);
                rec.channels.push_back(std::move(cd));
            }
            {
                auto p = makePlane(3, 2, 255);
                ChannelData cd;
                ChannelData::encode(CHANNEL_TRANSPARENCY, comp, p.data(), p.size(), 3, 2, depth, version, cd);
                rec.channels.push_back(std::move(cd));
            }
            if (k == 0) {
                rec.mask.kind = MaskData::Parsed;
                rec.mask.mask = LayerMask::make(PsdRect::fromXYWH(0, 0, 2, 2), 0, LayerMask::FLAG_RELATIVE);
                auto mp = makePlane(2, 2, 180);
                ChannelData mcd;
                ChannelData::encode(CHANNEL_USER_MASK, comp, mp.data(), mp.size(), 2, 2, depth, version, mcd);
                rec.channels.push_back(std::move(mcd));
            }
            li.layers.push_back(std::move(rec));
        }
        f.layerInfo = std::move(li);
        f.globalLayerMask = GlobalLayerMask::photoshopDefault();
        if (depth == 16 || depth == 32) {
            f.layerInfoPlacement.isGlobalBlock = true;
            f.layerInfoPlacement.index = 0;
            f.layerInfoPlacement.signature = {'8', 'B', 'I', 'M'};
            f.layerInfoPlacement.key = (depth == 16) ? std::array<uint8_t, 4>{'L','r','1','6'}
                                                     : std::array<uint8_t, 4>{'L','r','3','2'};
        }
    }
    return f;
}

// ---- 1. Header tests (after PhotoCraft crates/psd/src/header.rs) ----
bool testHeader() {
    PsdFile f;
    f.header = Header::make(Version::Psb, 1000, 20, 4, 16, ColorMode::Cmyk);
    std::vector<uint8_t> bytes;
    // Direct round-trip through minimal file
    f.imageData.compression = Compression::Raw;
    f.imageData.data.assign(size_t(4) * 20 * 1000 * 2, 0);
    if (f.toBytes(bytes)) return false;
    PsdFile back;
    if (PsdFile::fromBytes(bytes.data(), bytes.size(), back)) return false;
    if (back.header != f.header) return false;

    // Bad signature
    auto badSig = bytes;
    badSig[0] = 'X';
    if (PsdFile::fromBytes(badSig.data(), badSig.size(), back).kind != ErrorKind::InvalidSignature) return false;

    // Bad version
    auto badVer = bytes;
    badVer[5] = 3;
    if (PsdFile::fromBytes(badVer.data(), badVer.size(), back).kind != ErrorKind::UnsupportedVersion) return false;

    // Limits
    const Header badHeaders[] = {
        Header::make(Version::Psd, 300001, 1, 1, 8, ColorMode::Rgb),
        Header::make(Version::Psd, 0, 1, 1, 8, ColorMode::Rgb),
        Header::make(Version::Psd, 1, 0, 1, 8, ColorMode::Rgb),
        Header::make(Version::Psb, 0, 0, 1, 8, ColorMode::Rgb),
        Header::make(Version::Psd, 1, 1, 0, 8, ColorMode::Rgb),
        Header::make(Version::Psd, 1, 1, 57, 8, ColorMode::Rgb),
        Header::make(Version::Psd, 1, 1, 3, 12, ColorMode::Rgb),
    };
    for (const auto& bh : badHeaders) {
        if (!bh.validate()) return false;
    }

    // Color modes & rowBytes
    for (uint16_t v = 0; v < 20; ++v) {
        if (ColorModeValue(v).raw != v) return false;
    }
    if (ColorModeValue(5).isKnown()) return false;
    if (ColorModeValue(ColorMode::Rgb).colorChannels() != uint16_t(3)) return false;
    if (rowBytes(9, 1) != 2 || rowBytes(8, 1) != 1 || rowBytes(0, 1) != 0) return false;
    if (rowBytes(3, 8) != 3 || rowBytes(3, 16) != 6 || rowBytes(3, 32) != 12) return false;
    return true;
}

// ---- 2. Blend mode tests (after PhotoCraft crates/psd/src/blend.rs) ----
bool testBlendModes() {
    std::set<std::array<uint8_t, 4>> keys;
    for (int i = int(BlendModeKind::PassThrough); i <= int(BlendModeKind::Luminosity); ++i) {
        const PsdBlendMode m(static_cast<BlendModeKind>(i));
        const auto k = m.key();
        if (PsdBlendMode::fromKey(k) != m) return false;
        keys.insert(k);
    }
    if (keys.size() != 28) return false;
    const auto unk = PsdBlendMode::fromKey({'z', 'z', 'z', 'z'});
    if (unk.kind != BlendModeKind::Unknown || unk.key() != std::array<uint8_t, 4>{'z','z','z','z'}) return false;
    if (PsdBlendMode(BlendModeKind::Multiply).key() != std::array<uint8_t, 4>{'m','u','l',' '}) return false;
    if (PsdBlendMode::fromKey({'s','m','u','d'}).kind != BlendModeKind::Exclusion) return false;
    if (PsdBlendMode::fromKey({'i','d','i','v'}).kind != BlendModeKind::ColorBurn) return false;

    // Chimera round-trip for all 27 layer blend modes + PassThrough
    for (int bm = 0; bm < BM_Count; ++bm) {
        const auto p = chimeraBlendToPsd(bm, false);
        bool isPass = true, wasUnk = true;
        if (psdBlendToChimera(p, &isPass, &wasUnk) != bm || isPass || wasUnk) return false;
    }
    bool isPass = false;
    psdBlendToChimera(chimeraBlendToPsd(BM_Normal, true), &isPass);
    if (!isPass) return false;
    return true;
}

// ---- 3. IO tests (after PhotoCraft crates/psd/src/io.rs) ----
bool testIoHelpers() {
    const uint8_t data[] = {0x00, 0x01, 0xFF, 0xFE, 0x00, 0x00, 0x00, 0x02};
    Reader r(data, sizeof(data));
    uint16_t u16v = 0; int16_t i16v = 0; uint32_t u32v = 0; uint8_t u8v = 0;
    if (r.u16(u16v) || u16v != 1) return false;
    if (r.i16(i16v) || i16v != -2) return false;
    if (r.u32(u32v) || u32v != 2) return false;
    if (!r.empty()) return false;
    if (r.u8(u8v).kind != ErrorKind::UnexpectedEof) return false;

    const uint8_t shortBuf[] = {1, 2};
    Reader sr(shortBuf, 2);
    Error e = sr.u32(u32v);
    if (e.kind != ErrorKind::UnexpectedEof || e.offset != 0 || e.needed != 2) return false;

    const uint8_t z8[8] = {};
    Reader cr(z8, 8);
    if (!cr.checkCount((std::numeric_limits<uint64_t>::max)(), 4)) return false;
    if (cr.checkCount(2, 4)) return false;
    if (!cr.checkCount(3, 4)) return false;

    // len patch roundtrip
    std::vector<uint8_t> v;
    size_t at = beginLen(v, false);
    const uint8_t d3[] = {1, 2, 3};
    putBytes(v, d3, 3);
    if (endLen(v, at, false)) return false;
    if (v != std::vector<uint8_t>({0, 0, 0, 3, 1, 2, 3})) return false;
    v.clear();
    at = beginLen(v, true);
    putU8(v, 9);
    if (endLen(v, at, true)) return false;
    if (v != std::vector<uint8_t>({0, 0, 0, 0, 0, 0, 0, 1, 9})) return false;

    // Pascal padding
    struct PCase { std::string name; size_t align; size_t total; };
    const PCase pcases[] = {{"", 2, 2}, {"a", 2, 2}, {"ab", 2, 4}, {"", 4, 4}, {"abc", 4, 4}, {"abcd", 4, 8}};
    for (const auto& pc : pcases) {
        std::vector<uint8_t> out;
        std::vector<uint8_t> nm(pc.name.begin(), pc.name.end());
        writePascal(out, nm, pc.align);
        if (out.size() != pc.total) return false;
        Reader pr(out);
        std::vector<uint8_t> back;
        if (readPascal(pr, pc.align, back) || back != nm || !pr.empty()) return false;
    }

    // Legacy names & Unicode units
    if (decodeLegacyName({'L','a','y','e','r',' ','1'}) != "Layer 1") return false;
    if (decodeLegacyName({0x41, 0xE9}) != "A\xC3\xA9") return false;
    if (encodeLegacyName("h\xC3\xA9llo") != std::vector<uint8_t>({'h','?','l','l','o'})) return false;
    std::vector<uint8_t> uout;
    writeUnicodeUnits(uout, {0x48, 0x69, 0});
    Reader ur(uout);
    std::vector<uint16_t> uback;
    if (readUnicodeUnits(ur, uback) || uback != std::vector<uint16_t>({0x48, 0x69, 0})) return false;
    const uint8_t badu[] = {0xFF, 0xFF, 0xFF, 0xFF};
    Reader bur(badu, 4);
    if (!readUnicodeUnits(bur, uback)) return false;
    return true;
}

// ---- 4. Compression tests (after PhotoCraft crates/psd/src/compression/tests.rs) ----
bool testPackBitsAndPrediction() {
    auto pbRt = [](const std::vector<uint8_t>& src, std::vector<uint8_t>& enc) -> bool {
        enc = packbitsEncodeVec(src.data(), src.size());
        std::vector<uint8_t> dec;
        if (packbitsDecode(enc.data(), enc.size(), src.size(), dec)) return false;
        return dec == src;
    };
    std::vector<uint8_t> enc;
    if (!pbRt({}, enc) || !enc.empty()) return false;
    if (!pbRt({7}, enc) || enc != std::vector<uint8_t>({0, 7})) return false;
    if (!pbRt({5, 5}, enc) || enc != std::vector<uint8_t>({0xFF, 5})) return false;
    if (!pbRt(std::vector<uint8_t>(128, 9), enc) || enc != std::vector<uint8_t>({0x81, 9})) return false;
    if (!pbRt(std::vector<uint8_t>(129, 9), enc) || enc != std::vector<uint8_t>({0x81, 9, 0, 9})) return false;
    if (!pbRt(std::vector<uint8_t>(256, 1), enc) || enc != std::vector<uint8_t>({0x81, 1, 0x81, 1})) return false;
    if (!pbRt({1, 2, 3, 3, 3}, enc) || enc != std::vector<uint8_t>({1, 1, 2, 0xFE, 3})) return false;

    // Never emits -128 noop
    for (size_t n = 0; n < 300; ++n) {
        std::vector<uint8_t> src(n);
        for (size_t i = 0; i < n; ++i) src[i] = uint8_t((i / 3) % 5);
        if (!pbRt(src, enc)) return false;
        size_t i = 0;
        while (i < enc.size()) {
            const int8_t h = static_cast<int8_t>(enc[i]);
            if (h == -128) return false;
            i += (h >= 0) ? (size_t(h) + 2) : 2;
        }
    }
    // Decode noop skipped & decode errors
    std::vector<uint8_t> dec;
    const uint8_t noop[] = {0x80, 0, 42};
    if (packbitsDecode(noop, 3, 1, dec) || dec != std::vector<uint8_t>({42})) return false;
    if (!packbitsDecode(nullptr, 0, 1, dec)) return false;
    const uint8_t truncLit[] = {2, 1, 2};
    if (!packbitsDecode(truncLit, 3, 3, dec)) return false;
    const uint8_t truncRun[] = {0xFE};
    if (!packbitsDecode(truncRun, 1, 3, dec)) return false;
    const uint8_t overRun[] = {0xFD, 1};
    if (!packbitsDecode(overRun, 2, 3, dec)) return false;
    const uint8_t overLit[] = {3, 1, 2, 3, 4};
    if (!packbitsDecode(overLit, 5, 3, dec)) return false;

    // Output length overflow error
    std::vector<uint8_t> outOv = {7};
    const uint8_t a2[] = {0x00, 0xAA};
    if (packbitsDecodeInto(a2, 2, (std::numeric_limits<size_t>::max)(), outOv).kind != ErrorKind::LimitExceeded) return false;
    if (outOv != std::vector<uint8_t>({7})) return false;

    // Known prediction vectors (8, 16, 32-bit)
    {
        PlaneLayout l{1, 4, 1, 8, Version::Psd};
        std::vector<uint8_t> v = {10, 12, 11, 255};
        if (predict(v, l) || v != std::vector<uint8_t>({10, 2, 255, 244})) return false;
        if (unpredict(v, l) || v != std::vector<uint8_t>({10, 12, 11, 255})) return false;
    }
    {
        PlaneLayout l{1, 3, 1, 16, Version::Psd};
        std::vector<uint8_t> v = {0x01, 0x00, 0x01, 0x05, 0x00, 0x00};
        if (predict(v, l) || v != std::vector<uint8_t>({0x01, 0x00, 0x00, 0x05, 0xFE, 0xFB})) return false;
        if (unpredict(v, l) || v != std::vector<uint8_t>({0x01, 0x00, 0x01, 0x05, 0x00, 0x00})) return false;
    }
    {
        PlaneLayout l{1, 2, 1, 32, Version::Psd};
        const std::vector<uint8_t> orig = {0xAA, 0xBB, 0xCC, 0xDD, 0x11, 0x22, 0x33, 0x44};
        std::vector<uint8_t> v = orig;
        if (predict(v, l)) return false;
        std::vector<uint8_t> expect = {0xAA, 0x11, 0xBB, 0x22, 0xCC, 0x33, 0xDD, 0x44};
        for (size_t i = 7; i >= 1; --i) expect[i] = uint8_t(expect[i] - expect[i - 1]);
        if (v != expect) return false;
        if (unpredict(v, l) || v != orig) return false;
    }
    return true;
}

bool testAllCodecsAndZlibValidation() {
    // All codecs roundtrip across all depths, PSD and PSB, edge sizes
    const Version versions[] = {Version::Psd, Version::Psb};
    const uint16_t depths[] = {1, 8, 16, 32};
    const std::pair<size_t, size_t> dims[] = {{0, 0}, {1, 1}, {3, 2}, {17, 5}, {0, 3}, {4, 0}};
    const size_t planeCounts[] = {1, 3};
    const Compression comps[] = {Compression::Raw, Compression::Rle, Compression::Zip, Compression::ZipPrediction};

    for (Version ver : versions) {
        for (uint16_t d : depths) {
            for (auto [w, h] : dims) {
                for (size_t pl : planeCounts) {
                    PlaneLayout l{pl, w, h, d, ver};
                    size_t n = 0;
                    if (l.decodedLen(n)) return false;
                    std::vector<uint8_t> src(n);
                    for (size_t i = 0; i < n; ++i) src[i] = uint8_t((i * 7 + i / 5) % 251);
                    for (Compression c : comps) {
                        std::vector<uint8_t> enc, dec;
                        if (encodePlanes(c, src.data(), src.size(), l, enc)) return false;
                        if (validatePlanes(c, enc.data(), enc.size(), l)) return false;
                        if (decodePlanes(c, enc.data(), enc.size(), l, dec)) return false;
                        if (dec != src) return false;
                    }
                }
            }
        }
    }

    // RLE count width PSD vs PSB
    {
        const std::vector<uint8_t> z4(4, 0);
        std::vector<uint8_t> psd, psb, dummy;
        if (encodePlanes(Compression::Rle, z4.data(), 4, {1, 2, 2, 8, Version::Psd}, psd)) return false;
        if (encodePlanes(Compression::Rle, z4.data(), 4, {1, 2, 2, 8, Version::Psb}, psb)) return false;
        if (psd != std::vector<uint8_t>({0, 2, 0, 2, 0xFF, 0, 0xFF, 0})) return false;
        if (psb != std::vector<uint8_t>({0, 0, 0, 2, 0, 0, 0, 2, 0xFF, 0, 0xFF, 0})) return false;
        if (!decodePlanes(Compression::Rle, psd.data(), psd.size(), {1, 2, 2, 8, Version::Psb}, dummy)) return false;
    }

    // checked_zip_validates_trailer_size_and_padding_budget
    {
        PlaneLayout l{1, 3, 1, 8, Version::Psd};
        const uint8_t d3[] = {1, 2, 3};
        std::vector<uint8_t> dec;
        for (Compression c : {Compression(Compression::Zip), Compression(Compression::ZipPrediction)}) {
            std::vector<uint8_t> enc;
            if (encodePlanes(c, d3, 3, l, enc)) return false;
            for (size_t cut = 0; cut < enc.size(); ++cut) {
                if (!decodePlanes(c, enc.data(), cut, l, dec)) return false;
                if (!validatePlanes(c, enc.data(), cut, l)) return false;
            }
            auto corrupt = enc;
            corrupt.back() ^= 1;
            if (!decodePlanes(c, corrupt.data(), corrupt.size(), l, dec)) return false;
            if (!validatePlanes(c, corrupt.data(), corrupt.size(), l)) return false;
        }
        const uint8_t d4[] = {1, 2, 3, 0};
        auto padded = zipCompress(d4, 4);
        if (decodePlanes(Compression::Zip, padded.data(), padded.size(), l, dec) || dec != std::vector<uint8_t>({1, 2, 3})) return false;
        std::vector<uint8_t> bombRaw((size_t(1) << 20) + 4, 0);
        auto bomb = zipCompress(bombRaw.data(), bombRaw.size());
        if (!decodePlanes(Compression::Zip, bomb.data(), bomb.size(), l, dec)) return false;
        if (!validatePlanes(Compression::Zip, bomb.data(), bomb.size(), l)) return false;
    }

    // zip_over_budget_is_not_decompressed_at_parse (#2926)
    {
        PlaneLayout huge{4, 300000, 300000, 8, Version::Psb};
        const uint8_t garbage[] = {0xDE, 0xAD, 0xBE, 0xEF, 1, 2, 3};
        std::vector<uint8_t> dec;
        for (Compression c : {Compression(Compression::Zip), Compression(Compression::ZipPrediction)}) {
            if (validatePlanes(c, garbage, sizeof(garbage), huge)) return false;
            if (decodePlanes(c, garbage, sizeof(garbage), huge, dec).kind != ErrorKind::LimitExceeded) return false;
        }
        PlaneLayout tiny{1, 4, 4, 8, Version::Psd};
        if (!validatePlanes(Compression::Zip, garbage, sizeof(garbage), tiny)) return false;
    }

    // zip_decompress exact, prefix, bomb bounded, absurd expected
    {
        std::vector<uint8_t> src(50000);
        for (size_t i = 0; i < src.size(); ++i) src[i] = uint8_t(i % 251);
        auto z = zipCompress(src.data(), src.size());
        std::vector<uint8_t> out;
        if (zipDecompress(z.data(), z.size(), src.size(), out) || out != src) return false;
        if (zipDecompress(z.data(), z.size(), 1000, out) || out.size() != 1000 || std::memcmp(out.data(), src.data(), 1000) != 0) return false;
        if (!zipDecompress(z.data(), z.size(), src.size() + 1, out)) return false;
        if (zipDecompress(z.data(), z.size(), 0, out) || !out.empty()) return false;
        if (!zipDecompress(z.data(), z.size(), size_t(1) << 40, out)) return false;
    }

    // decoded_len_allows_large_psb_planes (#375)
    if (sizeof(size_t) >= 8) {
        size_t dl = 0;
        if (PlaneLayout{3, 30000, 30000, 8, Version::Psb}.decodedLen(dl) || dl != 2700000000ULL) return false;
        if (PlaneLayout{1, 33000, 33000, 16, Version::Psb}.decodedLen(dl) || dl != 2178000000ULL) return false;
        if (!PlaneLayout{4, 40000, 40000, 16, Version::Psb}.decodedLen(dl)) return false;
    }
    return true;
}

// ---- 5. Descriptor tests (after PhotoCraft crates/psd/src/descriptor.rs) ----
bool testDescriptors() {
    auto mkClass = [](const std::string& nm, const std::string& cid) {
        return Class{UnicodeString::fromUtf8(nm), Id::make(cid)};
    };
    Descriptor d = Descriptor::make("null");
    d.with("Nm  ", Value::makeText(UnicodeString::fromUtf8Nul("Hello \xF0\x9F\x98\x80")))
     .with("Opct", Value::makeUnitFloat("#Prc", 75.5))
     .with("enab", Value::makeBool(true))
     .with("long", Value::makeInt(-5))
     .with("comp", Value::makeLargeInt(int64_t(1) << 40))
     .with("doub", Value::makeDouble(0.25))
     .with("Md  ", Value::makeEnum("BlnM", "Mltp"))
     .with("artboardRect", Value::makeDesc(Descriptor::make("classFloatRect").with("Top ", Value::makeDouble(1.0))))
     .with("list", Value::makeList({Value::makeInt(1), Value::makeText(UnicodeString::fromUtf8("x"))}))
     .with("tdta", Value::makeRawData({0xDE, 0xAD}));

    // Verify STRING_IDS ("warp", "list", "time") use Str, not Code!
    if (Id::make("warp").isCode || Id::make("list").isCode || Id::make("time").isCode) return false;
    if (!Id::make("Nm  ").isCode) return false;

    // Add Reference, ClassVal, GlobalClass, GlobalObject, Alias, Path, ObjectArray
    Value refVal;
    refVal.kind = Value::Reference;
    {
        ReferenceItem it; it.kind = ReferenceItem::Property; it.cls = mkClass("", "Lyr "); it.key = Id::make("Nm  ");
        refVal.refs.push_back(it);
    }
    {
        ReferenceItem it; it.kind = ReferenceItem::Identifier; it.cls = mkClass("", "Lyr "); it.id = 7;
        refVal.refs.push_back(it);
    }
    {
        ReferenceItem it; it.kind = ReferenceItem::Offset; it.cls = mkClass("", "Lyr "); it.offset = -1;
        refVal.refs.push_back(it);
    }
    d.with("null", std::move(refVal));

    Value obAr;
    obAr.kind = Value::ObjectArray;
    obAr.obArPrefix = 16;
    Descriptor obBody = Descriptor::make("rationalPoint");
    Value unfl;
    unfl.kind = Value::UnitFloats;
    unfl.unit = {'#','P','x','l'};
    unfl.floats = {1.0, 2.0};
    obBody.with("Hrzn", unfl);
    obAr.desc = std::make_shared<Descriptor>(obBody);
    d.with("ObAr", obAr);

    VersionedDescriptor vd = VersionedDescriptor::make(d);
    auto bytes = vd.toBytes();
    VersionedDescriptor back;
    if (VersionedDescriptor::fromBytes(bytes.data(), bytes.size(), back)) return false;
    if (back != vd) return false;
    if (back.toBytes() != bytes) return false;

    // parsePrefix allows trailing bytes
    auto withTail = bytes;
    withTail.push_back(0xAA);
    size_t consumed = 0;
    VersionedDescriptor back2;
    if (VersionedDescriptor::parsePrefix(withTail.data(), withTail.size(), back2, consumed)) return false;
    if (consumed != bytes.size() || back2 != vd) return false;
    if (!VersionedDescriptor::fromBytes(withTail.data(), withTail.size(), back2)) return false;
    return true;
}

// ---- 6. Tagged blocks & Resources tests (after PhotoCraft tagged.rs & resources.rs) ----
bool testTaggedBlocksAndResources() {
    auto bUni = TaggedBlock::unicodeName("Ebene \xC3\xA4\xF0\x9F\x98\x80");
    if (bUni.data.size() % 4 != 0) return false;
    if (bUni.parseUnicodeName() != std::string("Ebene \xC3\xA4\xF0\x9F\x98\x80")) return false;

    auto bSec = TaggedBlock::sectionDivider(2, PsdBlendMode(BlendModeKind::PassThrough), 1);
    auto sd = bSec.parseSectionDivider();
    if (!sd.has_value() || !sd->isClosedFolder() || sd->blendMode != PsdBlendMode(BlendModeKind::PassThrough) || sd->subType != 1u) return false;

    if (TaggedBlock::layerId(7).parseLayerId() != 7u) return false;
    if (TaggedBlock::fillOpacity(128).parseFillOpacity() != 128u) return false;
    if (TaggedBlock::protection(0x80000000u).parseProtection() != 0x80000000u) return false;
    if (TaggedBlock::sheetColor(3).parseSheetColor() != 3u) return false;

    // PSB long keys
    if (!usesLongLength(Version::Psb, {'L','r','1','6'})) return false;
    if (usesLongLength(Version::Psd, {'L','r','1','6'})) return false;
    if (!usesLongLength(Version::Psb, {'a','r','t','d'})) return false;
    if (usesLongLength(Version::Psb, {'l','u','n','i'})) return false;

    // Odd block padding roundtrip
    std::vector<TaggedBlock> blocks = {TaggedBlock::make("abcd", {1, 2, 3}), TaggedBlock::make("efgh", {4, 5})};
    std::vector<uint8_t> bout;
    if (writeBlocks(bout, blocks, Version::Psd, 2)) return false;
    Reader br(bout);
    std::vector<TaggedBlock> bback;
    std::vector<uint8_t> trailing;
    if (readBlocks(br, Version::Psd, 2, bback, trailing) || bback != blocks || !trailing.empty()) return false;

    // Resources: odd padding, named, ResolutionInfo, VersionInfo matching Photoshop 2026 bytes
    std::vector<ImageResource> res = {
        ImageResource::make(1000, {1, 2, 3}),
        ImageResource::make(ResId::RESOLUTION_INFO, ResolutionInfo::fromDpi(300.0).toBytes()),
        ImageResource::versionInfoResource(true),
    };
    res[0].name = {'p', 'a', 't', 'h'};
    std::vector<uint8_t> rout;
    if (writeResourceSection(rout, res)) return false;
    Reader rr(rout);
    std::vector<ImageResource> rback;
    if (readResourceSection(rr, rback) || rback != res) return false;

    ResolutionInfo ri;
    if (ResolutionInfo::fromBytes(rback[1].data.data(), rback[1].data.size(), ri)) return false;
    if (std::fabs(ri.hRes() - 300.0) > 1e-6 || std::fabs(ri.vRes() - 300.0) > 1e-6) return false;

    VersionInfo vi;
    if (VersionInfo::fromBytes(rback[2].data.data(), rback[2].data.size(), vi)) return false;
    if (!vi.hasRealMergedData || vi.writer.toStringLossy() != "Adobe Photoshop" || vi.reader.toStringLossy() != "Adobe Photoshop 2026") return false;
    return true;
}

// ---- 7. LayerMask Photoshop vs Spec layout, LayerInfo, RowDecoder (after layer/tests.rs & rows.rs) ----
bool testLayersMasksAndRowDecoder() {
    // Photoshop layout: real mask fields before mask parameters (psd-tools mask-density-layervectormask.psd)
    {
        std::vector<uint8_t> d;
        PsdRect::fromXYWH(15, -1, 18, 10).write(d);
        d.push_back(0);
        d.push_back(LayerMask::FLAG_PARAMETERS | 8);
        d.push_back(0);
        d.push_back(255);
        PsdRect::fromXYWH(0, 0, 32, 8).write(d);
        d.push_back(0x05);
        d.push_back(64);
        d.push_back(64);
        d.push_back(0);
        LayerMask m;
        if (LayerMask::parse(d.data(), d.size(), m)) return false;
        if (!m.realFirst || !m.real.has_value() || m.real->rect != PsdRect::fromXYWH(0, 0, 32, 8) || m.real->background != 255) return false;
        if (!m.parameters.has_value() || m.parameters->userDensity != 64 || m.parameters->vectorDensity != 64) return false;
        std::vector<uint8_t> re;
        m.write(re);
        if (re != d) return false;
    }

    // Spec layout: density-only record in spec order (#949)
    for (auto [density, right] : std::vector<std::pair<uint8_t, uint32_t>>{{64, 1}, {200, 1}, {64, 300}, {1, 7}}) {
        std::vector<uint8_t> d;
        PsdRect::fromXYWH(0, 0, 1, 1).write(d);
        d.push_back(255);
        d.push_back(LayerMask::FLAG_PARAMETERS);
        d.push_back(0x01);
        d.push_back(density);
        d.push_back(0);
        d.push_back(0);
        PsdRect::fromXYWH(0, 0, right, 1).write(d);
        LayerMask m;
        if (LayerMask::parse(d.data(), d.size(), m)) return false;
        if (m.realFirst || !m.parameters.has_value() || m.parameters->userDensity != density) return false;
        if (!m.real.has_value() || m.real->rect != PsdRect::fromXYWH(0, 0, right, 1)) return false;
        std::vector<uint8_t> re;
        m.write(re);
        if (re != d) return false;
    }

    // LayerInfo roundtrip PSD & PSB, truncation errors
    for (Version v : {Version::Psd, Version::Psb}) {
        auto f = makeTestPsd(v, ColorMode::Rgb, 8, Compression::Rle);
        std::vector<uint8_t> body;
        if (f.layerInfo->writeBody(body, v)) return false;
        LayerInfo back;
        if (LayerInfo::readBody(body.data(), body.size(), v, back)) return false;
        if (back != *f.layerInfo) return false;
        for (size_t cut = 0; cut + 1 < body.size(); ++cut) {
            LayerInfo bad;
            if (!LayerInfo::readBody(body.data(), cut, v, bad)) return false;
        }
    }

    // RowDecoder bands join up to whole plane & damaged RLE row fails its band
    {
        auto f = makeTestPsd(Version::Psd, ColorMode::Rgb, 8, Compression::Rle);
        for (const auto& rec : f.layers()) {
            for (const auto& ch : rec.channels) {
                size_t w = 0, h = 0;
                if (rec.channelRect(ch.id).size(w, h)) return false;
                std::vector<uint8_t> whole;
                if (ch.decode(w, h, 8, Version::Psd, whole)) return false;
                RowDecoder rd;
                if (ch.rowDecoder(w, h, 8, Version::Psd, rd)) return false;
                std::vector<uint8_t> joined;
                for (size_t r = 0; r < h; ++r) {
                    std::vector<uint8_t> band;
                    if (rd.rows(r, r + 1, band)) return false;
                    joined.insert(joined.end(), band.begin(), band.end());
                }
                if (joined != whole) return false;
                std::vector<uint8_t> oob;
                if (!rd.rows(0, h + 1, oob)) return false;
            }
        }
        // Damaged RLE row 1
        ChannelData dmg;
        dmg.id = 0;
        dmg.compression = Compression::Rle;
        dmg.data = {0, 2, 0, 2, 0xFD, 7, 0x01, 9};
        RowDecoder rd;
        if (dmg.rowDecoder(4, 2, 8, Version::Psd, rd)) return false;
        std::vector<uint8_t> band;
        if (rd.rows(0, 1, band) || band != std::vector<uint8_t>(4, 7)) return false;
        if (!rd.rows(1, 2, band)) return false;
        if (!dmg.decode(4, 2, 8, Version::Psd, band)) return false;
    }
    return true;
}

// ---- 8. Pixels, white matte, Lab & Tree tests (after pixels.rs, lab.rs, tree.rs, file.rs) ----
bool testPixelsLabTreeAndFile() {
    // Unpack bits & planeToU8
    std::vector<uint8_t> out;
    const uint8_t bits[] = {0b10100000, 0b10000000};
    if (unpackBits(bits, 2, 3, 2, out) || out != std::vector<uint8_t>({1, 0, 1, 1, 0, 0})) return false;
    const uint8_t u16b[] = {0xFF, 0xFF, 0, 0, 0x80, 0x00};
    if (planeToU8(u16b, 6, 16, 3, 1, out) || out != std::vector<uint8_t>({255, 0, 128})) return false;
    const uint8_t b1[] = {0b10000000};
    if (planeToU8(b1, 1, 1, 2, 1, out) || out != std::vector<uint8_t>({0, 255})) return false;

    // 32-bit float composite white matte removal (after pixels.rs float_composite_removes_white_matte)
    {
        PsdFile f;
        f.header = Header::make(Version::Psd, 1, 1, 4, 32, ColorMode::Rgb);
        std::vector<uint8_t> native;
        for (float v : {0.75f, 0.875f, 1.0f, 0.25f}) {
            uint32_t b = 0; std::memcpy(&b, &v, 4);
            putU32(native, b);
        }
        ImageData::encode(Compression::Raw, native.data(), native.size(), f.header, f.imageData);
        RgbaImage rgba;
        if (f.compositeRgba8(rgba)) return false;
        if (rgba.data != std::vector<uint8_t>({0, 128, 255, 64})) return false;
    }

    // Lab white/black/roundtrip & Lab16 chroma roundtrip
    {
        auto w = srgbToLab({1.0f, 1.0f, 1.0f});
        if (std::fabs(w[0] - 1.0f) > 1e-3f || std::fabs(w[1] - 128.0f / 255.0f) > 1e-3f || std::fabs(w[2] - 128.0f / 255.0f) > 1e-3f) return false;
        if (std::fabs(srgbToLab({0, 0, 0})[0]) > 1e-4f) return false;
        for (auto rgb : std::vector<std::array<float, 3>>{{0.2f, 0.5f, 0.8f}, {0.9f, 0.1f, 0.3f}, {0.5f, 0.5f, 0.5f}}) {
            auto back = labToSrgb(srgbToLab(rgb));
            for (int c = 0; c < 3; ++c) if (std::fabs(rgb[c] - back[c]) > 2e-3f) return false;
        }
        for (uint16_t v : {0u, 32768u, 46154u, 65280u}) {
            if (lab16ChromaToPsd(lab16ChromaToDoc(v)) != v) return false;
        }
    }

    // MacRoman resource 1006 & Unicode 1045 precedence + merged_has_alpha markers
    {
        auto f = makeTestPsd(Version::Psd, ColorMode::Rgb, 8, Compression::Raw);
        f.layerInfo->mergedAlpha = false;
        if (f.mergedHasAlpha()) return false;
        for (const char* k : {"Mtrn", "MTrn", "Mt16", "Mt32"}) {
            auto m = f;
            m.globalBlocks.push_back(TaggedBlock::make(k, {}));
            if (!m.mergedHasAlpha()) return false;
        }
        f.resources.push_back(ImageResource::make(ResId::ALPHA_NAMES_PASCAL, {4, 'c', 'a', 'f', 0x8E}));
        auto names = f.alphaChannelNames();
        if (names.size() != 1 || names[0] != "caf\xC3\xA9") return false;
        f.resources.push_back(ImageResource::make(ResId::ALPHA_NAMES_UNICODE, {0, 0, 0, 1, 0, 'Z'}));
        names = f.alphaChannelNames();
        if (names.size() != 1 || names[0] != "Z") return false;
    }

    // Global Lr16/Lr32 prioritized over compatibility Layer Info section (#4928)
    for (uint16_t d : {uint16_t(16), uint16_t(32)}) {
        auto f = makeTestPsd(Version::Psd, ColorMode::Rgb, d, Compression::Raw);
        std::vector<uint8_t> lrData;
        if (f.layerInfo->writeBody(lrData, Version::Psd)) return false;

        PsdFile compat = f;
        LayerInfo cli;
        LayerRecord dummy;
        dummy.name = {'C','o','m','p','a','t'};
        cli.layers.push_back(dummy);
        compat.layerInfo = cli;
        compat.layerInfoPlacement.isGlobalBlock = false;
        compat.globalBlocks.insert(compat.globalBlocks.begin(), TaggedBlock::make(d == 16 ? "Lr16" : "Lr32", lrData));

        std::vector<uint8_t> bytes;
        if (compat.toBytes(bytes)) return false;
        PsdFile parsed;
        if (PsdFile::fromBytes(bytes.data(), bytes.size(), parsed)) return false;
        if (parsed.layers().size() != 2 || parsed.layers()[0].displayName() != "Base") return false;
        if (!parsed.layerInfoPlacement.isGlobalBlock) return false;
    }

    // Layer tree reconstruction with nested groups and unclosed divider hoisting
    {
        PsdFile f;
        f.header = Header::make(Version::Psd, 4, 4, 3, 8, ColorMode::Rgb);
        auto makeDiv = [](uint32_t kind, const char* nm) {
            LayerRecord r;
            r.name = encodeLegacyName(nm);
            r.blocks.push_back(TaggedBlock::sectionDivider(kind, PsdBlendMode(BlendModeKind::PassThrough)));
            return r;
        };
        auto makeLeaf = [](const char* nm) {
            LayerRecord r;
            r.name = encodeLegacyName(nm);
            return r;
        };
        // Bottom-to-top: L0, </Inner>, L1, Inner(open), </Outer>, L2, Outer(closed), orphan</div, L3
        // Note: Outer wraps [Inner(L1), L2] if we put Outer's divider before Inner!
        auto& ls = f.layersMut();
        ls.push_back(makeLeaf("L0"));
        ls.push_back(makeDiv(3, "</Outer>"));
        ls.push_back(makeDiv(3, "</Inner>"));
        ls.push_back(makeLeaf("L1"));
        ls.push_back(makeDiv(1, "Inner"));
        ls.push_back(makeLeaf("L2"));
        ls.push_back(makeDiv(2, "Outer"));
        ls.push_back(makeDiv(3, "</Orphan>"));
        ls.push_back(makeLeaf("L3"));

        auto tree = f.layerTree();
        if (tree.size() != 3) return false; // L0, Outer, L3
        if (tree[0].isGroup || tree[0].index != 0) return false;
        if (!tree[1].isGroup || tree[1].index != 6 || tree[1].children.size() != 2) return false;
        if (!tree[1].children[0].isGroup || tree[1].children[0].children.size() != 1 || tree[1].children[0].children[0].index != 3) return false;
        if (tree[1].children[1].isGroup || tree[1].children[1].index != 5) return false;
        if (tree[2].isGroup || tree[2].index != 8) return false;
    }
    return true;
}

// ---- 9. PSD Import into Chimera Doc (after PhotoCraft crates/io/src/psd_import.rs & tests.rs) ----
bool testPsdImportModesGroupsMasksAndRecovery() {
    // 1. RGB, Grayscale, CMYK, Lab across 8/16/32-bit and PSD/PSB with RLE & ZipPrediction
    const std::pair<ColorMode, uint16_t> combos[] = {
        {ColorMode::Rgb, 8}, {ColorMode::Rgb, 16}, {ColorMode::Rgb, 32},
        {ColorMode::Grayscale, 8}, {ColorMode::Grayscale, 16}, {ColorMode::Grayscale, 32},
        {ColorMode::Cmyk, 8}, {ColorMode::Cmyk, 16},
        {ColorMode::Lab, 8}, {ColorMode::Lab, 16},
    };
    for (auto [cm, depth] : combos) {
        const Version ver = (depth == 16) ? Version::Psb : Version::Psd;
        const Compression comp = (depth == 32) ? Compression::ZipPrediction : Compression::Rle;
        auto f = makeTestPsd(ver, cm, depth, comp);
        std::vector<uint8_t> bytes;
        if (f.toBytes(bytes)) return false;

        Doc doc;
        std::string err;
        std::vector<std::string> warnings;
        bool damaged = true;
        if (!importPsdBytes(bytes, doc, err, &warnings, &damaged)) return false;
        if (damaged) return false;
        if (doc.w != 4 || doc.h != 3 || std::fabs(doc.dpi - 144.0f) > 0.1f) return false;
        if (doc.layers.size() != 2) return false;
        if (doc.layers[0].name != "Base" || doc.layers[1].name != "Top \xC3\xA9") return false;
        if (doc.layers[1].blend != BM_Multiply) return false;
        if (std::fabs(doc.layers[1].opacity - 200.0f / 255.0f) > 1e-3f) return false;
        if (std::fabs(doc.layers[1].fillOpacity - 128.0f / 255.0f) > 1e-3f) return false;
        if (doc.layers[0].uid != 10u || doc.layers[1].uid != 11u) return false;
        // Layer 0 has a 2x2 mask (value 180) inside its 3x2 rect, default 0 outside.
        if (!doc.layers[0].hasMask || !doc.layers[0].maskOn || doc.layers[0].mask.size() != 6) return false;
        if (std::abs(int(doc.layers[0].mask[0]) - 180) > 2 || doc.layers[0].mask[2] != 0) return false;
    }

    // 2. Nested groups, visibility, clipping, labels, group mask, pass-through vs isolated blend
    {
        PsdFile f = makeTestPsd(Version::Psd, ColorMode::Rgb, 8, Compression::Rle);
        f.layersMut().clear();
        auto makePxLayer = [&](const char* nm, int x, int y, uint8_t r, uint8_t g, uint8_t b) {
            LayerRecord rec;
            rec.rect = PsdRect::fromXYWH(x, y, 2, 2);
            rec.name = encodeLegacyName(nm);
            rec.blocks.push_back(TaggedBlock::unicodeName(nm));
            for (int c = 0; c < 3; ++c) {
                std::vector<uint8_t> p(4, c == 0 ? r : (c == 1 ? g : b));
                ChannelData cd;
                ChannelData::encode(int16_t(c), Compression::Raw, p.data(), 4, 2, 2, 8, Version::Psd, cd);
                rec.channels.push_back(std::move(cd));
            }
            std::vector<uint8_t> a(4, 255);
            ChannelData cd;
            ChannelData::encode(CHANNEL_TRANSPARENCY, Compression::Raw, a.data(), 4, 2, 2, 8, Version::Psd, cd);
            rec.channels.push_back(std::move(cd));
            return rec;
        };
        auto& ls = f.layersMut();
        // Bottom layer
        auto bg = makePxLayer("BG", 0, 0, 10, 20, 30);
        bg.blocks.push_back(TaggedBlock::sheetColor(5)); // PSD Blue -> Chimera 6
        ls.push_back(bg);
        // Group divider
        LayerRecord div;
        div.name = encodeLegacyName("</Layer group>");
        div.blocks.push_back(TaggedBlock::sectionDivider(3));
        ls.push_back(div);
        // Layer inside group (clipped, hidden)
        auto inner = makePxLayer("Inner", 1, 1, 200, 100, 50);
        inner.clipping = 1;
        inner.flags.setHidden(true);
        ls.push_back(inner);
        // Group folder (closed, Screen blend -> isolated, opacity 128, masked)
        LayerRecord grp;
        grp.name = encodeLegacyName("MyGroup");
        grp.opacity = 128;
        grp.blocks.push_back(TaggedBlock::unicodeName("MyGroup"));
        grp.blocks.push_back(TaggedBlock::sectionDivider(2, PsdBlendMode(BlendModeKind::Screen)));
        grp.mask.kind = MaskData::Parsed;
        grp.mask.mask = LayerMask::make(PsdRect::fromXYWH(1, 0, 2, 2), 0, 0);
        std::vector<uint8_t> gmp(4, 255);
        ChannelData gmcd;
        ChannelData::encode(CHANNEL_USER_MASK, Compression::Raw, gmp.data(), 4, 2, 2, 8, Version::Psd, gmcd);
        grp.channels.push_back(std::move(gmcd));
        ls.push_back(grp);

        std::vector<uint8_t> bytes;
        if (f.toBytes(bytes)) return false;
        Doc doc; std::string err;
        if (!importPsdBytes(bytes, doc, err)) return false;
        if (doc.layers.size() != 2 || doc.groups.size() != 1) return false;
        if (doc.layers[0].label != 6) return false; // Blue
        if (doc.layers[1].groupId != doc.groups[0].id || !doc.layers[1].clip || doc.layers[1].visible) return false;
        const LayerGroup& g = doc.groups[0];
        if (g.name != "MyGroup" || g.expanded || g.passThrough || g.blend != BM_Screen) return false;
        if (std::fabs(g.opacity - 128.0f / 255.0f) > 1e-3f) return false;
        if (!g.hasMask || !g.maskOn || g.mask.size() != size_t(doc.w * doc.h)) return false;
        if (g.mask[0] != 0 || g.mask[1] != 255) return false;
    }

    // 3. Flat / Indexed with transparency index / Bitmap / Multichannel merged fallback
    {
        auto f = makeTestPsd(Version::Psd, ColorMode::Indexed, 8, Compression::Raw);
        // Set pixel 0 = index 5 (transparent), pixel 1 = index 10 (opaque)
        std::vector<uint8_t> idxs(12, 10);
        idxs[0] = 5;
        ImageData::encode(Compression::Raw, idxs.data(), idxs.size(), f.header, f.imageData);
        f.resources.push_back(ImageResource::make(ResId::TRANSPARENCY_INDEX, {0, 5}));
        std::vector<uint8_t> bytes;
        if (f.toBytes(bytes)) return false;
        Doc doc; std::string err;
        if (!importPsdBytes(bytes, doc, err)) return false;
        if (doc.layers.size() != 1 || doc.layers[0].name != "Background") return false;
        if (doc.layers[0].img.at(0, 0)[3] != 0) return false;
        if (doc.layers[0].img.at(1, 0)[3] != 255 || doc.layers[0].img.at(1, 0)[0] != 10) return false;
    }
    {
        PsdFile bm;
        bm.header = Header::make(Version::Psd, 2, 1, 1, 1, ColorMode::Bitmap);
        const uint8_t bdata[] = {0b10000000};
        ImageData::encode(Compression::Raw, bdata, 1, bm.header, bm.imageData);
        std::vector<uint8_t> bytes;
        if (bm.toBytes(bytes)) return false;
        Doc doc; std::string err;
        if (!importPsdBytes(bytes, doc, err)) return false;
        if (doc.layers.size() != 1 || doc.layers[0].img.at(0, 0)[0] != 0 || doc.layers[0].img.at(1, 0)[0] != 255) return false;
    }

    // 4. Unreadable channel / missing channels mark damaged; empty layer without channels is not damaged
    {
        auto f = makeTestPsd(Version::Psd, ColorMode::Rgb, 8, Compression::Raw);
        f.layersMut()[0].channels[0].data.clear();
        Doc doc; std::string err; std::vector<std::string> warnings; bool damaged = false;
        if (!importPsdFile(f, doc, err, &warnings, &damaged) || !damaged) return false;
    }
    {
        auto f = makeTestPsd(Version::Psd, ColorMode::Rgb, 8, Compression::Raw);
        f.layersMut()[0].channels.clear();
        Doc doc; std::string err; std::vector<std::string> warnings; bool damaged = false;
        if (!importPsdFile(f, doc, err, &warnings, &damaged) || !damaged) return false;
    }
    {
        auto f = makeTestPsd(Version::Psd, ColorMode::Rgb, 8, Compression::Raw);
        f.layersMut()[0].channels.clear();
        f.layersMut()[0].rect = PsdRect{};
        Doc doc; std::string err; std::vector<std::string> warnings; bool damaged = false;
        if (!importPsdFile(f, doc, err, &warnings, &damaged) || damaged) return false;
    }

    // 5. Damaged merged image still recovers layers (#6152)
    {
        auto f = makeTestPsd(Version::Psd, ColorMode::Rgb, 8, Compression::Zip);
        std::vector<uint8_t> bytes;
        if (f.toBytes(bytes)) return false;
        bytes.back() ^= 0xFF; // corrupt merged image zlib Adler-32
        Doc doc; std::string err; std::vector<std::string> warnings; bool damaged = false;
        if (!importPsdBytes(bytes, doc, err, &warnings, &damaged)) return false;
        if (!damaged || doc.layers.size() != 2) return false;
    }
    return true;
}

} // namespace

int runPsdSelfTests(int& totalOut) {
    struct Test { const char* name; bool (*run)(); };
    static const Test tests[] = {
        {"PSD header round-trip, validation limits, color modes and row_bytes", testHeader},
        {"PSD blend mode 4-char keys and Chimera blend mapping round-trip", testBlendModes},
        {"PSD big-endian reader, length back-patching, Pascal padding and UTF-16 helpers", testIoHelpers},
        {"PSD PackBits RLE codec and 8/16/32-bit horizontal delta prediction", testPackBitsAndPrediction},
        {"PSD Raw/RLE/ZIP/ZIP+prediction codecs across 1/8/16/32-bit and Adler-32/bomb guards", testAllCodecsAndZlibValidation},
        {"PSD ActionDescriptor all OSTypes, STRING_IDS and VersionedDescriptor round-trip", testDescriptors},
        {"PSD tagged blocks, PSB 64-bit long keys, and image resources (1005/1057)", testTaggedBlocksAndResources},
        {"PSD layer masks (Photoshop vs spec order), LayerInfo round-trip and RowDecoder bands", testLayersMasksAndRowDecoder},
        {"PSD pixels, white matte unmatting, Lab D50/16-bit chroma, MacRoman, Lr16/Lr32 and layer tree", testPixelsLabTreeAndFile},
        {"PSD import RGB/Gray/CMYK/Lab 8/16/32-bit, groups, masks, flat fallback and recovery", testPsdImportModesGroupsMasksAndRecovery},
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
