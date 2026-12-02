// Chimera - Radiance HDR (.hdr / .rgbe) codec (read/write, RGBE & XYZE, uncompressed, old RLE,
// new adaptive scanline RLE, EXPOSURE header, orientation flipping, linear <-> sRGB).
// Ported from PhotoCraft (github.com/storytold/photocraft, crates/codecs/src/codecs/via_image.rs, MIT OR Apache-2.0)
// and the Greg Ward Radiance RGBE specification.

#include "codecs_ext.h"
#include "util.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace Codecs {

namespace {

static float linearToSrgb(float c) {
    if (!std::isfinite(c) || c <= 0.0f) return 0.0f;
    if (c >= 1.0f) return 1.0f;
    return c <= 0.0031308f ? (c * 12.92f) : (1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f);
}

static float srgbToLinear(float c) {
    c = std::clamp(c, 0.0f, 1.0f);
    return c <= 0.04045f ? (c / 12.92f) : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

static void rgbeToFloat(const uint8_t rgbe[4], float out[3]) {
    if (rgbe[3] == 0) {
        out[0] = out[1] = out[2] = 0.0f;
        return;
    }
    const float f = std::ldexp(1.0f, int(rgbe[3]) - (128 + 8));
    out[0] = float(rgbe[0]) * f;
    out[1] = float(rgbe[1]) * f;
    out[2] = float(rgbe[2]) * f;
}

static void floatToRgbe(float r, float g, float b, uint8_t out[4]) {
    r = (std::max)(0.0f, r);
    g = (std::max)(0.0f, g);
    b = (std::max)(0.0f, b);
    const float m = (std::max)(r, (std::max)(g, b));
    if (m < 1e-32f || !std::isfinite(m)) {
        out[0] = out[1] = out[2] = out[3] = 0;
        return;
    }
    int e = 0;
    const float scale = std::frexp(m, &e) * 256.0f / m;
    out[0] = uint8_t(std::clamp(int(std::round(r * scale)), 0, 255));
    out[1] = uint8_t(std::clamp(int(std::round(g * scale)), 0, 255));
    out[2] = uint8_t(std::clamp(int(std::round(b * scale)), 0, 255));
    out[3] = uint8_t(std::clamp(e + 128, 0, 255));
}

// CIE XYZ (D65) -> linear sRGB
static void xyzeToLinearRgb(const float xyz[3], float rgb[3]) {
    rgb[0] =  3.2404542f * xyz[0] - 1.5371385f * xyz[1] - 0.4985314f * xyz[2];
    rgb[1] = -0.9692660f * xyz[0] + 1.8760108f * xyz[1] + 0.0415560f * xyz[2];
    rgb[2] =  0.0556434f * xyz[0] - 0.2040259f * xyz[1] + 1.0572252f * xyz[2];
}

// Read one line (terminated by '\n', stripping optional '\r')
static bool readLine(const uint8_t* data, size_t len, size_t& pos, std::string& line) {
    if (pos >= len) return false;
    const size_t start = pos;
    while (pos < len && data[pos] != '\n') {
        if (pos - start > 4096) return false;
        ++pos;
    }
    if (pos >= len) return false;
    size_t end = pos;
    if (end > start && data[end - 1] == '\r') --end;
    line.assign(reinterpret_cast<const char*>(data + start), end - start);
    ++pos; // consume '\n'
    return true;
}

static bool decodeHdrScanline(const uint8_t* data, size_t len, size_t& pos, uint32_t w, std::vector<uint8_t>& rowRgbe) {
    rowRgbe.resize(size_t(w) * 4);
    if (w < 8 || w > 0x7FFF) {
        // Too narrow/wide for new-style adaptive RLE: decode uncompressed / old-style RLE
        if (pos + size_t(w) * 4 > len) return false;
        std::memcpy(rowRgbe.data(), data + pos, size_t(w) * 4);
        pos += size_t(w) * 4;
        return true;
    }
    if (pos + 4 > len) return false;
    const uint8_t h0 = data[pos], h1 = data[pos + 1], h2 = data[pos + 2], h3 = data[pos + 3];
    const uint32_t rleW = (uint32_t(h2) << 8) | uint32_t(h3);
    if (h0 == 2 && h1 == 2 && (h2 & 0x80u) == 0 && rleW == w) {
        // New-style adaptive scanline RLE (4 component planes)
        pos += 4;
        for (int comp = 0; comp < 4; ++comp) {
            uint32_t x = 0;
            while (x < w) {
                if (pos >= len) return false;
                const uint8_t code = data[pos++];
                if (code > 128) {
                    const uint32_t run = uint32_t(code - 128);
                    if (pos >= len || x + run > w) return false;
                    const uint8_t val = data[pos++];
                    for (uint32_t k = 0; k < run; ++k) rowRgbe[size_t(x++) * 4 + size_t(comp)] = val;
                } else {
                    const uint32_t run = uint32_t(code);
                    if (run == 0 || pos + run > len || x + run > w) return false;
                    for (uint32_t k = 0; k < run; ++k) rowRgbe[size_t(x++) * 4 + size_t(comp)] = data[pos++];
                }
            }
        }
        return true;
    }

    // Uncompressed or old-style RLE (0x01, 0x01, 0x01, count)
    uint32_t x = 0;
    int rshift = 0;
    while (x < w) {
        if (pos + 4 > len) return false;
        const uint8_t r = data[pos++], g = data[pos++], b = data[pos++], e = data[pos++];
        if (r == 1 && g == 1 && b == 1) {
            if (x == 0 || rshift > 24) return false;
            const uint32_t count = uint32_t(e) << rshift;
            if (count > w - x) return false;
            const uint8_t prev[4] = {
                rowRgbe[(size_t(x) - 1) * 4 + 0], rowRgbe[(size_t(x) - 1) * 4 + 1],
                rowRgbe[(size_t(x) - 1) * 4 + 2], rowRgbe[(size_t(x) - 1) * 4 + 3]
            };
            for (uint32_t k = 0; k < count; ++k) {
                std::memcpy(&rowRgbe[size_t(x++) * 4], prev, 4);
            }
            rshift += 8;
        } else {
            rowRgbe[size_t(x) * 4 + 0] = r;
            rowRgbe[size_t(x) * 4 + 1] = g;
            rowRgbe[size_t(x) * 4 + 2] = b;
            rowRgbe[size_t(x) * 4 + 3] = e;
            ++x;
            rshift = 0;
        }
    }
    return true;
}

static void encodeHdrRleChannel(const uint8_t* plane, size_t n, std::vector<uint8_t>& out) {
    size_t i = 0;
    while (i < n) {
        size_t runEnd = i + 1;
        while (runEnd < n && runEnd - i < 127 && plane[runEnd] == plane[i]) ++runEnd;
        const size_t runLen = runEnd - i;
        if (runLen >= 4) {
            out.push_back(uint8_t(128 + runLen));
            out.push_back(plane[i]);
            i = runEnd;
        } else {
            const size_t litStart = i;
            ++i;
            while (i < n && i - litStart < 128) {
                if (i + 3 < n && plane[i] == plane[i + 1] && plane[i] == plane[i + 2] && plane[i] == plane[i + 3]) break;
                ++i;
            }
            const size_t litLen = i - litStart;
            out.push_back(uint8_t(litLen));
            out.insert(out.end(), plane + litStart, plane + i);
        }
    }
}

static bool decodeHdrToImage(const uint8_t* data, size_t len, Image& outImg, std::string& err) {
    size_t pos = 0;
    std::string magic;
    if (!readLine(data, len, pos, magic)) { err = "not a Radiance HDR file"; return false; }
    if (magic.rfind("#?RADIANCE", 0) != 0 && magic.rfind("#?RGBE", 0) != 0) {
        err = "not a Radiance HDR file (missing #?RADIANCE or #?RGBE)";
        return false;
    }

    bool isXyze = false;
    bool hasFormat = false;
    double exposure = 1.0;
    std::string line;
    int headerLines = 0;
    while (readLine(data, len, pos, line)) {
        if (++headerLines > 2048) { err = "Radiance HDR header too long"; return false; }
        if (line.empty()) break; // blank line ends header
        if (line.rfind("FORMAT=", 0) == 0) {
            std::string fmt = line.substr(7);
            if (fmt == "32-bit_rle_rgbe") { isXyze = false; hasFormat = true; }
            else if (fmt == "32-bit_rle_xyze") { isXyze = true; hasFormat = true; }
            else { err = "unsupported Radiance HDR format: " + fmt; return false; }
        } else if (line.rfind("EXPOSURE=", 0) == 0) {
            const double v = std::atof(line.c_str() + 9);
            if (std::isfinite(v) && v > 0.0) exposure *= v;
        }
    }
    (void)hasFormat;

    // Resolution string: e.g. "-Y 512 +X 1024"
    if (!readLine(data, len, pos, line)) { err = "missing Radiance HDR resolution line"; return false; }
    char ySign = '-', xSign = '+';
    unsigned int h = 0, w = 0;
    if (std::sscanf(line.c_str(), "%cY %u %cX %u", &ySign, &h, &xSign, &w) != 4 ||
        (ySign != '-' && ySign != '+') || (xSign != '-' && xSign != '+')) {
        err = "unsupported Radiance HDR resolution string";
        return false;
    }
    if (w == 0 || h == 0 || w > 262144 || h > 262144 || uint64_t(w) * uint64_t(h) * 4ull > Psd::MAX_DECODED_BYTES) {
        err = "invalid Radiance HDR dimensions";
        return false;
    }

    const bool flipY = (ySign == '+');
    const bool flipX = (xSign == '-');
    const float invExp = float(1.0 / exposure);

    Image img{int(w), int(h)};
    std::vector<uint8_t> rowRgbe;
    for (uint32_t y = 0; y < h; ++y) {
        if (!decodeHdrScanline(data, len, pos, w, rowRgbe)) {
            err = "Radiance HDR scanline decode failed at row " + std::to_string(y);
            return false;
        }
        const uint32_t dstY = flipY ? (h - 1 - y) : y;
        for (uint32_t x = 0; x < w; ++x) {
            const uint32_t dstX = flipX ? (w - 1 - x) : x;
            float v[3];
            rgbeToFloat(&rowRgbe[size_t(x) * 4], v);
            v[0] *= invExp; v[1] *= invExp; v[2] *= invExp;
            float rgb[3];
            if (isXyze) xyzeToLinearRgb(v, rgb);
            else { rgb[0] = v[0]; rgb[1] = v[1]; rgb[2] = v[2]; }
            uint8_t* p = img.at(int(dstX), int(dstY));
            p[0] = to8(linearToSrgb(rgb[0]));
            p[1] = to8(linearToSrgb(rgb[1]));
            p[2] = to8(linearToSrgb(rgb[2]));
            p[3] = 255;
        }
    }
    outImg = std::move(img);
    return true;
}

} // namespace

bool isHdrPath(const std::string& path) {
    if (path.size() >= 4) {
        std::string e4 = path.substr(path.size() - 4);
        for (char& c : e4) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
        if (e4 == ".hdr") return true;
    }
    if (path.size() >= 5) {
        std::string e5 = path.substr(path.size() - 5);
        for (char& c : e5) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
        if (e5 == ".rgbe") return true;
    }
    return false;
}

bool importHdrBytes(const std::vector<uint8_t>& bytes, Doc& out, std::string& err) {
    Image img;
    if (!decodeHdrToImage(bytes.data(), bytes.size(), img, err)) return false;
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

bool loadHdrDoc(const std::string& path, Doc& out, std::string& err) {
    std::ifstream f(u8path(path), std::ios::binary);
    if (!f) { err = "Can't open " + path; return false; }
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), {});
    if (!importHdrBytes(bytes, out, err)) return false;
    out.path = path;
    return true;
}

bool loadHdrFlatImage(const std::string& path, Image& out, std::string& err) {
    std::ifstream f(u8path(path), std::ios::binary);
    if (!f) { err = "Can't open " + path; return false; }
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), {});
    return decodeHdrToImage(bytes.data(), bytes.size(), out, err);
}

bool exportHdrBytes(const Doc& doc, std::vector<uint8_t>& out, std::string& err) {
    if (doc.w <= 0 || doc.h <= 0) { err = "document has empty dimensions"; return false; }
    Image comp;
    composite(doc, comp, {0, 0, doc.w, doc.h}, false);

    out.clear();
    char hdrBuf[128];
    const int nHdr = std::snprintf(hdrBuf, sizeof(hdrBuf),
                                   "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y %d +X %d\n", doc.h, doc.w);
    out.insert(out.end(), hdrBuf, hdrBuf + nHdr);

    const bool useRle = (doc.w >= 8 && doc.w <= 0x7FFF);
    std::vector<uint8_t> planes[4];
    if (useRle) {
        for (int c = 0; c < 4; ++c) planes[c].resize(size_t(doc.w));
    }

    for (int y = 0; y < doc.h; ++y) {
        if (useRle) {
            for (int x = 0; x < doc.w; ++x) {
                const uint8_t* p = comp.at(x, y);
                const float a = float(p[3]) / 255.0f;
                const float r = srgbToLinear(float(p[0]) / 255.0f) * a;
                const float g = srgbToLinear(float(p[1]) / 255.0f) * a;
                const float b = srgbToLinear(float(p[2]) / 255.0f) * a;
                uint8_t rgbe[4];
                floatToRgbe(r, g, b, rgbe);
                for (int c = 0; c < 4; ++c) planes[c][size_t(x)] = rgbe[c];
            }
            out.push_back(2);
            out.push_back(2);
            out.push_back(uint8_t((doc.w >> 8) & 0xFF));
            out.push_back(uint8_t(doc.w & 0xFF));
            for (int c = 0; c < 4; ++c) encodeHdrRleChannel(planes[c].data(), size_t(doc.w), out);
        } else {
            for (int x = 0; x < doc.w; ++x) {
                const uint8_t* p = comp.at(x, y);
                const float a = float(p[3]) / 255.0f;
                uint8_t rgbe[4];
                floatToRgbe(srgbToLinear(float(p[0]) / 255.0f) * a,
                            srgbToLinear(float(p[1]) / 255.0f) * a,
                            srgbToLinear(float(p[2]) / 255.0f) * a, rgbe);
                out.insert(out.end(), rgbe, rgbe + 4);
            }
        }
    }
    return true;
}

bool saveHdrDoc(const Doc& doc, const std::string& path, std::string& err) {
    std::vector<uint8_t> bytes;
    if (!exportHdrBytes(doc, bytes, err)) return false;
    std::ofstream f(u8path(path), std::ios::binary);
    if (!f) { err = "Can't write " + path; return false; }
    if (!bytes.empty()) f.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
    if (!f.good()) { err = "Can't write " + path; return false; }
    return true;
}

} // namespace Codecs
