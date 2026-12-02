// Chimera - OpenEXR (.exr) scanline & multi-layer codec (read/write, HALF/FLOAT/UINT,
// NONE/RLE/ZIPS/ZIP compression, single-part & multi-part selection, preview guard, linear <-> sRGB).
// Ported from PhotoCraft (github.com/storytold/photocraft, crates/io/src/exr_native.rs,
// crates/codecs/src/codecs/exr.rs, crates/codecs/src/exr_stream.rs, crates/codecs/src/image.rs,
// MIT OR Apache-2.0).

#include "codecs_ext.h"
#include "util.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace Codecs {

using namespace Psd;

namespace {

inline uint16_t rdU16Le(const uint8_t* p) {
    return uint16_t(uint16_t(p[0]) | (uint16_t(p[1]) << 8));
}
inline uint32_t rdU32Le(const uint8_t* p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
inline int32_t rdI32Le(const uint8_t* p) {
    return static_cast<int32_t>(rdU32Le(p));
}
inline uint64_t rdU64Le(const uint8_t* p) {
    return uint64_t(rdU32Le(p)) | (uint64_t(rdU32Le(p + 4)) << 32);
}
inline float rdF32Le(const uint8_t* p) {
    uint32_t u = rdU32Le(p);
    float f = 0.0f;
    std::memcpy(&f, &u, 4);
    return f;
}
inline void wrU16Le(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(uint8_t(v));
    out.push_back(uint8_t(v >> 8));
}
inline void wrU32Le(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(uint8_t(v));
    out.push_back(uint8_t(v >> 8));
    out.push_back(uint8_t(v >> 16));
    out.push_back(uint8_t(v >> 24));
}
inline void wrI32Le(std::vector<uint8_t>& out, int32_t v) {
    wrU32Le(out, static_cast<uint32_t>(v));
}
inline void wrU64Le(std::vector<uint8_t>& out, uint64_t v) {
    wrU32Le(out, uint32_t(v));
    wrU32Le(out, uint32_t(v >> 32));
}
inline void wrF32Le(std::vector<uint8_t>& out, float f) {
    uint32_t u = 0;
    std::memcpy(&u, &f, 4);
    wrU32Le(out, u);
}

// IEEE 754 binary16 <-> float32
static float halfToFloat(uint16_t h) {
    const uint32_t sign = uint32_t(h & 0x8000u) << 16;
    const uint32_t exp = (h >> 10) & 0x1Fu;
    const uint32_t mant = h & 0x03FFu;
    uint32_t bits = 0;
    if (exp == 0) {
        if (mant == 0) {
            bits = sign;
        } else {
            uint32_t m = mant;
            int e = -14;
            while ((m & 0x0400u) == 0) { m <<= 1; --e; }
            m &= 0x03FFu;
            bits = sign | (uint32_t(e + 127) << 23) | (m << 13);
        }
    } else if (exp == 31) {
        bits = sign | 0x7F800000u | (mant << 13);
    } else {
        bits = sign | ((exp + 112u) << 23) | (mant << 13);
    }
    float f = 0.0f;
    std::memcpy(&f, &bits, 4);
    return f;
}

static uint16_t floatToHalf(float f) {
    uint32_t bits = 0;
    std::memcpy(&bits, &f, 4);
    const uint32_t sign = (bits >> 16) & 0x8000u;
    const int32_t exp = int32_t((bits >> 23) & 0xFFu) - 127;
    const uint32_t mant = bits & 0x007FFFFFu;
    if (exp == 128) {
        // Inf or NaN
        return uint16_t(sign | 0x7C00u | (mant ? ((mant >> 13) | 1u) : 0u));
    }
    if (exp > 15) {
        return uint16_t(sign | 0x7C00u); // overflow -> Inf
    }
    if (exp < -14) {
        if (exp < -24) return uint16_t(sign); // underflow -> 0
        const uint32_t m = mant | 0x00800000u;
        const int shift = -14 - exp + 13;
        const uint32_t roundBit = 1u << (shift - 1);
        uint32_t sub = (m + roundBit) >> shift;
        return uint16_t(sign | sub);
    }
    // Normalized half with round-to-nearest-even
    uint32_t halfMant = mant >> 13;
    const uint32_t rem = mant & 0x1FFFu;
    if (rem > 0x1000u || (rem == 0x1000u && (halfMant & 1u))) {
        ++halfMant;
        if (halfMant == 0x0400u) {
            halfMant = 0;
            if (exp + 1 > 15) return uint16_t(sign | 0x7C00u);
            return uint16_t(sign | (uint32_t(exp + 16) << 10));
        }
    }
    return uint16_t(sign | (uint32_t(exp + 15) << 10) | halfMant);
}

// Linear <-> sRGB transfer (after PhotoCraft crates/io/src/exr_native.rs LinearSrgb)
static float linearToSrgb(float c) {
    if (!std::isfinite(c) || c <= 0.0f) return 0.0f;
    if (c >= 1.0f) return 1.0f;
    return c <= 0.0031308f ? (c * 12.92f) : (1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f);
}

static float srgbToLinear(float c) {
    c = std::clamp(c, 0.0f, 1.0f);
    return c <= 0.04045f ? (c / 12.92f) : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

// OpenEXR byte-plane interleave + horizontal delta predictor (used by RLE, ZIPS, ZIP).
static void exrPredictAndInterleave(const uint8_t* raw, size_t n, std::vector<uint8_t>& out) {
    out.resize(n);
    const size_t half = (n + 1) / 2;
    size_t t1 = 0, t2 = half;
    for (size_t i = 0; i < n; ++i) {
        if ((i & 1u) == 0) out[t1++] = raw[i];
        else out[t2++] = raw[i];
    }
    if (n > 1) {
        int prev = int(out[0]);
        for (size_t i = 1; i < n; ++i) {
            const int cur = int(out[i]);
            out[i] = uint8_t((cur - prev + 128 + 256) & 0xFF);
            prev = cur;
        }
    }
}

static void exrUnpredictAndUninterleave(std::vector<uint8_t>& buf) {
    const size_t n = buf.size();
    if (n == 0) return;
    for (size_t i = 1; i < n; ++i) {
        const int d = int(buf[i - 1]) + int(buf[i]) - 128;
        buf[i] = uint8_t(d & 0xFF);
    }
    std::vector<uint8_t> out(n);
    const size_t half = (n + 1) / 2;
    size_t t1 = 0, t2 = half;
    for (size_t i = 0; i < n; ++i) {
        if ((i & 1u) == 0) out[i] = buf[t1++];
        else out[i] = buf[t2++];
    }
    buf.swap(out);
}

// OpenEXR RLE encode/decode (signed count: <0 literal run of -count bytes, >=0 repeat next byte count+1 times).
static void exrRleEncode(const uint8_t* src, size_t n, std::vector<uint8_t>& out) {
    out.clear();
    out.reserve(n);
    size_t i = 0;
    while (i < n) {
        // Check for a run of >= 3 identical bytes
        size_t runEnd = i + 1;
        while (runEnd < n && runEnd - i < 128 && src[runEnd] == src[i]) ++runEnd;
        const size_t runLen = runEnd - i;
        if (runLen >= 3) {
            out.push_back(uint8_t(int8_t(runLen - 1)));
            out.push_back(src[i]);
            i = runEnd;
        } else {
            size_t litStart = i;
            ++i;
            while (i < n && i - litStart < 127) {
                if (i + 2 < n && src[i] == src[i + 1] && src[i] == src[i + 2]) break;
                ++i;
            }
            const size_t litLen = i - litStart;
            out.push_back(uint8_t(int8_t(-int(litLen))));
            out.insert(out.end(), src + litStart, src + i);
        }
    }
}

static bool exrRleDecode(const uint8_t* src, size_t srcLen, size_t expected, std::vector<uint8_t>& out) {
    out.clear();
    out.reserve(expected);
    size_t i = 0;
    while (i < srcLen && out.size() < expected) {
        const int8_t cnt = static_cast<int8_t>(src[i++]);
        if (cnt < 0) {
            const size_t n = size_t(-int(cnt));
            if (i + n > srcLen || out.size() + n > expected) return false;
            out.insert(out.end(), src + i, src + i + n);
            i += n;
        } else {
            const size_t n = size_t(cnt) + 1;
            if (i >= srcLen || out.size() + n > expected) return false;
            out.insert(out.end(), n, src[i++]);
        }
    }
    return out.size() == expected;
}

struct ExrChannel {
    std::string name;
    int32_t pixelType = 1; // 0=UINT, 1=HALF, 2=FLOAT
    uint8_t pLinear = 0;
    int32_t xSampling = 1;
    int32_t ySampling = 1;

    size_t bytesPerSample() const { return pixelType == 1 ? 2 : 4; }
};

struct ExrPartHeader {
    std::vector<ExrChannel> channels;
    uint8_t compression = 0;
    int32_t xMin = 0, yMin = 0, xMax = -1, yMax = -1;
    uint8_t lineOrder = 0;
    std::string name;
    bool tiled = false;
    bool deep = false;
    uint64_t chunkCountAttr = 0;
    bool hasChunkCountAttr = false;

    uint32_t width() const { return (xMax >= xMin) ? uint32_t(int64_t(xMax) - int64_t(xMin) + 1) : 0; }
    uint32_t height() const { return (yMax >= yMin) ? uint32_t(int64_t(yMax) - int64_t(yMin) + 1) : 0; }
    size_t linesPerBlock() const {
        if (compression == 3) return 16; // ZIP
        if (compression == 4 || compression == 6 || compression == 7 || compression == 8) return 32;
        if (compression == 5) return 16; // PXR24
        if (compression == 9) return 256;
        return 1; // NONE, RLE, ZIPS
    }
    size_t chunkCount() const {
        if (hasChunkCountAttr) return size_t(chunkCountAttr);
        const size_t h = height();
        const size_t lpb = linesPerBlock();
        return (h + lpb - 1) / lpb;
    }
    size_t bytesPerPixel() const {
        size_t s = 0;
        for (const auto& c : channels) s += c.bytesPerSample();
        return s;
    }
};

struct ColorGroup {
    std::string prefix;
    int r = -1, g = -1, b = -1, a = -1, y = -1;

    int rank() const {
        if (r >= 0 && g >= 0 && b >= 0) return a >= 0 ? 4 : 3;
        if (y >= 0) return a >= 0 ? 2 : 1;
        return 0;
    }
};

// after PhotoCraft (crates/codecs/src/image.rs exr_color_channels)
static std::vector<ColorGroup> extractColorGroups(const std::vector<ExrChannel>& channels) {
    std::map<std::string, ColorGroup> groups;
    for (size_t i = 0; i < channels.size(); ++i) {
        const std::string& nm = channels[i].name;
        std::string prefix, base;
        const size_t dot = nm.rfind('.');
        if (dot != std::string::npos && dot > 0 && dot + 1 < nm.size()) {
            prefix = nm.substr(0, dot);
            base = nm.substr(dot + 1);
        } else {
            base = nm;
        }
        if (base != "R" && base != "G" && base != "B" && base != "A" && base != "Y") continue;
        auto& grp = groups[prefix];
        grp.prefix = prefix;
        if (base == "R" && grp.r < 0) grp.r = int(i);
        else if (base == "G" && grp.g < 0) grp.g = int(i);
        else if (base == "B" && grp.b < 0) grp.b = int(i);
        else if (base == "A" && grp.a < 0) grp.a = int(i);
        else if (base == "Y" && grp.y < 0) grp.y = int(i);
    }
    std::vector<ColorGroup> out;
    for (auto& kv : groups) {
        if (kv.second.rank() > 0) out.push_back(std::move(kv.second));
    }
    return out;
}

static int bestColorRank(const ExrPartHeader& hdr) {
    int best = 0;
    for (const auto& g : extractColorGroups(hdr.channels)) best = (std::max)(best, g.rank());
    return best;
}

static bool readCString(const uint8_t* data, size_t len, size_t& pos, std::string& out) {
    const size_t start = pos;
    while (pos < len && data[pos] != 0) {
        if (pos - start > 255) return false;
        ++pos;
    }
    if (pos >= len) return false;
    out.assign(reinterpret_cast<const char*>(data + start), pos - start);
    ++pos; // consume NUL
    return true;
}

// Parse OpenEXR header(s), enforcing PhotoCraft's check_previews & attribute limits.
static bool parseExrHeaders(const uint8_t* data, size_t len, bool& isMultiPart,
                            std::vector<ExrPartHeader>& headers, size_t& afterHeadersPos, std::string& err) {
    headers.clear();
    if (len < 8 || data[0] != 0x76 || data[1] != 0x2F || data[2] != 0x31 || data[3] != 0x01) {
        err = "not an OpenEXR file";
        return false;
    }
    const uint32_t verFlags = rdU32Le(data + 4);
    const uint32_t ver = verFlags & 0xFFu;
    if (ver != 2) { err = "unsupported OpenEXR version " + std::to_string(ver); return false; }
    const bool singleTiled = (verFlags & 0x200u) != 0;
    const bool singleDeep = (verFlags & 0x800u) != 0;
    isMultiPart = (verFlags & 0x1000u) != 0;

    size_t pos = 8;
    for (;;) {
        if (isMultiPart && pos < len && data[pos] == 0) {
            ++pos;
            break;
        }
        ExrPartHeader hdr;
        hdr.tiled = singleTiled;
        hdr.deep = singleDeep;
        size_t attrCount = 0;
        for (;;) {
            std::string attrName;
            if (!readCString(data, len, pos, attrName)) { err = "truncated OpenEXR attribute name"; return false; }
            if (attrName.empty()) break;
            if (++attrCount > 4096) { err = "EXR metadata exceeds 4096 attributes"; return false; }
            std::string attrType;
            if (!readCString(data, len, pos, attrType)) { err = "truncated OpenEXR attribute type"; return false; }
            if (pos + 4 > len) { err = "truncated OpenEXR attribute size"; return false; }
            const int32_t sz = rdI32Le(data + pos);
            pos += 4;
            if (sz < 0 || size_t(sz) > len - pos) { err = "OpenEXR attribute size out of bounds"; return false; }
            const uint8_t* vp = data + pos;
            const size_t vsz = size_t(sz);

            // PhotoCraft check_previews guard
            if (attrType == "preview") {
                if (vsz < 8) { err = "OpenEXR preview attribute truncated"; return false; }
                const uint64_t pw = rdU32Le(vp);
                const uint64_t ph = rdU32Le(vp + 4);
                if (pw * ph * 4ull > vsz - 8) {
                    err = "OpenEXR preview attribute declares more pixels than it holds";
                    return false;
                }
            } else if (attrName == "channels" && attrType == "chlist") {
                size_t cp = 0;
                while (cp < vsz) {
                    std::string chName;
                    if (!readCString(vp, vsz, cp, chName)) { err = "malformed EXR chlist"; return false; }
                    if (chName.empty()) break;
                    if (cp + 16 > vsz) { err = "truncated EXR channel descriptor"; return false; }
                    ExrChannel ch;
                    ch.name = std::move(chName);
                    ch.pixelType = rdI32Le(vp + cp);
                    ch.pLinear = vp[cp + 4];
                    ch.xSampling = rdI32Le(vp + cp + 8);
                    ch.ySampling = rdI32Le(vp + cp + 12);
                    cp += 16;
                    if (ch.pixelType < 0 || ch.pixelType > 2) { err = "unsupported EXR pixel type"; return false; }
                    hdr.channels.push_back(std::move(ch));
                }
            } else if (attrName == "compression" && vsz >= 1) {
                hdr.compression = vp[0];
            } else if (attrName == "dataWindow" && vsz >= 16) {
                hdr.xMin = rdI32Le(vp + 0);
                hdr.yMin = rdI32Le(vp + 4);
                hdr.xMax = rdI32Le(vp + 8);
                hdr.yMax = rdI32Le(vp + 12);
            } else if (attrName == "lineOrder" && vsz >= 1) {
                hdr.lineOrder = vp[0];
            } else if (attrName == "name" && attrType == "string") {
                hdr.name.assign(reinterpret_cast<const char*>(vp), vsz);
            } else if (attrName == "type" && attrType == "string") {
                std::string t(reinterpret_cast<const char*>(vp), vsz);
                hdr.tiled = (t == "tiledimage" || t == "deeptile");
                hdr.deep = (t == "deepscanline" || t == "deeptile");
            } else if (attrName == "chunkCount" && vsz >= 4) {
                hdr.chunkCountAttr = uint64_t(rdU32Le(vp));
                hdr.hasChunkCountAttr = true;
            }

            pos += vsz;
        }
        headers.push_back(std::move(hdr));
        if (!isMultiPart) break;
        if (headers.size() > 1024) { err = "too many OpenEXR parts"; return false; }
    }
    if (headers.empty()) { err = "OpenEXR has no header"; return false; }
    afterHeadersPos = pos;
    return true;
}

static bool decodeExrPartToChannels(const uint8_t* data, size_t len, bool isMultiPart,
                                    const std::vector<ExrPartHeader>& headers, size_t partIdx,
                                    size_t afterHeadersPos, std::vector<std::vector<float>>& chData, std::string& err) {
    const ExrPartHeader& hdr = headers[partIdx];
    if (hdr.deep) { err = "deep OpenEXR parts are not supported"; return false; }
    if (hdr.tiled) { err = "tiled OpenEXR parts are not supported"; return false; }
    const uint32_t w = hdr.width();
    const uint32_t h = hdr.height();
    if (w == 0 || h == 0 || w > 262144 || h > 262144) { err = "invalid OpenEXR dimensions"; return false; }
    if (hdr.channels.empty() || hdr.channels.size() > 128) { err = "invalid OpenEXR channel count"; return false; }
    for (const auto& c : hdr.channels) {
        if (c.xSampling != 1 || c.ySampling != 1) { err = "subsampled OpenEXR channels are not supported"; return false; }
    }
    if (hdr.compression > 3) {
        err = "unsupported OpenEXR compression " + std::to_string(hdr.compression) + " (supports NONE, RLE, ZIPS, ZIP)";
        return false;
    }

    const uint64_t nPix = uint64_t(w) * uint64_t(h);
    if (nPix * uint64_t(hdr.channels.size()) * 4ull > MAX_DECODED_BYTES) {
        err = "OpenEXR image exceeds memory limit";
        return false;
    }

    // Locate offset table for partIdx
    size_t tableOff = afterHeadersPos;
    for (size_t i = 0; i < partIdx; ++i) {
        const size_t cnt = headers[i].chunkCount();
        if (cnt > (len - tableOff) / 8) { err = "OpenEXR offset table truncated"; return false; }
        tableOff += cnt * 8;
    }
    const size_t chunks = hdr.chunkCount();
    if (chunks > (len - tableOff) / 8) { err = "OpenEXR offset table truncated"; return false; }

    chData.assign(hdr.channels.size(), std::vector<float>(size_t(nPix), 0.0f));
    const size_t lpb = hdr.linesPerBlock();
    const size_t bpp = hdr.bytesPerPixel();

    for (size_t ci = 0; ci < chunks; ++ci) {
        const uint64_t off = rdU64Le(data + tableOff + ci * 8);
        const size_t hdrSize = isMultiPart ? 12 : 8;
        if (off > len || hdrSize > len - off) { err = "OpenEXR chunk offset out of bounds"; return false; }
        const uint8_t* cp = data + off;
        if (isMultiPart) {
            const uint32_t pnum = rdU32Le(cp);
            if (pnum != partIdx) { err = "OpenEXR chunk part mismatch"; return false; }
            cp += 4;
        }
        const int32_t chunkY = rdI32Le(cp);
        const int32_t packedSize = rdI32Le(cp + 4);
        if (packedSize < 0 || uint64_t(packedSize) > len - off - hdrSize) {
            err = "OpenEXR chunk length out of bounds";
            return false;
        }
        const int64_t row0 = int64_t(chunkY) - int64_t(hdr.yMin);
        if (row0 < 0 || row0 >= int64_t(h)) { err = "OpenEXR chunk y out of range"; return false; }
        const size_t rows = (std::min)(lpb, size_t(int64_t(h) - row0));
        const size_t rawSize = rows * size_t(w) * bpp;
        const uint8_t* packed = cp + 8;

        std::vector<uint8_t> block;
        if (hdr.compression == 0 || size_t(packedSize) == rawSize) {
            if (size_t(packedSize) != rawSize) { err = "OpenEXR raw block size mismatch"; return false; }
            block.assign(packed, packed + rawSize);
        } else if (hdr.compression == 1) {
            if (!exrRleDecode(packed, size_t(packedSize), rawSize, block)) { err = "OpenEXR RLE decode failed"; return false; }
            exrUnpredictAndUninterleave(block);
        } else {
            // ZIPS (2) or ZIP (3)
            if (Error ze = zipDecompress(packed, size_t(packedSize), rawSize, block)) {
                err = "OpenEXR ZIP decode failed: " + ze.message;
                return false;
            }
            exrUnpredictAndUninterleave(block);
        }

        // Unpack scanline-major, channel-planar (alphabetical) samples
        size_t bp = 0;
        for (size_t r = 0; r < rows; ++r) {
            const size_t dstRow = (size_t(row0) + r) * size_t(w);
            for (size_t c = 0; c < hdr.channels.size(); ++c) {
                const int32_t pt = hdr.channels[c].pixelType;
                float* dst = chData[c].data() + dstRow;
                if (pt == 1) { // HALF
                    for (uint32_t x = 0; x < w; ++x) {
                        dst[x] = halfToFloat(rdU16Le(block.data() + bp));
                        bp += 2;
                    }
                } else if (pt == 2) { // FLOAT
                    for (uint32_t x = 0; x < w; ++x) {
                        dst[x] = rdF32Le(block.data() + bp);
                        bp += 4;
                    }
                } else { // UINT
                    for (uint32_t x = 0; x < w; ++x) {
                        dst[x] = float(rdU32Le(block.data() + bp));
                        bp += 4;
                    }
                }
            }
        }
    }
    return true;
}

static Image colorGroupToImage(const ColorGroup& grp, const std::vector<std::vector<float>>& chData, uint32_t w, uint32_t h) {
    Image img{int(w), int(h)};
    const size_t n = size_t(w) * size_t(h);
    const bool isRgb = (grp.r >= 0 && grp.g >= 0 && grp.b >= 0);
    for (size_t i = 0; i < n; ++i) {
        float rf = 0, gf = 0, bf = 0, af = 1.0f;
        if (isRgb) {
            rf = chData[size_t(grp.r)][i];
            gf = chData[size_t(grp.g)][i];
            bf = chData[size_t(grp.b)][i];
        } else if (grp.y >= 0) {
            rf = gf = bf = chData[size_t(grp.y)][i];
        }
        if (grp.a >= 0) af = std::clamp(chData[size_t(grp.a)][i], 0.0f, 1.0f);
        img.px[i * 4 + 0] = to8(linearToSrgb(rf));
        img.px[i * 4 + 1] = to8(linearToSrgb(gf));
        img.px[i * 4 + 2] = to8(linearToSrgb(bf));
        img.px[i * 4 + 3] = to8(af);
    }
    return img;
}

} // namespace

bool isExrPath(const std::string& path) {
    if (path.size() < 4) return false;
    std::string ext = path.substr(path.size() - 4);
    for (char& c : ext) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return ext == ".exr";
}

// after PhotoCraft (crates/io/src/exr_native.rs & crates/codecs/src/codecs/exr.rs)
bool importExrBytes(const std::vector<uint8_t>& bytes, Doc& out, std::string& err, std::vector<std::string>* warnings) {
    bool isMultiPart = false;
    std::vector<ExrPartHeader> headers;
    size_t afterHeaders = 0;
    if (!parseExrHeaders(bytes.data(), bytes.size(), isMultiPart, headers, afterHeaders, err)) return false;

    // Pick highest color-rank part (earliest wins, matching PhotoCraft codecs/exr.rs pick_part)
    size_t pick = 0;
    int bestRank = bestColorRank(headers[0]);
    for (size_t i = 1; i < headers.size(); ++i) {
        const int r = bestColorRank(headers[i]);
        if (r > bestRank) { bestRank = r; pick = i; }
    }
    if (bestRank == 0) { err = "OpenEXR has no R/G/B or Y channels"; return false; }
    if (headers.size() > 1 && warnings) {
        warnings->push_back("OpenEXR has " + std::to_string(headers.size()) + " parts; opened primary colour part");
    }

    std::vector<std::vector<float>> chData;
    if (!decodeExrPartToChannels(bytes.data(), bytes.size(), isMultiPart, headers, pick, afterHeaders, chData, err)) return false;

    const ExrPartHeader& hdr = headers[pick];
    const uint32_t w = hdr.width();
    const uint32_t h = hdr.height();
    auto groups = extractColorGroups(hdr.channels);

    Doc doc;
    doc.w = int(w);
    doc.h = int(h);
    doc.dpi = 72.0f;
    for (const auto& grp : groups) {
        Layer l;
        l.name = grp.prefix.empty() ? "Background" : grp.prefix;
        l.img = colorGroupToImage(grp, chData, w, h);
        doc.layers.push_back(std::move(l));
    }
    doc.active = int(doc.layers.size()) - 1;
    ensureLayerUids(doc);
    out = std::move(doc);
    return true;
}

bool loadExrDoc(const std::string& path, Doc& out, std::string& err, std::vector<std::string>* warnings) {
    std::ifstream f(u8path(path), std::ios::binary);
    if (!f) { err = "Can't open " + path; return false; }
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), {});
    if (!importExrBytes(bytes, out, err, warnings)) return false;
    out.path = path;
    return true;
}

bool loadExrFlatImage(const std::string& path, Image& out, std::string& err) {
    Doc d;
    if (!loadExrDoc(path, d, err)) return false;
    composite(d, out, {0, 0, d.w, d.h}, false);
    return true;
}

// after PhotoCraft (crates/codecs/src/codecs/exr.rs encode)
bool exportExrBytes(const Doc& doc, std::vector<uint8_t>& out, std::string& err, const ExrExportOptions& opts) {
    if (doc.w <= 0 || doc.h <= 0) { err = "document has empty dimensions"; return false; }
    Image comp;
    composite(doc, comp, {0, 0, doc.w, doc.h}, false);

    const uint32_t w = uint32_t(doc.w);
    const uint32_t h = uint32_t(doc.h);
    const size_t n = size_t(w) * size_t(h);
    bool hasAlpha = false;
    for (size_t i = 0; i < n; ++i) {
        if (comp.px[i * 4 + 3] < 255) { hasAlpha = true; break; }
    }

    // OpenEXR channels MUST be listed in strict alphabetical order: A, B, G, R (or B, G, R).
    std::vector<std::pair<const char*, int>> chOrder;
    if (hasAlpha) chOrder.push_back({"A", 3});
    chOrder.push_back({"B", 2});
    chOrder.push_back({"G", 1});
    chOrder.push_back({"R", 0});

    const int32_t ptype = opts.useHalf ? 1 : 2;
    const size_t bps = opts.useHalf ? 2 : 4;
    const size_t lpb = (opts.compression == ExrCompression::Zip) ? 16 : 1;
    const size_t numChunks = (h + lpb - 1) / lpb;

    out.clear();
    // Magic + Version 2 single-part scanline
    out.push_back(0x76); out.push_back(0x2F); out.push_back(0x31); out.push_back(0x01);
    wrU32Le(out, 2);

    auto writeAttr = [&](const char* name, const char* type, const std::vector<uint8_t>& val) {
        out.insert(out.end(), name, name + std::strlen(name) + 1);
        out.insert(out.end(), type, type + std::strlen(type) + 1);
        wrI32Le(out, int32_t(val.size()));
        out.insert(out.end(), val.begin(), val.end());
    };

    // channels
    {
        std::vector<uint8_t> chlist;
        for (const auto& ch : chOrder) {
            chlist.insert(chlist.end(), ch.first, ch.first + std::strlen(ch.first) + 1);
            wrI32Le(chlist, ptype);
            chlist.push_back(0); // pLinear
            chlist.push_back(0); chlist.push_back(0); chlist.push_back(0);
            wrI32Le(chlist, 1); // xSampling
            wrI32Le(chlist, 1); // ySampling
        }
        chlist.push_back(0);
        writeAttr("channels", "chlist", chlist);
    }
    // compression
    writeAttr("compression", "compression", {uint8_t(opts.compression)});
    // dataWindow & displayWindow (inclusive box2i)
    {
        std::vector<uint8_t> box;
        wrI32Le(box, 0); wrI32Le(box, 0); wrI32Le(box, int32_t(w - 1)); wrI32Le(box, int32_t(h - 1));
        writeAttr("dataWindow", "box2i", box);
        writeAttr("displayWindow", "box2i", box);
    }
    // lineOrder (INCREASING_Y = 0)
    writeAttr("lineOrder", "lineOrder", {0});
    // pixelAspectRatio = 1.0
    { std::vector<uint8_t> v; wrF32Le(v, 1.0f); writeAttr("pixelAspectRatio", "float", v); }
    // screenWindowCenter = (0, 0)
    { std::vector<uint8_t> v; wrF32Le(v, 0.0f); wrF32Le(v, 0.0f); writeAttr("screenWindowCenter", "v2f", v); }
    // screenWindowWidth = 1.0
    { std::vector<uint8_t> v; wrF32Le(v, 1.0f); writeAttr("screenWindowWidth", "float", v); }
    // End of header
    out.push_back(0);

    // Reserve offset table
    const size_t tablePos = out.size();
    out.insert(out.end(), numChunks * 8, 0);

    // Write scanline chunks
    std::vector<uint8_t> rawBlock, predBuf, packedBuf;
    for (size_t ci = 0; ci < numChunks; ++ci) {
        const uint32_t y0 = uint32_t(ci * lpb);
        const uint32_t rows = (std::min)(uint32_t(lpb), h - y0);
        const uint64_t chunkOff = uint64_t(out.size());
        std::vector<uint8_t> offB; wrU64Le(offB, chunkOff);
        std::memcpy(out.data() + tablePos + ci * 8, offB.data(), 8);

        rawBlock.clear();
        rawBlock.reserve(size_t(rows) * size_t(w) * chOrder.size() * bps);
        for (uint32_t r = 0; r < rows; ++r) {
            const uint8_t* srcRow = comp.at(0, int(y0 + r));
            for (const auto& ch : chOrder) {
                const int idx = ch.second;
                const bool isAlpha = (idx == 3);
                for (uint32_t x = 0; x < w; ++x) {
                    const float norm = float(srcRow[x * 4 + idx]) / 255.0f;
                    const float lin = isAlpha ? norm : srgbToLinear(norm);
                    if (opts.useHalf) wrU16Le(rawBlock, floatToHalf(lin));
                    else wrF32Le(rawBlock, lin);
                }
            }
        }

        const uint8_t* payload = rawBlock.data();
        size_t payloadLen = rawBlock.size();
        if (opts.compression == ExrCompression::Rle) {
            exrPredictAndInterleave(rawBlock.data(), rawBlock.size(), predBuf);
            exrRleEncode(predBuf.data(), predBuf.size(), packedBuf);
            if (packedBuf.size() < rawBlock.size()) { payload = packedBuf.data(); payloadLen = packedBuf.size(); }
        } else if (opts.compression == ExrCompression::Zips || opts.compression == ExrCompression::Zip) {
            exrPredictAndInterleave(rawBlock.data(), rawBlock.size(), predBuf);
            packedBuf = zipCompress(predBuf.data(), predBuf.size());
            if (packedBuf.size() < rawBlock.size()) { payload = packedBuf.data(); payloadLen = packedBuf.size(); }
        }

        wrI32Le(out, int32_t(y0));
        wrI32Le(out, int32_t(payloadLen));
        out.insert(out.end(), payload, payload + payloadLen);
    }
    return true;
}

bool saveExrDoc(const Doc& doc, const std::string& path, std::string& err, const ExrExportOptions& opts) {
    std::vector<uint8_t> bytes;
    if (!exportExrBytes(doc, bytes, err, opts)) return false;
    std::ofstream f(u8path(path), std::ios::binary);
    if (!f) { err = "Can't write " + path; return false; }
    if (!bytes.empty()) f.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
    if (!f.good()) { err = "Can't write " + path; return false; }
    return true;
}

} // namespace Codecs
