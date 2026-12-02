// Chimera - DirectDraw Surface (.dds) 2D texture codec (uncompressed 8/16/24/32-bit masks,
// BC1/BC2/BC3 DXT1/DXT3/DXT5 decoder & PCA+least-squares encoder, DX10 header support, mipmaps).
// Ported from PhotoCraft (github.com/storytold/photocraft, crates/codecs/src/codecs/{dds,dds_bc}.rs,
// MIT OR Apache-2.0).

#include "codecs_ext.h"
#include "util.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <optional>
#include <string>
#include <vector>

namespace Codecs {

namespace {

static constexpr size_t kDdsHeader = 128;
static constexpr size_t kDx10Header = 20;

static constexpr uint32_t kDdsdCaps = 0x1;
static constexpr uint32_t kDdsdHeight = 0x2;
static constexpr uint32_t kDdsdWidth = 0x4;
static constexpr uint32_t kDdsdPitch = 0x8;
static constexpr uint32_t kDdsdPixelFormat = 0x1000;
static constexpr uint32_t kDdsdMipmapCount = 0x20000;
static constexpr uint32_t kDdsdLinearSize = 0x80000;
static constexpr uint32_t kDdsdDepth = 0x800000;

static constexpr uint32_t kDdpfAlphaPixels = 0x1;
static constexpr uint32_t kDdpfFourCc = 0x4;
static constexpr uint32_t kDdpfRgb = 0x40;
static constexpr uint32_t kDdpfLuminance = 0x20000;

static constexpr uint32_t kDdscapsComplex = 0x8;
static constexpr uint32_t kDdscapsTexture = 0x1000;
static constexpr uint32_t kDdscapsMipmap = 0x400000;

static constexpr uint32_t kDdscaps2Cubemap = 0x200;
static constexpr uint32_t kDdscaps2Volume = 0x200000;
static constexpr uint32_t kDimTexture2D = 3;
static constexpr uint32_t kMiscTextureCube = 0x4;

inline uint16_t rdU16Le(const uint8_t* p) {
    return uint16_t(uint16_t(p[0]) | (uint16_t(p[1]) << 8));
}
inline uint32_t rdU32Le(const uint8_t* p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
inline void wrU32Le(uint8_t* p, uint32_t v) {
    p[0] = uint8_t(v); p[1] = uint8_t(v >> 8); p[2] = uint8_t(v >> 16); p[3] = uint8_t(v >> 24);
}
inline int ctz32(uint32_t v) {
    int n = 0;
    while ((v & 1u) == 0 && n < 32) { v >>= 1; ++n; }
    return n;
}

// ---- BC1/BC2/BC3 palettes & encoder (after PhotoCraft crates/codecs/src/codecs/dds_bc.rs) ----

using BcBlock = std::array<std::array<uint8_t, 4>, 16>;

static std::array<uint8_t, 3> rgb565(uint16_t c) {
    auto sc = [](uint32_t v, uint32_t mx) -> uint8_t { return uint8_t((v * 255u + mx / 2u) / mx); };
    return {sc(c >> 11, 31), sc((c >> 5) & 63, 63), sc(c & 31, 31)};
}

static uint16_t to565(const std::array<float, 3>& c) {
    auto q = [](float v, float mx) -> uint16_t { return uint16_t(std::lround(std::clamp(v, 0.0f, 255.0f) * mx / 255.0f)); };
    return uint16_t((q(c[0], 31.0f) << 11) | (q(c[1], 63.0f) << 5) | q(c[2], 31.0f));
}

// after PhotoCraft (crates/codecs/src/codecs/dds_bc.rs colour_palette)
static std::array<std::array<uint8_t, 4>, 4> colourPalette(uint16_t c0, uint16_t c1, bool four) {
    auto a = rgb565(c0), b = rgb565(c1);
    auto mix = [&](uint32_t wa, uint32_t wb) -> std::array<uint8_t, 4> {
        const uint32_t d = wa + wb;
        return {
            uint8_t((wa * a[0] + wb * b[0] + d / 2) / d),
            uint8_t((wa * a[1] + wb * b[1] + d / 2) / d),
            uint8_t((wa * a[2] + wb * b[2] + d / 2) / d),
            255
        };
    };
    if (four) return {{{a[0], a[1], a[2], 255}, {b[0], b[1], b[2], 255}, mix(2, 1), mix(1, 2)}};
    return {{{a[0], a[1], a[2], 255}, {b[0], b[1], b[2], 255}, mix(1, 1), {0, 0, 0, 0}}};
}

// after PhotoCraft (crates/codecs/src/codecs/dds_bc.rs alpha_palette)
static std::array<uint8_t, 8> alphaPalette(uint8_t a0, uint8_t a1) {
    std::array<uint8_t, 8> pal = {a0, a1, 0, 0, 0, 0, 0, 255};
    if (a0 > a1) {
        for (uint32_t k = 2; k < 8; ++k) pal[k] = uint8_t(((8 - k) * a0 + (k - 1) * a1 + 3) / 7);
    } else {
        for (uint32_t k = 2; k < 6; ++k) pal[k] = uint8_t(((6 - k) * a0 + (k - 1) * a1 + 2) / 5);
    }
    return pal;
}

static BcBlock decodeBc1Block(const uint8_t* blk, bool oneBitAlpha) {
    const uint16_t c0 = rdU16Le(blk);
    const uint16_t c1 = rdU16Le(blk + 2);
    const auto pal = colourPalette(c0, c1, c0 > c1 || !oneBitAlpha);
    const uint32_t idx = rdU32Le(blk + 4);
    BcBlock out{};
    for (int t = 0; t < 16; ++t) out[t] = pal[(idx >> (2 * t)) & 3u];
    return out;
}

static std::array<uint8_t, 16> decodeBc2Alpha(const uint8_t* blk) {
    uint64_t bits = 0;
    for (int i = 0; i < 8; ++i) bits |= uint64_t(blk[i]) << (8 * i);
    std::array<uint8_t, 16> out{};
    for (int t = 0; t < 16; ++t) out[t] = uint8_t(((bits >> (4 * t)) & 0xFu) * 17u);
    return out;
}

static std::array<uint8_t, 16> decodeBc3Alpha(const uint8_t* blk) {
    const auto pal = alphaPalette(blk[0], blk[1]);
    uint64_t bits = 0;
    for (int i = 0; i < 6; ++i) bits |= uint64_t(blk[2 + i]) << (8 * i);
    std::array<uint8_t, 16> out{};
    for (int t = 0; t < 16; ++t) out[t] = pal[(bits >> (3 * t)) & 7u];
    return out;
}

static uint32_t colorDistSq(const std::array<uint8_t, 4>& a, const std::array<uint8_t, 4>& b) {
    uint32_t s = 0;
    for (int i = 0; i < 3; ++i) { int d = int(a[i]) - int(b[i]); s += uint32_t(d * d); }
    return s;
}

static std::array<uint8_t, 8> packBc1(uint16_t c0, uint16_t c1, uint32_t idx) {
    return {
        uint8_t(c0), uint8_t(c0 >> 8), uint8_t(c1), uint8_t(c1 >> 8),
        uint8_t(idx), uint8_t(idx >> 8), uint8_t(idx >> 16), uint8_t(idx >> 24)
    };
}

// after PhotoCraft (crates/codecs/src/codecs/dds_bc.rs principal_endpoints)
static std::pair<std::array<float, 3>, std::array<float, 3>> principalEndpoints(const std::vector<std::array<float, 3>>& cols) {
    const float n = float((std::max)(cols.size(), size_t(1)));
    std::array<float, 3> mean{0, 0, 0};
    for (const auto& c : cols) for (int i = 0; i < 3; ++i) mean[i] += c[i] / n;
    float cov[3][3] = {};
    for (const auto& c : cols) {
        const float d[3] = {c[0] - mean[0], c[1] - mean[1], c[2] - mean[2]};
        for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) cov[i][j] += d[i] * d[j];
    }
    auto times = [&](const std::array<float, 3>& a) -> std::array<float, 3> {
        return {
            cov[0][0] * a[0] + cov[0][1] * a[1] + cov[0][2] * a[2],
            cov[1][0] * a[0] + cov[1][1] * a[1] + cov[1][2] * a[2],
            cov[2][0] * a[0] + cov[2][1] * a[1] + cov[2][2] * a[2]
        };
    };
    std::array<float, 3> bestAxis{1, 0, 0};
    float bestSpread = -1.0f;
    for (int start = 0; start < 3; ++start) {
        std::array<float, 3> axis{0, 0, 0};
        axis[start] = 1.0f;
        for (int it = 0; it < 8; ++it) {
            auto nx = times(axis);
            const float len = std::sqrt(nx[0] * nx[0] + nx[1] * nx[1] + nx[2] * nx[2]);
            if (len <= 1e-12f || !std::isfinite(len)) break;
            axis = {nx[0] / len, nx[1] / len, nx[2] / len};
        }
        auto ta = times(axis);
        const float sp = ta[0] * axis[0] + ta[1] * axis[1] + ta[2] * axis[2];
        if (sp > bestSpread) { bestSpread = sp; bestAxis = axis; }
    }
    float lo = (std::numeric_limits<float>::max)();
    float hi = -(std::numeric_limits<float>::max)();
    for (const auto& c : cols) {
        const float t = (c[0] - mean[0]) * bestAxis[0] + (c[1] - mean[1]) * bestAxis[1] + (c[2] - mean[2]) * bestAxis[2];
        lo = (std::min)(lo, t);
        hi = (std::max)(hi, t);
    }
    if (lo > hi) return {mean, mean};
    auto at = [&](float t) -> std::array<float, 3> {
        return {
            std::clamp(mean[0] + t * bestAxis[0], 0.0f, 255.0f),
            std::clamp(mean[1] + t * bestAxis[1], 0.0f, 255.0f),
            std::clamp(mean[2] + t * bestAxis[2], 0.0f, 255.0f)
        };
    };
    return {at(lo), at(hi)};
}

// after PhotoCraft (crates/codecs/src/codecs/dds_bc.rs fit)
static std::pair<std::array<uint8_t, 8>, uint32_t> fitColour(const BcBlock& blk, uint16_t opaque, uint16_t trans,
                                                             uint16_t e0, uint16_t e1, bool four) {
    const uint16_t c0 = (four == (e0 >= e1)) ? e0 : e1;
    const uint16_t c1 = (four == (e0 >= e1)) ? e1 : e0;
    const bool useFour = four && (c0 > c1);
    const auto pal = colourPalette(c0, c1, useFour);
    const int choices = useFour ? 4 : 3;
    uint32_t indices = 0, error = 0;
    for (int t = 0; t < 16; ++t) {
        uint32_t bestIdx = 0;
        if ((trans >> t) & 1u) {
            bestIdx = 3;
        } else if ((opaque >> t) & 1u) {
            uint32_t bestD = 0xFFFFFFFFu;
            for (int i = 0; i < choices; ++i) {
                const uint32_t d = colorDistSq(blk[t], pal[i]);
                if (d < bestD) { bestD = d; bestIdx = uint32_t(i); }
            }
            error += bestD;
        }
        indices |= bestIdx << (2 * t);
    }
    return {packBc1(c0, c1, indices), error};
}

// after PhotoCraft (crates/codecs/src/codecs/dds_bc.rs least_squares)
static std::optional<std::pair<uint16_t, uint16_t>> leastSquares(const BcBlock& blk, uint16_t opaque, const std::array<uint8_t, 8>& bytes) {
    const uint16_t c0 = rdU16Le(bytes.data());
    const uint16_t c1 = rdU16Le(bytes.data() + 2);
    const uint32_t idx = rdU32Le(bytes.data() + 4);
    const bool four = (c0 > c1);
    float aa = 0, ab = 0, bb = 0;
    float ax[3] = {}, bx[3] = {};
    for (int t = 0; t < 16; ++t) {
        if (((opaque >> t) & 1u) == 0) continue;
        const uint32_t ii = (idx >> (2 * t)) & 3u;
        float a = 0;
        if (ii == 0) a = 1.0f;
        else if (ii == 1) a = 0.0f;
        else if (four && ii == 2) a = 2.0f / 3.0f;
        else if (four && ii == 3) a = 1.0f / 3.0f;
        else if (!four && ii == 2) a = 0.5f;
        else continue;
        const float b = 1.0f - a;
        aa += a * a; ab += a * b; bb += b * b;
        for (int c = 0; c < 3; ++c) {
            ax[c] += a * float(blk[t][c]);
            bx[c] += b * float(blk[t][c]);
        }
    }
    const float det = aa * bb - ab * ab;
    if (std::fabs(det) < 1e-3f) return std::nullopt;
    std::array<float, 3> e0, e1;
    for (int c = 0; c < 3; ++c) {
        e0[c] = (ax[c] * bb - bx[c] * ab) / det;
        e1[c] = (bx[c] * aa - ax[c] * ab) / det;
    }
    return std::make_pair(to565(e0), to565(e1));
}

// after PhotoCraft (crates/codecs/src/codecs/dds_bc.rs colour_block)
static std::array<uint8_t, 8> encodeColourBlock(const BcBlock& blk, uint16_t opaque, uint16_t trans, bool bc1) {
    std::vector<std::array<float, 3>> cols;
    for (int t = 0; t < 16; ++t) {
        if ((opaque >> t) & 1u) cols.push_back({float(blk[t][0]), float(blk[t][1]), float(blk[t][2])});
    }
    if (cols.empty()) return packBc1(0, 0, trans != 0 ? 0xFFFFFFFFu : 0u);
    auto [lo, hi] = principalEndpoints(cols);
    std::vector<std::pair<uint16_t, uint16_t>> cands = {{to565(lo), to565(hi)}};
    std::vector<bool> modes;
    if (trans != 0) modes = {false};
    else if (bc1) modes = {true, false};
    else modes = {true};

    bool hasBest = false;
    uint32_t bestErr = 0xFFFFFFFFu;
    std::array<uint8_t, 8> bestBytes{};
    for (int round = 0; round < 3; ++round) {
        for (auto [e0, e1] : cands) {
            for (bool four : modes) {
                auto [bytes, err] = fitColour(blk, opaque, trans, e0, e1, four);
                if (!hasBest || err < bestErr) { hasBest = true; bestErr = err; bestBytes = bytes; }
            }
        }
        if (!hasBest || bestErr == 0 || round == 2) break;
        cands.clear();
        if (auto ls = leastSquares(blk, opaque, bestBytes)) cands.push_back(*ls);
        if (cands.empty()) break;
    }
    return bestBytes;
}

static std::pair<std::array<uint8_t, 8>, uint32_t> fitAlpha(const BcBlock& blk, uint16_t inside, uint8_t a0, uint8_t a1) {
    const auto pal = alphaPalette(a0, a1);
    uint64_t bits = 0;
    uint32_t error = 0;
    for (int t = 0; t < 16; ++t) {
        uint64_t bestIdx = 0;
        if ((inside >> t) & 1u) {
            uint32_t bestD = 0xFFFFFFFFu;
            for (int i = 0; i < 8; ++i) {
                const int d = int(blk[t][3]) - int(pal[i]);
                const uint32_t sq = uint32_t(d * d);
                if (sq < bestD) { bestD = sq; bestIdx = uint64_t(i); }
            }
            error += bestD;
        }
        bits |= bestIdx << (3 * t);
    }
    std::array<uint8_t, 8> out = {a0, a1, 0, 0, 0, 0, 0, 0};
    for (int i = 0; i < 6; ++i) out[2 + i] = uint8_t((bits >> (8 * i)) & 0xFFu);
    return {out, error};
}

static std::array<uint8_t, 8> encodeBc1(const BcBlock& blk, uint16_t inside) {
    uint16_t trans = 0;
    for (int t = 0; t < 16; ++t) if (((inside >> t) & 1u) && blk[t][3] < 128) trans |= uint16_t(1u << t);
    return encodeColourBlock(blk, uint16_t(inside & ~trans), trans, true);
}

static std::array<uint8_t, 16> encodeBc2(const BcBlock& blk, uint16_t inside) {
    uint64_t abits = 0;
    for (int t = 0; t < 16; ++t) abits |= ((uint64_t(blk[t][3]) * 15u + 127u) / 255u) << (4 * t);
    auto col = encodeColourBlock(blk, inside, 0, false);
    std::array<uint8_t, 16> out{};
    for (int i = 0; i < 8; ++i) out[i] = uint8_t((abits >> (8 * i)) & 0xFFu);
    std::memcpy(out.data() + 8, col.data(), 8);
    return out;
}

static std::array<uint8_t, 16> encodeBc3(const BcBlock& blk, uint16_t inside) {
    uint8_t lo = 255, hi = 0, midLo = 255, midHi = 0;
    bool any = false, anyMid = false;
    for (int t = 0; t < 16; ++t) {
        if (((inside >> t) & 1u) == 0) continue;
        const uint8_t a = blk[t][3];
        any = true;
        lo = (std::min)(lo, a); hi = (std::max)(hi, a);
        if (a != 0 && a != 255) { anyMid = true; midLo = (std::min)(midLo, a); midHi = (std::max)(midHi, a); }
    }
    if (!any) { lo = hi = 0; }
    if (!anyMid) { midLo = midHi = 0; }
    auto [eightB, eightE] = fitAlpha(blk, inside, hi, lo);
    auto [sixB, sixE] = fitAlpha(blk, inside, midLo, midHi);
    const auto& ab = (sixE < eightE) ? sixB : eightB;
    auto col = encodeColourBlock(blk, inside, 0, false);
    std::array<uint8_t, 16> out{};
    std::memcpy(out.data(), ab.data(), 8);
    std::memcpy(out.data() + 8, col.data(), 8);
    return out;
}

// ---- DDS header decode/encode (after PhotoCraft crates/codecs/src/codecs/dds.rs) ----

struct MaskField {
    uint32_t shift = 0;
    uint32_t maxVal = 0;
    bool present = false;

    uint8_t get(uint32_t px) const {
        if (!present) return 0;
        const uint64_t v = (px >> shift) & maxVal;
        return uint8_t((v * 255u + maxVal / 2u) / maxVal);
    }
};

static bool makeMaskField(uint32_t mask, uint32_t bits, MaskField& out, std::string& err) {
    out = {};
    if (mask == 0) return true;
    const uint32_t shift = uint32_t(ctz32(mask));
    const uint32_t maxVal = mask >> shift;
    if ((maxVal & (maxVal + 1u)) != 0 || (bits < 32 && (mask >> bits) != 0)) {
        err = "DDS channel mask is not contiguous";
        return false;
    }
    out.shift = shift;
    out.maxVal = maxVal;
    out.present = true;
    return true;
}

struct DdsEncoding {
    enum Kind { Masks, Bc1, Bc2, Bc3 } kind = Masks;
    size_t bpp = 4;
    bool gray = false;
    MaskField fields[4];
};

static bool decodeDdsToImage(const uint8_t* b, size_t len, Image& outImg, std::string& err) {
    if (len < kDdsHeader || std::memcmp(b, "DDS ", 4) != 0) { err = "not a DDS file"; return false; }
    if (rdU32Le(b + 4) != 124) { err = "DDS header size is not 124"; return false; }

    const uint32_t flags = rdU32Le(b + 8);
    const uint32_t h = rdU32Le(b + 12);
    const uint32_t w = rdU32Le(b + 16);
    const uint32_t depth = rdU32Le(b + 24);
    const uint32_t caps2 = rdU32Le(b + 112);

    if (caps2 & kDdscaps2Cubemap) { err = "DDS cubemaps are not supported"; return false; }
    if ((caps2 & kDdscaps2Volume) || ((flags & kDdsdDepth) && depth > 1)) { err = "DDS volume textures are not supported"; return false; }
    if (w == 0 || h == 0 || w > 262144 || h > 262144 || uint64_t(w) * uint64_t(h) * 4ull > Psd::MAX_DECODED_BYTES) {
        err = "invalid DDS dimensions";
        return false;
    }

    const uint32_t pfFlags = rdU32Le(b + 80);
    const bool isDx10 = (pfFlags & kDdpfFourCc) && std::memcmp(b + 84, "DX10", 4) == 0;
    DdsEncoding enc;
    size_t dataStart = kDdsHeader;

    auto initMasks = [&](uint32_t bits, const uint32_t masks[4], bool gray) -> bool {
        if (bits != 8 && bits != 16 && bits != 24 && bits != 32) { err = "unsupported DDS bit count"; return false; }
        enc.kind = DdsEncoding::Masks;
        enc.bpp = bits / 8;
        enc.gray = gray;
        for (int i = 0; i < 4; ++i) if (!makeMaskField(masks[i], bits, enc.fields[i], err)) return false;
        const bool hasCol = gray ? enc.fields[0].present : (enc.fields[0].present || enc.fields[1].present || enc.fields[2].present);
        if (!hasCol) { err = "DDS pixel format has no colour channel masks"; return false; }
        return true;
    };

    if (isDx10) {
        if (len < kDdsHeader + kDx10Header) { err = "truncated DDS DX10 header"; return false; }
        dataStart = kDdsHeader + kDx10Header;
        const uint32_t dxgi = rdU32Le(b + kDdsHeader);
        const uint32_t dim = rdU32Le(b + kDdsHeader + 4);
        const uint32_t misc = rdU32Le(b + kDdsHeader + 8);
        const uint32_t arr = rdU32Le(b + kDdsHeader + 12);
        if (misc & kMiscTextureCube) { err = "DDS cubemaps are not supported"; return false; }
        if (dim != kDimTexture2D) { err = "only 2D DDS textures are supported"; return false; }
        if (arr > 1) { err = "DDS texture arrays are not supported"; return false; }
        const uint32_t mRgba[4] = {0xFFu, 0xFF00u, 0xFF0000u, 0xFF000000u};
        const uint32_t mBgra[4] = {0xFF0000u, 0xFF00u, 0xFFu, 0xFF000000u};
        const uint32_t mBgrx[4] = {0xFF0000u, 0xFF00u, 0xFFu, 0u};
        if (dxgi >= 27 && dxgi <= 29) { if (!initMasks(32, mRgba, false)) return false; }
        else if (dxgi == 87 || dxgi == 90 || dxgi == 91) { if (!initMasks(32, mBgra, false)) return false; }
        else if (dxgi == 88 || dxgi == 92 || dxgi == 93) { if (!initMasks(32, mBgrx, false)) return false; }
        else if (dxgi >= 70 && dxgi <= 72) enc.kind = DdsEncoding::Bc1;
        else if (dxgi >= 73 && dxgi <= 75) enc.kind = DdsEncoding::Bc2;
        else if (dxgi >= 76 && dxgi <= 78) enc.kind = DdsEncoding::Bc3;
        else { err = "unsupported DXGI format " + std::to_string(dxgi); return false; }
    } else if (pfFlags & kDdpfFourCc) {
        if (std::memcmp(b + 84, "DXT1", 4) == 0) enc.kind = DdsEncoding::Bc1;
        else if (std::memcmp(b + 84, "DXT3", 4) == 0) enc.kind = DdsEncoding::Bc2;
        else if (std::memcmp(b + 84, "DXT5", 4) == 0) enc.kind = DdsEncoding::Bc3;
        else { err = "unsupported DDS FourCC compression"; return false; }
    } else if (pfFlags & kDdpfRgb) {
        const uint32_t alphaMask = (pfFlags & kDdpfAlphaPixels) ? rdU32Le(b + 104) : 0u;
        const uint32_t masks[4] = {rdU32Le(b + 92), rdU32Le(b + 96), rdU32Le(b + 100), alphaMask};
        if (!initMasks(rdU32Le(b + 88), masks, false)) return false;
    } else if (pfFlags & kDdpfLuminance) {
        const uint32_t alphaMask = (pfFlags & kDdpfAlphaPixels) ? rdU32Le(b + 104) : 0u;
        const uint32_t masks[4] = {rdU32Le(b + 92), 0, 0, alphaMask};
        if (!initMasks(rdU32Le(b + 88), masks, true)) return false;
    } else {
        err = "unsupported DDS pixel format flags";
        return false;
    }

    Image img{int(w), int(h)};
    const uint8_t* data = b + dataStart;
    const size_t avail = len - dataStart;

    if (enc.kind == DdsEncoding::Masks) {
        const size_t packed = size_t(w) * enc.bpp;
        const size_t rowPitch = (flags & kDdsdPitch) ? size_t(rdU32Le(b + 20)) : packed;
        if (rowPitch < packed || rowPitch > avail / size_t(h)) { err = "truncated DDS pixel data"; return false; }
        for (uint32_t y = 0; y < h; ++y) {
            const uint8_t* srcRow = data + size_t(y) * rowPitch;
            for (uint32_t x = 0; x < w; ++x) {
                uint32_t px = 0;
                for (size_t k = 0; k < enc.bpp; ++k) px |= uint32_t(srcRow[size_t(x) * enc.bpp + k]) << (8 * k);
                uint8_t* dst = img.at(int(x), int(y));
                if (enc.gray) {
                    const uint8_t g = enc.fields[0].get(px);
                    dst[0] = dst[1] = dst[2] = g;
                    dst[3] = enc.fields[3].present ? enc.fields[3].get(px) : 255;
                } else {
                    dst[0] = enc.fields[0].get(px);
                    dst[1] = enc.fields[1].get(px);
                    dst[2] = enc.fields[2].get(px);
                    dst[3] = enc.fields[3].present ? enc.fields[3].get(px) : 255;
                }
            }
        }
    } else {
        const size_t blockSize = (enc.kind == DdsEncoding::Bc1) ? 8 : 16;
        const size_t bxCount = (size_t(w) + 3) / 4;
        const size_t byCount = (size_t(h) + 3) / 4;
        const size_t needed = bxCount * byCount * blockSize;
        if (avail < needed) { err = "truncated DDS BC block data"; return false; }
        for (size_t by = 0; by < byCount; ++by) {
            for (size_t bx = 0; bx < bxCount; ++bx) {
                const uint8_t* blk = data + (by * bxCount + bx) * blockSize;
                BcBlock texels;
                if (enc.kind == DdsEncoding::Bc1) {
                    texels = decodeBc1Block(blk, true);
                } else if (enc.kind == DdsEncoding::Bc2) {
                    texels = decodeBc1Block(blk + 8, false);
                    auto a = decodeBc2Alpha(blk);
                    for (int t = 0; t < 16; ++t) texels[t][3] = a[t];
                } else {
                    texels = decodeBc1Block(blk + 8, false);
                    auto a = decodeBc3Alpha(blk);
                    for (int t = 0; t < 16; ++t) texels[t][3] = a[t];
                }
                for (int t = 0; t < 16; ++t) {
                    const size_t x = bx * 4 + size_t(t & 3);
                    const size_t y = by * 4 + size_t(t >> 2);
                    if (x < w && y < h) std::memcpy(img.at(int(x), int(y)), texels[t].data(), 4);
                }
            }
        }
    }
    outImg = std::move(img);
    return true;
}

static Image downsampleBox2x(const Image& src) {
    const int nw = (std::max)(1, src.w / 2);
    const int nh = (std::max)(1, src.h / 2);
    Image dst{nw, nh};
    for (int y = 0; y < nh; ++y) {
        const int sy0 = y * 2;
        const int sy1 = (std::min)(src.h - 1, sy0 + 1);
        for (int x = 0; x < nw; ++x) {
            const int sx0 = x * 2;
            const int sx1 = (std::min)(src.w - 1, sx0 + 1);
            const uint8_t* p00 = src.at(sx0, sy0);
            const uint8_t* p10 = src.at(sx1, sy0);
            const uint8_t* p01 = src.at(sx0, sy1);
            const uint8_t* p11 = src.at(sx1, sy1);
            uint8_t* out = dst.at(x, y);
            for (int c = 0; c < 4; ++c) {
                out[c] = uint8_t((uint32_t(p00[c]) + p10[c] + p01[c] + p11[c] + 2u) / 4u);
            }
        }
    }
    return dst;
}

static void writeDdsLevel(const Image& img, DdsCompression comp, bool hasAlpha, std::vector<uint8_t>& out) {
    if (comp == DdsCompression::None) {
        const size_t n = size_t(img.w) * size_t(img.h);
        const size_t start = out.size();
        out.resize(start + n * 4);
        uint8_t* dst = out.data() + start;
        for (size_t i = 0; i < n; ++i) {
            dst[i * 4 + 0] = img.px[i * 4 + 2]; // B
            dst[i * 4 + 1] = img.px[i * 4 + 1]; // G
            dst[i * 4 + 2] = img.px[i * 4 + 0]; // R
            dst[i * 4 + 3] = hasAlpha ? img.px[i * 4 + 3] : 255;
        }
        return;
    }
    const size_t bxCount = (size_t(img.w) + 3) / 4;
    const size_t byCount = (size_t(img.h) + 3) / 4;
    for (size_t by = 0; by < byCount; ++by) {
        for (size_t bx = 0; bx < bxCount; ++bx) {
            BcBlock blk{};
            uint16_t inside = 0;
            for (int t = 0; t < 16; ++t) {
                const int x = int(bx * 4 + size_t(t & 3));
                const int y = int(by * 4 + size_t(t >> 2));
                if (x < img.w && y < img.h) {
                    std::memcpy(blk[t].data(), img.at(x, y), 4);
                    inside |= uint16_t(1u << t);
                }
            }
            if (comp == DdsCompression::Bc1) {
                auto b = encodeBc1(blk, inside);
                out.insert(out.end(), b.begin(), b.end());
            } else if (comp == DdsCompression::Bc2) {
                auto b = encodeBc2(blk, inside);
                out.insert(out.end(), b.begin(), b.end());
            } else {
                auto b = encodeBc3(blk, inside);
                out.insert(out.end(), b.begin(), b.end());
            }
        }
    }
}

} // namespace

bool isDdsPath(const std::string& path) {
    if (path.size() < 4) return false;
    std::string ext = path.substr(path.size() - 4);
    for (char& c : ext) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return ext == ".dds";
}

bool importDdsBytes(const std::vector<uint8_t>& bytes, Doc& out, std::string& err) {
    Image img;
    if (!decodeDdsToImage(bytes.data(), bytes.size(), img, err)) return false;
    Doc doc;
    doc.w = img.w;
    doc.h = img.h;
    doc.dpi = 72.0f;
    Layer bg;
    bg.name = "Background";
    bg.img = std::move(img);
    doc.layers.push_back(std::move(bg));
    doc.active = 0;
    ensureLayerUids(doc);
    out = std::move(doc);
    return true;
}

bool loadDdsDoc(const std::string& path, Doc& out, std::string& err) {
    std::ifstream f(u8path(path), std::ios::binary);
    if (!f) { err = "Can't open " + path; return false; }
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), {});
    if (!importDdsBytes(bytes, out, err)) return false;
    out.path = path;
    return true;
}

bool loadDdsFlatImage(const std::string& path, Image& out, std::string& err) {
    std::ifstream f(u8path(path), std::ios::binary);
    if (!f) { err = "Can't open " + path; return false; }
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), {});
    return decodeDdsToImage(bytes.data(), bytes.size(), out, err);
}

// after PhotoCraft (crates/codecs/src/codecs/dds.rs encode)
bool exportDdsBytes(const Doc& doc, std::vector<uint8_t>& out, std::string& err, const DdsExportOptions& opts) {
    if (doc.w <= 0 || doc.h <= 0) { err = "document has empty dimensions"; return false; }
    Image comp;
    composite(doc, comp, {0, 0, doc.w, doc.h}, false);
    const size_t n = size_t(doc.w) * size_t(doc.h);
    bool hasAlpha = false;
    for (size_t i = 0; i < n; ++i) if (comp.px[i * 4 + 3] < 255) { hasAlpha = true; break; }

    uint32_t levels = 1;
    if (opts.mipmaps) {
        uint32_t s = uint32_t((std::max)(doc.w, doc.h));
        while (s > 1) { s >>= 1; ++levels; }
    }

    const bool isBlock = (opts.compression != DdsCompression::None);
    const uint32_t topPitchOrLinear = isBlock
        ? uint32_t(((size_t(doc.w) + 3) / 4) * ((size_t(doc.h) + 3) / 4) * (opts.compression == DdsCompression::Bc1 ? 8 : 16))
        : uint32_t(size_t(doc.w) * 4);

    out.assign(kDdsHeader, 0);
    std::memcpy(out.data(), "DDS ", 4);
    wrU32Le(out.data() + 4, 124);
    uint32_t flags = kDdsdCaps | kDdsdHeight | kDdsdWidth | kDdsdPixelFormat | (isBlock ? kDdsdLinearSize : kDdsdPitch);
    if (levels > 1) flags |= kDdsdMipmapCount;
    wrU32Le(out.data() + 8, flags);
    wrU32Le(out.data() + 12, uint32_t(doc.h));
    wrU32Le(out.data() + 16, uint32_t(doc.w));
    wrU32Le(out.data() + 20, topPitchOrLinear);
    wrU32Le(out.data() + 28, levels);

    // DDS_PIXELFORMAT (at offset 76, size 32)
    wrU32Le(out.data() + 76, 32);
    if (opts.compression == DdsCompression::None) {
        wrU32Le(out.data() + 80, hasAlpha ? (kDdpfRgb | kDdpfAlphaPixels) : kDdpfRgb);
        wrU32Le(out.data() + 88, 32);
        wrU32Le(out.data() + 92, 0x00FF0000u); // R
        wrU32Le(out.data() + 96, 0x0000FF00u); // G
        wrU32Le(out.data() + 100, 0x000000FFu); // B
        wrU32Le(out.data() + 104, hasAlpha ? 0xFF000000u : 0u); // A
    } else {
        wrU32Le(out.data() + 80, kDdpfFourCc);
        const char* fourcc = (opts.compression == DdsCompression::Bc1) ? "DXT1"
                           : (opts.compression == DdsCompression::Bc2) ? "DXT3" : "DXT5";
        std::memcpy(out.data() + 84, fourcc, 4);
    }

    uint32_t caps = kDdscapsTexture;
    if (levels > 1) caps |= kDdscapsComplex | kDdscapsMipmap;
    wrU32Le(out.data() + 108, caps);

    Image cur = std::move(comp);
    for (uint32_t lv = 0; lv < levels; ++lv) {
        writeDdsLevel(cur, opts.compression, hasAlpha, out);
        if (lv + 1 < levels) cur = downsampleBox2x(cur);
    }
    return true;
}

bool saveDdsDoc(const Doc& doc, const std::string& path, std::string& err, const DdsExportOptions& opts) {
    std::vector<uint8_t> bytes;
    if (!exportDdsBytes(doc, bytes, err, opts)) return false;
    std::ofstream f(u8path(path), std::ios::binary);
    if (!f) { err = "Can't write " + path; return false; }
    if (!bytes.empty()) f.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
    if (!f.good()) { err = "Can't write " + path; return false; }
    return true;
}

} // namespace Codecs
