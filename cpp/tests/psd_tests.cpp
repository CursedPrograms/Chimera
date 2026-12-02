// PSD/PSB codec and importer self-tests ported from PhotoCraft
// (crates/psd/src/{header,blend,io,compression,descriptor,tagged,resources,layer,rows,pixels,tree,file}.rs,
//  crates/codecs/src/lab.rs, crates/io/src/psd_import/tests.rs).

#include "psd.h"
#include "blend.h"
#include "lutfile.h"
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

// ---- 10. Layer styles lfx2 & legacy lrFX (after PhotoCraft crates/io/src/effects_map.rs) ----
bool testEffectsLfx2AndLrfx() {
    std::vector<LayerEffect> effects;
    {
        LayerEffect ds = defaultEffect(FX_DROP_SHADOW);
        ds.blend = BM_Multiply; ds.opacity = 0.65f; ds.color[0] = 0.2f; ds.color[1] = 0.1f; ds.color[2] = 0.3f;
        ds.angle = 45.0f; ds.globalLight = false; ds.distance = 12.0f; ds.spread = 0.25f; ds.size = 18.0f;
        ds.noise = 0.1f; ds.antiAlias = true; ds.knocksOut = false;
        ds.contour.name = "Custom"; ds.contour.xy = {0.0f, 0.0f, 0.5f, 0.8f, 1.0f, 1.0f}; ds.contour.corners = {0, 1, 0};
        effects.push_back(ds);
    }
    {
        // Multi-instance second drop shadow
        LayerEffect ds2 = defaultEffect(FX_DROP_SHADOW);
        ds2.opacity = 0.35f; ds2.distance = 24.0f; ds2.size = 6.0f; ds2.globalLight = true;
        effects.push_back(ds2);
    }
    {
        LayerEffect is = defaultEffect(FX_INNER_SHADOW);
        is.opacity = 0.55f; is.distance = 7.0f; is.spread = 0.2f; is.size = 9.0f;
        effects.push_back(is);
    }
    {
        LayerEffect og = defaultEffect(FX_OUTER_GLOW);
        og.paint = FXP_GRADIENT; og.technique = GLOW_PRECISE; og.opacity = 0.8f; og.size = 14.0f; og.range = 0.6f; og.jitter = 0.15f;
        og.gradient.stops = {0.0f, 1.0f, 0.8f, 0.0f, 1.0f, 1.0f, 0.0f, 0.2f};
        effects.push_back(og);
    }
    {
        LayerEffect ig = defaultEffect(FX_INNER_GLOW);
        ig.source = GLOW_CENTER; ig.opacity = 0.7f; ig.size = 10.0f; ig.color[0] = 0.1f; ig.color[1] = 0.9f; ig.color[2] = 0.4f;
        effects.push_back(ig);
    }
    {
        LayerEffect bv = defaultEffect(FX_BEVEL);
        bv.bevelStyle = BEVEL_PILLOW; bv.bevelTechnique = BEVEL_CHISEL_HARD;
        bv.depth = 2.5f; bv.up = false; bv.size = 11.0f; bv.soften = 3.0f;
        bv.angle = 135.0f; bv.altitude = 45.0f; bv.globalLight = false;
        bv.hiBlend = BM_Screen; bv.hiOpacity = 0.8f; bv.hiColor[0] = 1.0f; bv.hiColor[1] = 0.9f; bv.hiColor[2] = 0.8f;
        bv.shBlend = BM_Multiply; bv.shOpacity = 0.6f; bv.shColor[0] = 0.1f; bv.shColor[1] = 0.0f; bv.shColor[2] = 0.2f;
        bv.hasBevelContour = true; bv.bevelContourRange = 0.7f; bv.bevelContourAntiAlias = true;
        bv.hasTexture = true; bv.pattern = "Rock"; bv.patternScale = 1.5f; bv.textureDepth = 0.8f; bv.textureInvert = true;
        effects.push_back(bv);
    }
    {
        LayerEffect sat = defaultEffect(FX_SATIN);
        sat.opacity = 0.45f; sat.angle = 30.0f; sat.distance = 8.0f; sat.size = 16.0f; sat.invert = false;
        effects.push_back(sat);
    }
    {
        LayerEffect co = defaultEffect(FX_COLOR_OVERLAY);
        co.blend = BM_Overlay; co.opacity = 0.5f; co.color[0] = 0.9f; co.color[1] = 0.2f; co.color[2] = 0.1f;
        effects.push_back(co);
    }
    {
        LayerEffect go = defaultEffect(FX_GRADIENT_OVERLAY);
        go.opacity = 0.9f; go.gradient.style = FXG_RADIAL; go.gradient.angle = 60.0f; go.gradient.scale = 1.25f;
        go.gradient.reverse = true; go.gradient.align = false; go.gradient.offset[0] = 0.1f; go.gradient.offset[1] = -0.2f;
        go.gradient.stops = {0.0f, 0.0f, 0.2f, 0.8f, 1.0f, 0.9f, 0.9f, 0.1f};
        go.gradient.opacity = {0.0f, 1.0f, 1.0f, 0.25f};
        effects.push_back(go);
    }
    {
        LayerEffect po = defaultEffect(FX_PATTERN_OVERLAY);
        po.pattern = "Checks"; po.patternScale = 2.0f; po.patternAngle = 15.0f; po.phase[0] = 4.0f; po.phase[1] = -6.0f; po.link = false;
        effects.push_back(po);
    }
    {
        LayerEffect st = defaultEffect(FX_STROKE);
        st.position = STROKE_CENTER; st.size = 4.0f; st.opacity = 0.85f; st.overprint = true;
        st.color[0] = 0.0f; st.color[1] = 0.5f; st.color[2] = 1.0f;
        effects.push_back(st);
    }

    auto bytes = writeLfx2(true, effects);
    auto parsed = parseLfx2(bytes.data(), bytes.size());
    if (!parsed.has_value() || !parsed->first) return false;
    if (parsed->second.size() != effects.size()) return false;
    const auto& out = parsed->second;
    if (out[0].kind != FX_DROP_SHADOW || std::fabs(out[0].distance - 12.0f) > 0.1f || out[0].globalLight || out[0].knocksOut) return false;
    if (out[0].contour.xy.size() != 6 || out[0].contour.corners != std::vector<uint8_t>({0, 1, 0})) return false;
    if (out[1].kind != FX_DROP_SHADOW || std::fabs(out[1].distance - 24.0f) > 0.1f || !out[1].globalLight) return false;
    if (out[2].kind != FX_INNER_SHADOW || std::fabs(out[2].size - 9.0f) > 0.1f) return false;
    if (out[3].kind != FX_OUTER_GLOW || out[3].paint != FXP_GRADIENT || out[3].technique != GLOW_PRECISE) return false;
    if (out[4].kind != FX_INNER_GLOW || out[4].source != GLOW_CENTER) return false;
    if (out[5].kind != FX_BEVEL || out[5].bevelStyle != BEVEL_PILLOW || out[5].bevelTechnique != BEVEL_CHISEL_HARD || out[5].up) return false;
    if (!out[5].hasBevelContour || !out[5].hasTexture || out[5].pattern != "Rock" || !out[5].textureInvert) return false;
    if (out[6].kind != FX_SATIN || out[6].invert) return false;
    if (out[7].kind != FX_COLOR_OVERLAY || out[7].blend != BM_Overlay || std::fabs(out[7].color[0] - 0.9f) > 0.01f) return false;
    if (out[8].kind != FX_GRADIENT_OVERLAY || out[8].gradient.style != FXG_RADIAL || !out[8].gradient.reverse || out[8].gradient.align) return false;
    if (out[9].kind != FX_PATTERN_OVERLAY || out[9].pattern != "Checks" || out[9].link) return false;
    if (out[10].kind != FX_STROKE || out[10].position != STROKE_CENTER || !out[10].overprint || std::fabs(out[10].size - 4.0f) > 0.1f) return false;

    // Master switch off
    auto bytesOff = writeLfx2(false, {effects[0]});
    auto parsedOff = parseLfx2(bytesOff.data(), bytesOff.size());
    if (!parsedOff.has_value() || parsedOff->first || parsedOff->second.size() != 1) return false;

    // Legacy lrFX binary block (cmnS + dsDW)
    {
        std::vector<uint8_t> lr;
        auto pushU16 = [&](uint16_t v) { lr.push_back(uint8_t(v >> 8)); lr.push_back(uint8_t(v)); };
        auto pushU32 = [&](uint32_t v) { lr.push_back(uint8_t(v >> 24)); lr.push_back(uint8_t(v >> 16)); lr.push_back(uint8_t(v >> 8)); lr.push_back(uint8_t(v)); };
        pushU16(0); // version
        pushU16(2); // count: cmnS + dsDW
        // cmnS
        lr.insert(lr.end(), {'8','B','I','M','c','m','n','S'});
        pushU32(7);
        pushU32(0); // ver
        lr.push_back(1); // visible
        pushU16(0);
        // dsdw (v2 = 51 bytes)
        lr.insert(lr.end(), {'8','B','I','M','d','s','d','w'});
        pushU32(51);
        pushU32(2); // ver 2
        pushU32(8u << 16); // blur 8px
        pushU32(0); // intensity
        pushU32(120u << 16); // angle 120
        pushU32(6u << 16); // distance 6px
        pushU16(0); pushU16(65535); pushU16(0); pushU16(0); pushU16(0); // RGB red
        lr.insert(lr.end(), {'8','B','I','M','m','u','l',' '});
        lr.push_back(1); // enabled
        lr.push_back(0); // globalLight = false
        lr.push_back(128); // opacity ~50%
        pushU16(0); pushU16(65535); pushU16(0); pushU16(0); pushU16(0); // native color
        auto lrfx = parseLrfx(lr.data(), lr.size());
        if (!lrfx.has_value() || !lrfx->first || lrfx->second.size() != 1) return false;
        if (lrfx->second[0].kind != FX_DROP_SHADOW || std::fabs(lrfx->second[0].size - 8.0f) > 0.1f ||
            std::fabs(lrfx->second[0].distance - 6.0f) > 0.1f || lrfx->second[0].blend != BM_Multiply) return false;
    }

    // Through full PSD import
    {
        auto f = makeTestPsd(Version::Psd, ColorMode::Rgb, 8, Compression::Raw);
        f.layersMut()[0].blocks.push_back(TaggedBlock::make("lfx2", bytes));
        Doc doc; std::string err;
        if (!importPsdFile(f, doc, err)) return false;
        if (!doc.layers[0].effectsOn || doc.layers[0].effects.size() != effects.size()) return false;
    }
    return true;
}

// ---- 11. Blend If & Fill blocks (after PhotoCraft crates/io/src/blocks.rs) ----
bool testBlendIfAndFills() {
    Layer l;
    l.blendIf[0][0][0] = 10; l.blendIf[0][0][1] = 40; l.blendIf[0][0][2] = 200; l.blendIf[0][0][3] = 240;
    l.blendIf[0][1][0] = 5;  l.blendIf[0][1][1] = 25; l.blendIf[0][1][2] = 210; l.blendIf[0][1][3] = 250;
    l.blendIf[1][0][0] = 30; l.blendIf[1][0][1] = 60; l.blendIf[1][0][2] = 190; l.blendIf[1][0][3] = 220;
    l.blendIf[3][1][0] = 15; l.blendIf[3][1][1] = 35; l.blendIf[3][1][2] = 205; l.blendIf[3][1][3] = 235;
    auto br = rangesFromLayerBlendIf(l, 3);
    Layer l2;
    applyBlendIfFromRanges(br, l2);
    for (int ch = 0; ch < 4; ++ch)
        for (int side = 0; side < 2; ++side)
            for (int k = 0; k < 4; ++k)
                if (l.blendIf[ch][side][k] != l2.blendIf[ch][side][k]) return false;

    // Solid color fill round-trip
    {
        Fill fl;
        fl.kind = FILL_SOLID;
        fl.colour[0] = 0.25f; fl.colour[1] = 0.5f; fl.colour[2] = 0.75f;
        auto [key, data] = writeFillBlock(fl);
        if (key != std::array<uint8_t, 4>{'S','o','C','o'}) return false;
        auto back = parseFillBlock(key, data.data(), data.size());
        if (!back.has_value() || back->kind != FILL_SOLID) return false;
        for (int c = 0; c < 3; ++c) if (std::fabs(back->colour[c] - fl.colour[c]) > 0.01f) return false;
    }

    // Gradient fill round-trip (all 5 styles)
    for (int st = 0; st < GRAD_COUNT; ++st) {
        Fill fl;
        fl.kind = FILL_GRADIENT;
        fl.style = st;
        fl.angle = 35.0f;
        fl.scale = 1.5f;
        fl.reverse = (st % 2 == 1);
        fl.colour[0] = 0.1f; fl.colour[1] = 0.2f; fl.colour[2] = 0.9f;
        fl.colour2[0] = 0.9f; fl.colour2[1] = 0.7f; fl.colour2[2] = 0.1f;
        auto [key, data] = writeFillBlock(fl);
        if (key != std::array<uint8_t, 4>{'G','d','F','l'}) return false;
        auto back = parseFillBlock(key, data.data(), data.size());
        if (!back.has_value() || back->kind != FILL_GRADIENT || back->style != st ||
            std::fabs(back->angle - 35.0f) > 0.2f || std::fabs(back->scale - 1.5f) > 0.05f ||
            back->reverse != fl.reverse) return false;
    }

    // Color descriptor decoders (HSB, Gray, CMYK, Lab)
    {
        auto rgb = hsbToRgb(120.0f, 1.0f, 1.0f);
        if (std::fabs(rgb[0]) > 1e-4f || std::fabs(rgb[1] - 1.0f) > 1e-4f || std::fabs(rgb[2]) > 1e-4f) return false;
        auto g = decodeKnownColor(8, {5000, 0, 0, 0}); // Gray 50% ink -> 0.5
        if (!g.has_value() || std::fabs((*g)[0] - 0.5f) > 0.01f) return false;
    }
    return true;
}

// ---- 12. All 16 Adjustment layers (after PhotoCraft crates/io/src/adjust_map.rs & encode.rs) ----
bool testAllSixteenAdjustments() {
    auto roundTrip = [](const Adjustment& in, Adjustment& out, const char* expectKey = nullptr) -> bool {
        auto blocks = writeAdjustment(in);
        if (blocks.empty()) return false;
        if (expectKey && std::memcmp(blocks[0].first.data(), expectKey, 4) != 0) return false;
        const uint8_t* cged = nullptr;
        size_t cgedLen = 0;
        for (size_t i = 1; i < blocks.size(); ++i) {
            if (std::memcmp(blocks[i].first.data(), "CgEd", 4) == 0) {
                cged = blocks[i].second.data();
                cgedLen = blocks[i].second.size();
            }
        }
        auto parsed = parseAdjustment(blocks[0].first, blocks[0].second.data(), blocks[0].second.size(),
                                      cged, cgedLen, ColorMode::Rgb);
        if (!parsed.has_value() || parsed->kind != in.kind) return false;
        out = *parsed;
        return true;
    };

    // 1. Brightness/Contrast (modern & legacy) + extended cged rejection
    {
        Adjustment a = Adjustment::make(ADJ_BRIGHTNESS_CONTRAST), b;
        a.v[0] = 42.0f; a.v[1] = -25.0f; a.flag = false;
        if (!roundTrip(a, b, "brit") || std::fabs(b.v[0] - 42.0f) > 0.5f || std::fabs(b.v[1] + 25.0f) > 0.5f || b.flag) return false;
        a.flag = true; a.v[0] = -60.0f; a.v[1] = 80.0f;
        if (!roundTrip(a, b, "brit") || !b.flag || std::fabs(b.v[0] + 60.0f) > 0.5f) return false;
        // Extended brightness (cged) must return nullopt (Photoshop Light adjustment)
        Descriptor d;
        d.classId = Id::make("cged");
        d.items.push_back({Id::make("extn"), Value::makeBool(true)});
        std::vector<uint8_t> cgedBytes;
        VersionedDescriptor{16, d}.write(cgedBytes);
        if (!isExtendedBrit(cgedBytes.data(), cgedBytes.size())) return false;
        auto blocks = writeAdjustment(a);
        if (parseAdjustment(blocks[0].first, blocks[0].second.data(), blocks[0].second.size(),
                            cgedBytes.data(), cgedBytes.size(), ColorMode::Rgb).has_value()) return false;
    }
    // 2. Levels
    {
        Adjustment a = Adjustment::make(ADJ_LEVELS), b;
        a.levels[0] = {0.1f, 0.9f, 1.35f, 0.05f, 0.95f};
        a.levels[1] = {0.2f, 0.8f, 0.8f, 0.0f, 1.0f};
        if (!roundTrip(a, b, "levl")) return false;
        if (std::fabs(b.levels[0].inBlack - 0.1f) > 0.01f || std::fabs(b.levels[0].gamma - 1.35f) > 0.02f ||
            std::fabs(b.levels[1].inWhite - 0.8f) > 0.01f) return false;
    }
    // 3. Curves
    {
        Adjustment a = Adjustment::make(ADJ_CURVES), b;
        a.curve[0] = {0.0f, 0.0f, 0.25f, 0.15f, 0.75f, 0.85f, 1.0f, 1.0f};
        a.curve[2] = {0.0f, 0.1f, 1.0f, 0.9f};
        if (!roundTrip(a, b, "curv")) return false;
        if (b.curve[0].size() != 8 || std::fabs(b.curve[0][3] - 0.15f) > 0.01f || b.curve[2].size() != 4) return false;
    }
    // 4. Exposure
    {
        Adjustment a = Adjustment::make(ADJ_EXPOSURE), b;
        a.v[0] = 1.75f; a.v[1] = -0.05f; a.v[2] = 1.2f;
        if (!roundTrip(a, b, "expA") || std::fabs(b.v[0] - 1.75f) > 1e-4f ||
            std::fabs(b.v[1] + 0.05f) > 1e-4f || std::fabs(b.v[2] - 1.2f) > 1e-4f) return false;
    }
    // 5. Vibrance
    {
        Adjustment a = Adjustment::make(ADJ_VIBRANCE), b;
        a.v[0] = 35.0f; a.v[1] = -18.0f;
        if (!roundTrip(a, b, "vibA") || std::fabs(b.v[0] - 35.0f) > 0.5f || std::fabs(b.v[1] + 18.0f) > 0.5f) return false;
    }
    // 6. Hue/Saturation (normal + range + colorize)
    {
        Adjustment a = Adjustment::make(ADJ_HUE_SATURATION), b;
        a.v[0] = -45.0f; a.v[1] = 22.0f; a.v[2] = -10.0f; a.flag = false;
        a.ranges[0].hue = 15.0f; a.ranges[0].sat = 30.0f; a.ranges[0].light = -5.0f;
        if (!roundTrip(a, b, "hue2") || std::fabs(b.v[0] + 45.0f) > 0.5f || std::fabs(b.v[1] - 22.0f) > 0.5f ||
            std::fabs(b.ranges[0].hue - 15.0f) > 0.5f || b.flag) return false;
        a.flag = true; a.v[0] = 210.0f; a.v[1] = 40.0f;
        if (!roundTrip(a, b, "hue2") || !b.flag || std::fabs(b.v[0] - 210.0f) > 0.5f) return false;
    }
    // 7. Color Balance
    {
        Adjustment a = Adjustment::make(ADJ_COLOR_BALANCE), b;
        a.balance[0][0] = -20; a.balance[1][1] = 30; a.balance[2][2] = -15; a.flag = true;
        if (!roundTrip(a, b, "blnc") || !b.flag || std::fabs(b.balance[0][0] + 20.0f) > 0.5f ||
            std::fabs(b.balance[1][1] - 30.0f) > 0.5f || std::fabs(b.balance[2][2] + 15.0f) > 0.5f) return false;
    }
    // 8. Black & White
    {
        Adjustment a = Adjustment::make(ADJ_BLACK_WHITE), b;
        a.bw[0] = 55; a.bw[3] = 70; a.flag = true; a.tint[0] = 0.8f; a.tint[1] = 0.6f; a.tint[2] = 0.4f;
        if (!roundTrip(a, b, "blwh") || !b.flag || std::fabs(b.bw[0] - 55.0f) > 0.5f || std::fabs(b.bw[3] - 70.0f) > 0.5f) return false;
    }
    // 9. Photo Filter (v3 XYZ roundtrip)
    {
        Adjustment a = Adjustment::make(ADJ_PHOTO_FILTER), b;
        a.color[0] = 0.9f; a.color[1] = 0.5f; a.color[2] = 0.1f; a.v[0] = 0.45f; a.flag = true;
        if (!roundTrip(a, b, "phfl") || !b.flag || std::fabs(b.v[0] - 0.45f) > 0.02f ||
            std::fabs(b.color[0] - 0.9f) > 0.05f || std::fabs(b.color[2] - 0.1f) > 0.05f) return false;
    }
    // 10. Channel Mixer
    {
        Adjustment a = Adjustment::make(ADJ_CHANNEL_MIXER), b;
        a.flag = true;
        a.mixer[0][0] = 0.4f; a.mixer[0][1] = 0.4f; a.mixer[0][2] = 0.2f; a.mixer[0][3] = 0.05f;
        if (!roundTrip(a, b, "mixr") || !b.flag || std::fabs(b.mixer[0][0] - 0.4f) > 0.02f ||
            std::fabs(b.mixer[0][3] - 0.05f) > 0.02f) return false;
    }
    // 11. Invert
    {
        Adjustment a = Adjustment::make(ADJ_INVERT), b;
        if (!roundTrip(a, b, "nvrt")) return false;
    }
    // 12. Posterize
    {
        Adjustment a = Adjustment::make(ADJ_POSTERIZE), b;
        a.v[0] = 6.0f;
        if (!roundTrip(a, b, "post") || std::fabs(b.v[0] - 6.0f) > 0.1f) return false;
    }
    // 13. Threshold
    {
        Adjustment a = Adjustment::make(ADJ_THRESHOLD), b;
        a.v[0] = 180.0f / 255.0f;
        if (!roundTrip(a, b, "thrs") || std::fabs(b.v[0] - 180.0f / 255.0f) > 0.01f) return false;
    }
    // 14. Gradient Map
    {
        Adjustment a = Adjustment::make(ADJ_GRADIENT_MAP), b;
        a.flag = true; a.flag2 = true;
        a.stops = {{0.0f, 0.1f, 0.0f, 0.3f}, {0.5f, 0.8f, 0.2f, 0.2f}, {1.0f, 1.0f, 0.95f, 0.8f}};
        if (!roundTrip(a, b, "grdm") || !b.flag || !b.flag2 || b.stops.size() != 3 ||
            std::fabs(b.stops[1][0] - 0.5f) > 0.01f) return false;
    }
    // 15. Selective Color
    {
        Adjustment a = Adjustment::make(ADJ_SELECTIVE_COLOR), b;
        a.flag = false; // absolute
        a.selective[0][0] = 25.0f; a.selective[7][3] = -30.0f;
        if (!roundTrip(a, b, "selc") || b.flag || std::fabs(b.selective[0][0] - 25.0f) > 0.5f ||
            std::fabs(b.selective[7][3] + 30.0f) > 0.5f) return false;
    }
    // 16. Color Lookup (.cube embedded in clrL)
    {
        Adjustment a = Adjustment::make(ADJ_COLOR_LOOKUP), b;
        LutFile lf = lutIdentity(5);
        lf.title = "WarmTest";
        lf.data[0] = 0.05f;
        a.lutName = "WarmTest.cube";
        a.lutSize = lf.size;
        a.lut = std::make_shared<std::vector<float>>(lf.data);
        a.flag = true; a.flag2 = true;
        if (!roundTrip(a, b, "clrL")) return false;
        if (b.lutSize != 5 || !b.lut || b.lut->size() != lf.data.size() || std::fabs((*b.lut)[0] - 0.05f) > 1e-3f) return false;
    }

    // End-to-end PSD import of an adjustment layer
    {
        auto f = makeTestPsd(Version::Psd, ColorMode::Rgb, 8, Compression::Raw);
        Adjustment a = Adjustment::make(ADJ_EXPOSURE);
        a.v[0] = 2.0f;
        auto blks = writeAdjustment(a);
        LayerRecord adjRec;
        adjRec.name = encodeLegacyName("Exposure 1");
        adjRec.blocks.push_back(TaggedBlock::make("expA", blks[0].second));
        f.layersMut().push_back(adjRec);
        Doc doc; std::string err;
        if (!importPsdFile(f, doc, err)) return false;
        if (doc.layers.size() != 3 || !doc.layers[2].isAdjust() || doc.layers[2].adj.kind != ADJ_EXPOSURE ||
            std::fabs(doc.layers[2].adj.v[0] - 2.0f) > 1e-4f) return false;
    }
    return true;
}

// ---- 13. Paths, Vector Masks (vmsk/vstk), Shape layers & Document Paths ----
bool testPathsVectorMasksAndShapes() {
    // Fixed-point 8.24 round-trip
    for (double v : {0.0, 0.25, 0.5, 1.0, -0.5, 2.75}) {
        if (std::fabs(pathFixedToF64(pathF64ToFixed(v)) - v) > 1e-6) return false;
    }

    // Build a two-subpath BezierPath (closed Combine + closed Subtract hole)
    BezierPath bp;
    {
        Subpath sp;
        sp.closed = true;
        sp.op = PATH_COMBINE;
        sp.knots.push_back(Knot{10, 10, 10, 10, 10, 10, false});
        sp.knots.push_back(Knot{90, 10, 90, 10, 90, 10, false});
        sp.knots.push_back(Knot{90, 90, 90, 90, 90, 90, false});
        sp.knots.push_back(Knot{10, 90, 10, 90, 10, 90, false});
        bp.push_back(sp);
    }
    {
        Subpath hole;
        hole.closed = true;
        hole.op = PATH_SUBTRACT;
        hole.knots.push_back(Knot{30, 30, 30, 30, 30, 30, false});
        hole.knots.push_back(Knot{70, 30, 70, 30, 70, 30, false});
        hole.knots.push_back(Knot{70, 70, 70, 70, 70, 70, false});
        hole.knots.push_back(Knot{30, 70, 30, 70, 30, 70, false});
        bp.push_back(hole);
    }

    // PathData & vmsk round-trip
    auto pd = pathToRecords(bp, 100, 100, false);
    auto pdBytes = pd.toBytes();
    auto bp2 = pathFromResource(pdBytes.data(), pdBytes.size(), 100, 100);
    if (!bp2.has_value() || bp2->size() != 2 || (*bp2)[0].knots.size() != 4 || (*bp2)[1].op != PATH_SUBTRACT) return false;
    if (std::fabs((*bp2)[0].knots[1].ax - 90.0f) > 0.05f || std::fabs((*bp2)[0].knots[2].ay - 90.0f) > 0.05f) return false;

    auto vb = vmskBytes(bp, false, 0, 100, 100);
    bool inv = true; uint32_t flags = 99;
    auto bp3 = pathFromVmsk(vb.data(), vb.size(), 100, 100, inv, flags);
    if (!bp3.has_value() || inv || flags != 0 || bp3->size() != 2) return false;

    // vstk round-trip
    float strokeCol[3] = {0.2f, 0.4f, 0.8f};
    auto vstkB = writeVstk(true, true, strokeCol, 5.5f);
    auto vstk = parseVstk(vstkB.data(), vstkB.size(), 72.0f);
    if (!vstk.has_value() || !vstk->fillEnabled || !vstk->strokeEnabled || std::fabs(vstk->width - 5.5f) > 0.1f ||
        std::fabs(vstk->color[2] - 0.8f) > 0.01f) return false;

    // Full PSD import: shape layer + raster layer with vector mask + saved/work/clipping paths
    PsdFile f;
    f.header = Header::make(Version::Psd, 100, 100, 3, 8, ColorMode::Rgb);
    {
        // Shape layer (SoCo + vmsk + vstk)
        Fill fl; fl.kind = FILL_SOLID; fl.colour[0] = 1.0f; fl.colour[1] = 0.0f; fl.colour[2] = 0.0f;
        auto [fk, fd] = writeFillBlock(fl);
        LayerRecord shapeRec;
        shapeRec.name = encodeLegacyName("My Shape");
        shapeRec.blocks.push_back(TaggedBlock::make("SoCo", fd));
        shapeRec.blocks.push_back(TaggedBlock::make("vmsk", vb));
        shapeRec.blocks.push_back(TaggedBlock::make("vstk", vstkB));
        f.layersMut().push_back(shapeRec);
    }
    {
        // Raster layer with a vector mask (should rasterize into l.mask)
        LayerRecord rast;
        rast.name = encodeLegacyName("Masked Raster");
        rast.rect = PsdRect{0, 0, 100, 100};
        std::vector<uint8_t> ch(100 * 100, 200);
        for (int16_t id : {int16_t(-1), int16_t(0), int16_t(1), int16_t(2)}) {
            ChannelData cd;
            if (ChannelData::encode(id, Compression::Rle, ch.data(), ch.size(), 100, 100, 8, Version::Psd, cd)) return false;
            rast.channels.push_back(std::move(cd));
        }
        rast.blocks.push_back(TaggedBlock::make("vmsk", vb));
        f.layersMut().push_back(rast);
    }
    // Document paths: saved path 2000, work path 1025, clipping path 2999
    {
        ImageResource spRes = ImageResource::make(ResId::SAVED_PATH_FIRST, pdBytes);
        spRes.name = {'O','u','t','l','i','n','e'};
        f.resources.push_back(spRes);
        f.resources.push_back(ImageResource::make(ResId::WORK_PATH, pdBytes));
        std::vector<uint8_t> clipData = {7, 'O','u','t','l','i','n','e'};
        f.resources.push_back(ImageResource::make(ResId::CLIPPING_PATH, clipData));
    }

    Doc doc; std::string err;
    if (!importPsdFile(f, doc, err)) return false;
    if (doc.layers.size() != 2) return false;
    // Shape layer live fields & rendered pixels
    if (!doc.layers[0].isShape() || doc.layers[0].shape.kind != SHAPE_PATH || !doc.layers[0].shape.strokeOn ||
        std::fabs(doc.layers[0].shape.strokeWidth - 5.5f) > 0.1f) return false;
    if (doc.layers[0].img.at(20, 20)[0] < 200 || doc.layers[0].img.at(50, 50)[3] != 0) return false; // hole subtracted!
    // Raster layer with vector mask rasterized
    if (!doc.layers[1].hasMask || doc.layers[1].mask[20 * 100 + 20] < 200 || doc.layers[1].mask[50 * 100 + 50] != 0) return false;
    // Document paths
    if (doc.paths.size() != 1 || doc.paths[0].name != "Outline" || doc.workPath.size() != 2 || doc.clippingPath.name != "Outline") return false;
    return true;
}

// ---- 14. Artboards, shmd/cmls & Layer Comps (after PhotoCraft metadata.rs & comps_map.rs) ----
bool testArtboardsAndLayerComps() {
    // shmd round-trip
    {
        std::vector<MetadataItem> items;
        items.push_back(MetadataItem::make("cmls", {1, 2, 3, 4, 5}));
        items.push_back(MetadataItem::make("cust", {9, 8}));
        auto bytes = writeShmd(items);
        std::vector<MetadataItem> parsed;
        if (parseShmd(bytes.data(), bytes.size(), parsed)) return false;
        if (parsed != items) return false;
    }

    // Artboard round-trip
    {
        Artboard ab;
        ab.rect = {10, 20, 310, 220};
        ab.name = "Board 1";
        ab.background = ARTBOARD_BLACK;
        auto bytes = writeArtboardBlock(ab);
        auto parsed = parseArtboardBlock(bytes.data(), bytes.size());
        if (!parsed.has_value() || parsed->rect.x0 != 10 || parsed->rect.y0 != 20 ||
            parsed->rect.x1 != 310 || parsed->rect.y1 != 220 || parsed->background != ARTBOARD_BLACK) return false;
    }

    // Layer Comps + Artboard end-to-end PSD import (including inherited `enab` #8093)
    {
        Doc src = newDoc(200, 120, true);
        src.layers[0].name = "BG";
        src.layers[0].uid = 10;
        Layer top = emptyLayer(src, "Top");
        top.uid = 20;
        top.x = 15; top.y = 25;
        src.layers.push_back(top);

        LayerComp c1;
        c1.id = 100;
        c1.name = "Comp A";
        c1.comment = "Visible state";
        c1.applyVisibility = true; c1.applyPosition = true; c1.applyAppearance = false;
        c1.states.push_back(CompLayerState{10, false, 1, true, 0, 0, false, {}});
        c1.states.push_back(CompLayerState{20, false, 1, true, 15, 25, false, {}});
        LayerComp c2;
        c2.id = 200;
        c2.name = "Comp B";
        c2.comment = "Hidden & moved";
        c2.applyVisibility = true; c2.applyPosition = true; c2.applyAppearance = false;
        c2.states.push_back(CompLayerState{10, false, 1, true, 0, 0, false, {}});
        c2.states.push_back(CompLayerState{20, false, 0, true, 40, 50, false, {}});
        src.comps = {c1, c2};
        src.lastAppliedComp = 100;

        auto res1065 = writeCompsResource(src);
        auto cmls10 = writeCmlsBlock(src, 10, false, 0, 0, 10);
        auto cmls20 = writeCmlsBlock(src, 20, false, 15, 25, 20);
        if (!res1065.has_value() || !cmls10.has_value() || !cmls20.has_value()) return false;

        PsdFile f;
        f.header = Header::make(Version::Psd, 200, 120, 3, 8, ColorMode::Rgb);
        f.resources.push_back(ImageResource::make(ResId::LAYER_COMPS, *res1065));

        // Wrap in an artboard group
        LayerRecord div;
        div.name = encodeLegacyName("</Layer group>");
        div.blocks.push_back(TaggedBlock::sectionDivider(3, PsdBlendMode(BlendModeKind::PassThrough)));
        f.layersMut().push_back(div);

        LayerRecord r1;
        r1.name = encodeLegacyName("BG");
        r1.blocks.push_back(TaggedBlock::layerId(10));
        r1.blocks.push_back(TaggedBlock::make("shmd", writeShmd({MetadataItem::make("cmls", *cmls10)})));
        f.layersMut().push_back(r1);

        LayerRecord r2;
        r2.name = encodeLegacyName("Top");
        r2.rect = PsdRect{25, 15, 35, 25}; // top=25, left=15
        {
            std::vector<uint8_t> pix(100, 200);
            for (int16_t id : {int16_t(-1), int16_t(0), int16_t(1), int16_t(2)}) {
                ChannelData cd;
                if (ChannelData::encode(id, Compression::Raw, pix.data(), pix.size(), 10, 10, 8, Version::Psd, cd)) return false;
                r2.channels.push_back(std::move(cd));
            }
        }
        r2.blocks.push_back(TaggedBlock::layerId(20));
        r2.blocks.push_back(TaggedBlock::make("shmd", writeShmd({MetadataItem::make("cmls", *cmls20)})));
        f.layersMut().push_back(r2);

        LayerRecord grpRec;
        grpRec.name = encodeLegacyName("Board 1");
        grpRec.blocks.push_back(TaggedBlock::sectionDivider(1, PsdBlendMode(BlendModeKind::PassThrough)));
        Artboard ab{{0, 0, 150, 100}, "Board 1", ARTBOARD_WHITE, 1};
        grpRec.blocks.push_back(TaggedBlock::make("artb", writeArtboardBlock(ab)));
        f.layersMut().push_back(grpRec);

        Doc imported; std::string err;
        if (!importPsdFile(f, imported, err)) return false;
        if (imported.artboards.size() != 1 || imported.artboards[0].rect.x1 != 150) return false;
        if (imported.comps.size() != 2 || imported.lastAppliedComp != 100) return false;
        if (imported.comps[0].name != "Comp A" || imported.comps[1].name != "Comp B" || imported.comps[1].comment != "Hidden & moved") return false;
        // Verify Comp B state for layer 20 has visible == 0 and offset applied to (40, 50)
        bool foundTopInB = false;
        for (const auto& st : imported.comps[1].states) {
            if (!st.group && st.key == 20) {
                foundTopInB = true;
                if (st.visible != 0 || !st.hasPosition || st.x != 40 || st.y != 50) return false;
            }
        }
        if (!foundTopInB) return false;
    }
    return true;
}

// ---- 15. Text TySh & Slices resource 1050 (after PhotoCraft text/src/psd.rs & slices.rs) ----
bool testTextTyshAndSlices() {
    // Text TySh round-trip + rendered pixel preservation
    {
        Text t;
        t.str = "Hello\nPSD";
        t.x = 20.0f; t.y = 40.0f;
        t.size = 36.0f;
        t.tracking = 50.0f;
        t.leading = 1.4f;
        t.align = 1; // center
        t.warpStyle = "warpArc";
        t.warpBend = 35.0f;
        t.warpHDistort = 10.0f;
        t.warpVDistort = -15.0f;
        Fill fl;
        fl.kind = FILL_SOLID;
        fl.colour[0] = 0.1f; fl.colour[1] = 0.5f; fl.colour[2] = 0.9f;

        auto tysh = writeTyshBlock(t, fl, 72.0f);
        Text t2; Fill fl2;
        if (!parseTyshText(tysh.data(), tysh.size(), 72.0f, t2, fl2)) return false;
        if (t2.str != "Hello\nPSD" || std::fabs(t2.size - 36.0f) > 0.5f || t2.align != 1 ||
            std::fabs(t2.tracking - 50.0f) > 1.0f || t2.warpStyle != "warpArc" ||
            std::fabs(t2.warpBend - 35.0f) > 0.5f || std::fabs(fl2.colour[2] - 0.9f) > 0.02f) return false;

        // Import PSD with TySh + rendered pixel patch at (10, 10) -> must keep pixels at canvas (10, 10) and l.x == 0, l.y == 0
        PsdFile f;
        f.header = Header::make(Version::Psd, 64, 64, 3, 8, ColorMode::Rgb);
        LayerRecord lr;
        lr.name = encodeLegacyName("Hello PSD");
        lr.rect = PsdRect{10, 10, 20, 20};
        std::vector<uint8_t> rCh(100, 12), gCh(100, 128), bCh(100, 240), aCh(100, 255);
        ChannelData cd;
        if (ChannelData::encode(-1, Compression::Raw, aCh.data(), aCh.size(), 10, 10, 8, Version::Psd, cd)) return false;
        lr.channels.push_back(cd);
        if (ChannelData::encode(0, Compression::Raw, rCh.data(), rCh.size(), 10, 10, 8, Version::Psd, cd)) return false;
        lr.channels.push_back(cd);
        if (ChannelData::encode(1, Compression::Raw, gCh.data(), gCh.size(), 10, 10, 8, Version::Psd, cd)) return false;
        lr.channels.push_back(cd);
        if (ChannelData::encode(2, Compression::Raw, bCh.data(), bCh.size(), 10, 10, 8, Version::Psd, cd)) return false;
        lr.channels.push_back(cd);
        lr.blocks.push_back(TaggedBlock::make("TySh", tysh));
        f.layersMut().push_back(lr);

        Doc doc; std::string err;
        if (!importPsdFile(f, doc, err)) return false;
        if (doc.layers.size() != 1 || !doc.layers[0].isText() || doc.layers[0].text.str != "Hello\nPSD") return false;
        if (doc.layers[0].x != 0 || doc.layers[0].y != 0 || doc.layers[0].img.w != 64 || doc.layers[0].img.h != 64) return false;
        const uint8_t* p = doc.layers[0].img.at(12, 12);
        if (p[0] != 12 || p[1] != 128 || p[2] != 240 || p[3] != 255) return false;
    }

    // Slices resource 1050 round-trip
    {
        Doc d = newDoc(200, 150, true);
        d.slices.push_back(Slice{1, {0, 0, 100, 75}, "Header"});
        d.slices.push_back(Slice{2, {100, 75, 200, 150}, "Footer"});
        auto sBytes = writeSlicesResource(d);
        std::vector<SliceRecord> recs;
        if (!parseSlicesResource(sBytes.data(), sBytes.size(), recs) || recs.size() != 2) return false;
        if (recs[0].name != "Header" || recs[1].rect.x0 != 100 || recs[1].rect.y1 != 150) return false;

        PsdFile f;
        f.header = Header::make(Version::Psd, 200, 150, 3, 8, ColorMode::Rgb);
        f.resources.push_back(ImageResource::make(ResId::SLICES, sBytes));
        std::vector<uint8_t> merged(200 * 150 * 3, 255);
        if (ImageData::encode(Compression::Rle, merged.data(), merged.size(), f.header, f.imageData)) return false;
        Doc imported; std::string err;
        if (!importPsdFile(f, imported, err)) return false;
        if (imported.slices.size() != 2 || imported.slices[0].name != "Header" || imported.slices[1].name != "Footer") return false;
    }
    return true;
}

// ---- 16. PSD/PSB Export & Full Document Round-Trip (after PhotoCraft crates/io/src/psd_export.rs) ----
bool testPsdExportFullRoundTrip() {
    Doc d = newDoc(128, 96, false);
    d.dpi = 300.0f;
    d.light.angle = 135.0f;
    d.light.altitude = 42.0f;

    // Layer 0: colored background with transparency in top-left corner (tests merged alpha + Mtrn)
    d.layers[0].name = "Base caf\xC3\xA9";
    d.layers[0].label = 6; // Blue in Chimera -> PSD 5
    for (int y = 0; y < d.h; ++y) {
        for (int x = 0; x < d.w; ++x) {
            uint8_t* p = d.layers[0].img.at(x, y);
            if (x < 8 && y < 8) { p[0] = 0; p[1] = 0; p[2] = 0; p[3] = 0; }
            else { p[0] = uint8_t(x * 2); p[1] = uint8_t(y * 2); p[2] = 180; p[3] = 255; }
        }
    }

    // Layer 1: masked pixel layer with Layer Style & Blend If inside a group
    Layer l1;
    l1.name = "Styled Patch";
    l1.x = 20; l1.y = 16;
    l1.img = Image(40, 32);
    for (int y = 0; y < l1.img.h; ++y) {
        for (int x = 0; x < l1.img.w; ++x) {
            uint8_t* p = l1.img.at(x, y);
            p[0] = 220; p[1] = 60; p[2] = 40; p[3] = 255;
        }
    }
    l1.hasMask = true;
    l1.maskOn = true;
    l1.mask.assign(size_t(l1.img.w) * size_t(l1.img.h), 255);
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < l1.img.w; ++x) l1.mask[size_t(y) * size_t(l1.img.w) + size_t(x)] = 0;
    l1.opacity = 0.85f;
    l1.fillOpacity = 0.75f;
    l1.blend = BM_Screen;
    l1.blendInterior = true;
    l1.transparencyShapes = false;
    l1.knockout = KNOCKOUT_SHALLOW;
    l1.blendIf[0][0][0] = 12; l1.blendIf[0][0][1] = 36; l1.blendIf[0][0][2] = 210; l1.blendIf[0][0][3] = 240;
    l1.blendIf[1][1][0] = 8;  l1.blendIf[1][1][1] = 28; l1.blendIf[1][1][2] = 220; l1.blendIf[1][1][3] = 250;
    {
        LayerEffect ds = defaultEffect(FX_DROP_SHADOW);
        ds.distance = 6.0f; ds.size = 8.0f; ds.opacity = 0.6f;
        LayerEffect st = defaultEffect(FX_STROKE);
        st.size = 3.0f; st.position = STROKE_OUTSIDE; st.color[0] = 1.0f; st.color[1] = 1.0f; st.color[2] = 0.0f;
        l1.effects = {ds, st};
        l1.effectsOn = true;
    }
    d.layers.push_back(std::move(l1));

    // Layer 2: Adjustment layer (Hue/Saturation) clipped to Layer 1
    Layer l2 = emptyLayer(d, "Hue Shift");
    l2.clip = true;
    l2.adj = Adjustment::make(ADJ_HUE_SATURATION);
    l2.adj.v[0] = 30.0f; l2.adj.v[1] = 15.0f; l2.adj.v[2] = -5.0f;
    d.layers.push_back(std::move(l2));

    // Group layers 1 & 2 into a masked, closed group
    if (!groupLayers(d, {1, 2})) return false;
    d.groups[0].name = "Effects Group";
    d.groups[0].expanded = false;
    d.groups[0].passThrough = false;
    d.groups[0].blend = BM_Multiply;
    d.groups[0].opacity = 0.9f;
    d.groups[0].locked = true;
    d.groups[0].hasMask = true;
    d.groups[0].mask.assign(size_t(d.w) * size_t(d.h), 255);
    for (int y = 0; y < 10; ++y)
        for (int x = 0; x < d.w; ++x) d.groups[0].mask[size_t(y) * size_t(d.w) + size_t(x)] = 64;

    // Layer 3: Gradient Fill layer
    Fill gf;
    gf.kind = FILL_GRADIENT;
    gf.style = GRAD_RADIAL;
    gf.angle = 45.0f;
    gf.scale = 1.2f;
    gf.colour[0] = 0.1f; gf.colour[1] = 0.3f; gf.colour[2] = 0.9f;
    gf.colour2[0] = 0.9f; gf.colour2[1] = 0.8f; gf.colour2[2] = 0.2f;
    Layer l3 = emptyLayer(d, "Grad Fill");
    l3.fill = gf;
    l3.opacity = 0.4f;
    renderFill(d, l3);
    d.layers.push_back(std::move(l3));

    // Layer 4: Live Shape layer (rectangle with stroke)
    Shape sh;
    sh.kind = SHAPE_RECT;
    sh.x0 = 60; sh.y0 = 20; sh.x1 = 110; sh.y1 = 70;
    sh.fillOn = true; sh.strokeOn = true; sh.strokeWidth = 3.0f;
    sh.stroke[0] = 0.0f; sh.stroke[1] = 0.0f; sh.stroke[2] = 0.0f;
    Fill sf; sf.kind = FILL_SOLID; sf.colour[0] = 0.2f; sf.colour[1] = 0.8f; sf.colour[2] = 0.4f;
    Layer l4 = emptyLayer(d, "Green Box");
    l4.shape = sh; l4.fill = sf;
    renderFill(d, l4);
    d.layers.push_back(std::move(l4));

    // Layer 5: Text layer with warp
    Text tx;
    tx.str = "Chimera";
    tx.x = 12; tx.y = 64; tx.size = 22; tx.warpStyle = "warpArc"; tx.warpBend = 25.0f;
    Fill tf; tf.kind = FILL_SOLID; tf.colour[0] = 1.0f; tf.colour[1] = 1.0f; tf.colour[2] = 1.0f;
    Layer l5 = emptyLayer(d, "Title");
    l5.hasText = true; l5.text = tx; l5.fill = tf;
    renderFill(d, l5);
    d.layers.push_back(std::move(l5));

    // Paths & Slices
    {
        Subpath sp; sp.closed = true; sp.op = PATH_COMBINE;
        sp.knots.push_back(Knot{10, 10, 10, 10, 10, 10, false});
        sp.knots.push_back(Knot{50, 10, 50, 10, 50, 10, false});
        sp.knots.push_back(Knot{50, 50, 50, 50, 50, 50, false});
        d.paths.push_back(NamedPath{"Cutout", {sp}});
        d.workPath = {sp};
        d.clippingPath.name = "Cutout";
        d.slices.push_back(Slice{1, {0, 0, 64, 48}, "TopLeft"});
    }

    // Layer Comps
    ensureLayerUids(d);
    const int c0 = newLayerComp(d, "Default", true, true, false);
    (void)c0;
    d.layers[1].visible = false;
    d.layers[1].x += 12;
    d.layers[1].y += 8;
    const int c1 = newLayerComp(d, "Alt", true, true, false);
    (void)c1;
    applyCompById(d, d.comps[0].id);

    // Composite before export
    Image before;
    composite(d, before, {0, 0, d.w, d.h}, false);

    // Test both PSD and forced PSB round-trips
    for (bool forcePsb : {false, true}) {
        PsdExportOptions opts;
        opts.forcePsb = forcePsb;
        std::vector<uint8_t> bytes;
        if (exportPsdBytes(d, bytes, opts)) return false;

        // Verify signature & version
        if (bytes.size() < 26 || std::memcmp(bytes.data(), "8BPS", 4) != 0) return false;
        const uint16_t ver = uint16_t((uint16_t(bytes[4]) << 8) | bytes[5]);
        if (ver != (forcePsb ? 2 : 1)) return false;

        Doc back;
        std::string err;
        std::vector<std::string> warns;
        bool damaged = true;
        if (!importPsdBytes(bytes, back, err, &warns, &damaged) || damaged) return false;

        if (back.w != d.w || back.h != d.h || std::fabs(back.dpi - 300.0f) > 0.5f) return false;
        if (std::fabs(back.light.angle - 135.0f) > 0.5f || std::fabs(back.light.altitude - 42.0f) > 0.5f) return false;
        if (back.layers.size() != d.layers.size() || back.groups.size() != 1) return false;
        if (back.layers[0].name != "Base caf\xC3\xA9" || back.layers[0].label != 6) return false;
        if (back.layers[1].name != "Styled Patch" || !back.layers[1].hasMask || back.layers[1].blend != BM_Screen) return false;
        if (back.layers[1].effects.size() != 2 || !back.layers[1].effectsOn || !back.layers[1].blendInterior || back.layers[1].transparencyShapes) return false;
        if (back.layers[1].knockout != KNOCKOUT_SHALLOW || back.layers[1].blendIf[0][0][0] != 12 || back.layers[1].blendIf[1][1][3] != 250) return false;
        if (!back.layers[2].isAdjust() || back.layers[2].adj.kind != ADJ_HUE_SATURATION || !back.layers[2].clip) return false;
        if (back.groups[0].name != "Effects Group" || back.groups[0].expanded || back.groups[0].passThrough ||
            back.groups[0].blend != BM_Multiply || !back.groups[0].locked || !back.groups[0].hasMask) return false;
        if (!back.layers[3].isFill() || back.layers[3].fill.kind != FILL_GRADIENT || back.layers[3].fill.style != GRAD_RADIAL) return false;
        if (!back.layers[4].isShape() || !back.layers[4].shape.strokeOn) return false;
        if (!back.layers[5].isText() || back.layers[5].text.str != "Chimera" || back.layers[5].text.warpStyle != "warpArc") return false;
        if (back.paths.size() != 1 || back.paths[0].name != "Cutout" || back.workPath.size() != 1 || back.clippingPath.name != "Cutout") return false;
        if (back.slices.size() != 1 || back.slices[0].name != "TopLeft") return false;
        if (back.comps.size() != 2 || back.lastAppliedComp != d.comps[0].id) return false;

        // Visual pixel parity against pre-export composite!
        Image after;
        composite(back, after, {0, 0, back.w, back.h}, false);
        int maxDiff = 0;
        for (size_t i = 0; i < before.px.size(); ++i) {
            maxDiff = (std::max)(maxDiff, std::abs(int(before.px[i]) - int(after.px[i])));
        }
        if (maxDiff > 2) return false;

        // Applying Comp "Alt" on the reopened doc hides layer 1 and shifts it (+12, +8)
        if (!applyCompById(back, back.comps[1].id)) return false;
        if (back.layers[1].visible) return false;
        if (back.layers[1].x != 32 || back.layers[1].y != 24) return false;
    }

    // Size-limit automatic promotion from PSD to PSB & maximizeCompatibility=false placeholder
    {
        PsdExportOptions opts;
        opts.psdSizeLimit = 100; // tiny limit forces promotion
        opts.maximizeCompatibility = false;
        PsdFile pf;
        std::vector<std::string> warns;
        if (exportDocToPsd(d, pf, opts, &warns)) return false;
        if (pf.header.version != Version::Psb) return false;
        if (pf.hasRealMergedData() != std::optional<bool>(false)) return false;
        if (pf.header.channels != 3) return false;
    }
    return true;
}

// Helper to synthesize a TySh block with custom transform, EngineData, optional bounds/boundingBox/TextIndex and trailing f32 bounds.
static std::vector<uint8_t> makeCustomTysh(const double m[6], const std::string& txt, const std::string& ed,
                                           const double* boundsRect = nullptr, const double* bboxRect = nullptr,
                                           int textIndex = -1, const float* trailF32 = nullptr) {
    Descriptor td = Descriptor::make("TxLr");
    td.with("Txt ", Value::makeText(UnicodeString::fromUtf8Nul(txt)))
      .with("Ornt", Value::makeEnum("Ornt", "Hrzn"))
      .with("AntA", Value::makeEnum("Annt", "AnSm"));
    if (!ed.empty())
        td.with("EngineData", Value::makeRawData(std::vector<uint8_t>(ed.begin(), ed.end())));
    if (textIndex >= 0) td.with("TextIndex", Value::makeInt(textIndex));
    auto addRect = [&](const char* key, const double r[4]) {
        Descriptor d = Descriptor::make("Rctn");
        d.with("Left", Value::makeUnitFloat("#Pxl", r[0]))
         .with("Top ", Value::makeUnitFloat("#Pxl", r[1]))
         .with("Rght", Value::makeUnitFloat("#Pxl", r[2]))
         .with("Btom", Value::makeUnitFloat("#Pxl", r[3]));
        td.with(key, Value::makeDesc(d));
    };
    if (boundsRect) addRect("bounds", boundsRect);
    if (bboxRect) addRect("boundingBox", bboxRect);

    Descriptor wd = Descriptor::make("warp");
    wd.with("warpStyle", Value::makeEnum("warpStyle", "warpNone"))
      .with("warpValue", Value::makeDouble(0.0))
      .with("warpPerspective", Value::makeDouble(0.0))
      .with("warpPerspectiveOther", Value::makeDouble(0.0))
      .with("warpRotate", Value::makeEnum("Ornt", "Hrzn"));

    std::vector<uint8_t> out;
    putU16(out, 1);
    for (int i = 0; i < 6; ++i) putF64(out, m[i]);
    putU16(out, 50);
    VersionedDescriptor::make(std::move(td)).write(out);
    putU16(out, 1);
    VersionedDescriptor::make(std::move(wd)).write(out);
    for (int i = 0; i < 4; ++i) {
        const float v = trailF32 ? trailF32[i] : 0.0f;
        uint32_t bits = 0; memcpy(&bits, &v, 4);
        putU32(out, bits);
    }
    return out;
}

// ---- 18. PSD partial EngineData area (paragraph) type fallback & sheet cascade ----
bool testPsdPartialEngineDataAreaTypeFallback() {
    const double ident[6] = {1, 0, 0, 1, 40, 60};

    // A. Partial EngineData declares ShapeType 1 (box) WITHOUT BoxBounds -> falls back to descriptor `bounds`
    {
        const std::string partialEd =
            "<< /EngineDict << /Editor << /Text (Paragraph text here\\r) >> "
            "/Rendered << /Shapes << /Children [ << /ShapeType 1 /Cookie << /Photoshop << /ShapeType 1 >> >> >> ] >> >> >> >>";
        const double descBounds[4] = {10.0, 20.0, 210.0, 140.0};
        auto tysh = makeCustomTysh(ident, "Paragraph text here", partialEd, descBounds);
        Text t; Fill fl;
        if (!parseTyshText(tysh.data(), tysh.size(), 72.0f, t, fl)) return false;
        if (std::fabs(t.boxWidth - 200.0f) > 0.1f || std::fabs(t.boxHeight - 120.0f) > 0.1f) return false;
        if (std::fabs(t.x - 50.0f) > 0.1f || std::fabs(t.y - 80.0f) > 0.1f) return false;
    }

    // B. Partial EngineData declares ShapeType 1 without BoxBounds or `bounds` -> falls back to trailing 4 x f32 bounds
    {
        const std::string partialEd =
            "<< /EngineDict << /Rendered << /Shapes << /Children [ << /Cookie << /Photoshop << /ShapeType 1 >> >> >> ] >> >> >> >>";
        const float trail[4] = {0.0f, 0.0f, 180.0f, 95.0f};
        auto tysh = makeCustomTysh(ident, "Trailing box", partialEd, nullptr, nullptr, -1, trail);
        Text t; Fill fl;
        if (!parseTyshText(tysh.data(), tysh.size(), 72.0f, t, fl)) return false;
        if (std::fabs(t.boxWidth - 180.0f) > 0.1f || std::fabs(t.boxHeight - 95.0f) > 0.1f) return false;
    }

    // C. Truncated EngineData (missing closing >>) still recovers BoxBounds (even when ShapeType omitted)
    {
        const std::string truncEd =
            "<< /EngineDict << /Editor << /Text (Truncated\\r) >> "
            "/Rendered << /Shapes << /Children [ << /Cookie << /Photoshop << /BoxBounds [ 5.0 10.0 155.0 90.0 ] >>";
        auto tysh = makeCustomTysh(ident, "Truncated", truncEd);
        Text t; Fill fl;
        if (!parseTyshText(tysh.data(), tysh.size(), 72.0f, t, fl)) return false;
        if (std::fabs(t.boxWidth - 150.0f) > 0.1f || std::fabs(t.boxHeight - 80.0f) > 0.1f) return false;
        if (std::fabs(t.x - 45.0f) > 0.1f || std::fabs(t.y - 70.0f) > 0.1f) return false;
    }

    // D. Style sheet cascade (DocumentResources / TheNormalStyleSheet / TheNormalParagraphSheet, #3795)
    //    + non-finite style numbers safely ignored (PhotoCraft nonfinite_tests)
    {
        const std::string cascadeEd =
            "<< /EngineDict << /Editor << /Text (Cascaded\\r) >> "
            "/ParagraphRun << /RunArray [ << /ParagraphSheet << /Properties << >> >> >> ] >> "
            "/StyleRun << /RunArray [ << /StyleSheet << /StyleSheetData << /Tracking nan >> >> >> ] >> >> "
            "/DocumentResources << "
            "/TheNormalParagraphSheet 0 /ParagraphSheetSet [ << /Properties << /Justification 2 >> >> ] "
            "/TheNormalStyleSheet 0 /StyleSheetSet [ << /StyleSheetData << /FontSize 34.0 /FillColor << /Type 1 /Values [ 1.0 0.2 0.6 0.9 ] >> >> >> ] >> >>";
        auto tysh = makeCustomTysh(ident, "Cascaded", cascadeEd);
        Text t; Fill fl;
        if (!parseTyshText(tysh.data(), tysh.size(), 72.0f, t, fl)) return false;
        if (t.align != 1) return false; // Center (PS Justification 2)
        if (std::fabs(t.size - 34.0f) > 0.1f || std::fabs(t.tracking) > 0.01f) return false;
        if (std::fabs(fl.colour[0] - 0.2f) > 0.01f || std::fabs(fl.colour[2] - 0.9f) > 0.01f) return false;
    }
    return true;
}

// ---- 19. PSD Txt2 box frame fallback, frame matrix (#1317), path frame (#7962) & area export ----
bool testPsdTxt2FramePathAndAreaExportFallback() {
    // A. Txt2 frame kind 1 (BOX_FRAME) supplies paragraph box when EngineData lacks Rendered/Shapes
    {
        const double ident[6] = {1, 0, 0, 1, 20, 30};
        const std::string minimalEd = "<< /EngineDict << /Editor << /Text (From Txt2 Box\\r) >> >> >>";
        auto tysh = makeCustomTysh(ident, "From Txt2 Box", minimalEd, nullptr, nullptr, 0);
        // 4 straight cubic segments of a 220x110 box at (0,0)
        const std::string txt2 =
            "/0 << /8 << /0 [ << /0 << "
            "/1 << /0 [ 0.0 0.0 0.0 0.0 220.0 0.0 220.0 0.0  220.0 0.0 220.0 0.0 220.0 110.0 220.0 110.0  "
            "220.0 110.0 220.0 110.0 0.0 110.0 0.0 110.0  0.0 110.0 0.0 110.0 0.0 0.0 0.0 0.0 ] >> "
            "/2 << /0 1 >> >> >> ] >> >> "
            "/1 << /1 [ << /0 << /0 (From Txt2 Box\\r) >> /1 << /0 [ << /0 0 >> ] >> >> ] >>";
        Text t; Fill fl;
        if (!parseTyshText(tysh.data(), tysh.size(), 72.0f, (const uint8_t*)txt2.data(), txt2.size(), t, fl)) return false;
        if (std::fabs(t.boxWidth - 220.0f) > 0.1f || std::fabs(t.boxHeight - 110.0f) > 0.1f) return false;
    }

    // B. Txt2 frame matrix moves box text onto TySh `bounds` (after PhotoCraft txt2_frame_moves_box_text_onto_its_bounds #1317)
    {
        const double m[6] = {1, 0, 0, 1, -700.0, -300.0};
        const std::string boxEd =
            "<< /EngineDict << /Editor << /Text (Casemiro 45\\r) >> "
            "/Rendered << /Shapes << /Children [ << /ShapeType 1 /Cookie << /Photoshop << /BoxBounds [ 500.0 600.0 800.0 690.0 ] >> >> >> ] >> >> >> >>";
        const double psBounds[4] = {960.0, 300.0, 1260.0, 390.0};
        auto tysh = makeCustomTysh(m, "Casemiro 45", boxEd, psBounds, nullptr, 0);
        const std::string txt2 =
            "/0 << /8 << /0 [ << /0 << /2 << /2 [ 1.0 0.0 0.0 1.0 460.0 -300.0 ] >> >> >> ] >> >> "
            "/1 << /1 [ << /0 << /0 (Casemiro 45\\r) >> /1 << /2 [ << /6 [ << /10 0 >> ] >> ] >> >> ] >>";
        Text t; Fill fl;
        if (!parseTyshText(tysh.data(), tysh.size(), 72.0f, (const uint8_t*)txt2.data(), txt2.size(), t, fl)) return false;
        // Box top-left lands at (260, 0) instead of (-200, 300)
        if (std::fabs(t.x - 260.0f) > 0.2f || std::fabs(t.y - 0.0f) > 0.2f) return false;
        if (std::fabs(t.boxWidth - 300.0f) > 0.2f || std::fabs(t.boxHeight - 90.0f) > 0.2f) return false;
    }

    // C. Txt2 path frame: valid wave loads as pathText; corrupt path falls back to paragraph box with warning (#7962)
    {
        const double ident[6] = {1, 0, 0, 1, 50, 50};
        const std::string boxEd =
            "<< /EngineDict << /Editor << /Text (Wave\\r) >> "
            "/Rendered << /Shapes << /Children [ << /ShapeType 1 /Cookie << /Photoshop << /BoxBounds [ 0.0 0.0 240.0 80.0 ] >> >> >> ] >> >> >> >>";
        auto tysh = makeCustomTysh(ident, "Wave", boxEd, nullptr, nullptr, 0);
        const std::string goodTxt2 =
            "/0 << /8 << /0 [ << /0 << "
            "/1 << /0 [ 16.0 100.0 46.0 40.0 120.0 40.0 160.0 80.0  160.0 80.0 200.0 120.0 274.0 100.0 304.0 60.0 ] >> "
            "/2 << /0 2 /2 [ 1.0 0.0 0.0 1.0 -16.0 -52.12246 ] /6 [ -1.0 -1.0 ] >> >> >> ] >> >> "
            "/1 << /1 [ << /0 << /0 (Wave\\r) >> /1 << /0 [ << /0 0 >> ] >> >> ] >>";
        Text t; Fill fl; std::string warn;
        if (!parseTyshText(tysh.data(), tysh.size(), 72.0f, (const uint8_t*)goodTxt2.data(), goodTxt2.size(), t, fl, &warn)) return false;
        if (!t.pathText || t.path.size() != 1 || t.path[0].knots.size() != 3 || !warn.empty()) return false;

        // Corrupt path (odd coordinate count) -> falls back to paragraph box + emits warning
        const std::string badTxt2 =
            "/0 << /8 << /0 [ << /0 << /1 << /0 [ 10.0 20.0 30.0 ] >> /2 << /0 2 >> >> >> ] >> >> "
            "/1 << /1 [ << /0 << /0 (Wave\\r) >> /1 << /0 [ << /0 0 >> ] >> >> ] >>";
        Text fb; Fill fbFl; std::string fbWarn;
        if (!parseTyshText(tysh.data(), tysh.size(), 72.0f, (const uint8_t*)badTxt2.data(), badTxt2.size(), fb, fbFl, &fbWarn)) return false;
        if (fb.pathText || std::fabs(fb.boxWidth - 240.0f) > 0.1f || fbWarn.find("paragraph") == std::string::npos) return false;
    }

    // D. Area text PSD export: finite path saves as paragraph BoxBounds; non-finite path saves as point text (PhotoCraft psd.rs)
    {
        Text areaT;
        areaT.str = "Area"; areaT.size = 24.0f; areaT.areaText = true;
        Subpath sp; sp.closed = true;
        sp.knots.push_back(Knot{10, 20, 10, 20, 10, 20, false});
        sp.knots.push_back(Knot{170, 20, 170, 20, 170, 20, false});
        sp.knots.push_back(Knot{170, 120, 170, 120, 170, 120, false});
        sp.knots.push_back(Knot{10, 120, 10, 120, 10, 120, false});
        areaT.path = {sp};
        Fill fl; fl.kind = FILL_SOLID;
        auto blk = writeTyshBlock(areaT, fl, 72.0f);
        Text back; Fill backFl;
        if (!parseTyshText(blk.data(), blk.size(), 72.0f, back, backFl)) return false;
        if (std::fabs(back.boxWidth - 160.0f) > 0.2f || std::fabs(back.boxHeight - 100.0f) > 0.2f) return false;

        // Non-finite path coordinate falls back to point text
        areaT.path[0].knots[1].ax = std::numeric_limits<float>::quiet_NaN();
        auto badBlk = writeTyshBlock(areaT, fl, 72.0f);
        Text backPt; Fill backPtFl;
        if (!parseTyshText(badBlk.data(), badBlk.size(), 72.0f, backPt, backPtFl)) return false;
        if (backPt.boxWidth > 0.0f || backPt.boxHeight > 0.0f) return false;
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
        {"PSD layer styles lfx2 (all 10 effects, multi-instance, contours) and legacy lrFX", testEffectsLfx2AndLrfx},
        {"PSD Blend If ranges, SoCo/GdFl fill layers and color descriptor decoders", testBlendIfAndFills},
        {"PSD all 16 adjustment layers (incl. clrL LUT, phfl XYZ, brit/cged extended guard)", testAllSixteenAdjustments},
        {"PSD paths (2000..2997/1025/2999), vmsk/vstk shape layers and rasterized vector masks", testPathsVectorMasksAndShapes},
        {"PSD artboards (artb), shmd/cmls metadata and Layer Comps resource 1065", testArtboardsAndLayerComps},
        {"PSD text TySh (EngineData, warp, rendered pixels preserved) and slices resource 1050", testTextTyshAndSlices},
        {"PSD/PSB export full round-trip (layers, groups, masks, styles, Blend If, adj, fill, shape, text, paths, slices, comps, PSB promotion)", testPsdExportFullRoundTrip},
        {"PSD partial EngineData area (paragraph) type fallback, truncated recovery & sheet cascade (#3795)", testPsdPartialEngineDataAreaTypeFallback},
        {"PSD Txt2 box frame fallback, frame matrix (#1317), path frame (#7962) & area export", testPsdTxt2FramePathAndAreaExportFallback},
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
