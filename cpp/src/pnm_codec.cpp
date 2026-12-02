// Chimera - Netpbm codec: P1-P6 (PBM/PGM/PPM ASCII & binary), P7 (PAM incl. RGB_ALPHA & CMYK),
// and PFM (PF/Pf float).
// Ported from PhotoCraft (github.com/storytold/photocraft, crates/codecs/src/codecs/pnm.rs, MIT OR Apache-2.0).

#include "codecs_ext.h"
#include "util.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace Codecs {

namespace {

static std::string lowerExt(const std::string& path) {
    const size_t dot = path.rfind('.');
    if (dot == std::string::npos) return {};
    std::string e = path.substr(dot);
    for (char& c : e) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return e;
}

struct PnmReader {
    const uint8_t* b = nullptr;
    size_t n = 0;
    size_t pos = 0;

    static bool isWs(uint8_t c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f'; }

    void skipWsAndComments() {
        while (pos < n) {
            if (b[pos] == '#') {
                while (pos < n && b[pos] != '\n' && b[pos] != '\r') ++pos;
            } else if (isWs(b[pos])) {
                ++pos;
            } else {
                break;
            }
        }
    }

    bool token(std::string& out) {
        skipWsAndComments();
        const size_t start = pos;
        while (pos < n && !isWs(b[pos]) && b[pos] != '#') ++pos;
        if (pos == start) return false;
        out.assign(reinterpret_cast<const char*>(b + start), pos - start);
        return true;
    }

    bool uintVal(uint32_t& out) {
        std::string t;
        if (!token(t) || t.empty()) return false;
        uint64_t v = 0;
        for (char c : t) {
            if (c < '0' || c > '9') return false;
            v = v * 10 + uint64_t(c - '0');
            if (v > 0xFFFFFFFFull) return false;
        }
        out = uint32_t(v);
        return true;
    }

    bool singleWs() {
        if (pos >= n || !isWs(b[pos])) return false;
        ++pos;
        return true;
    }

    // after PhotoCraft (crates/codecs/src/codecs/pnm.rs Reader::pam_endhdr)
    bool pamEndHdr() {
        while (pos < n) {
            const uint8_t c = b[pos++];
            if (c == '\n') return true;
            if (!isWs(c)) return false;
        }
        return false;
    }

    size_t remaining() const { return pos < n ? (n - pos) : 0; }
    const uint8_t* rest() const { return b + (std::min)(pos, n); }
};

inline uint8_t scaleSampleToU8(uint32_t v, uint32_t maxval) {
    if (maxval == 255) return uint8_t(v);
    return uint8_t((uint64_t(v) * 255u + maxval / 2u) / maxval);
}

static bool readBinaryU8(const uint8_t* data, size_t avail, size_t count, uint32_t maxval, std::vector<uint8_t>& out, std::string& err) {
    if (maxval == 0 || maxval > 65535) { err = "invalid PNM maxval"; return false; }
    out.resize(count);
    if (maxval < 256) {
        if (avail < count) { err = "truncated PNM raster"; return false; }
        for (size_t i = 0; i < count; ++i) {
            if (data[i] > maxval) { err = "PNM sample exceeds maxval"; return false; }
            out[i] = scaleSampleToU8(data[i], maxval);
        }
    } else {
        if (avail / 2 < count) { err = "truncated 16-bit PNM raster"; return false; }
        for (size_t i = 0; i < count; ++i) {
            const uint32_t v = (uint32_t(data[i * 2]) << 8) | uint32_t(data[i * 2 + 1]);
            if (v > maxval) { err = "PNM sample exceeds maxval"; return false; }
            out[i] = scaleSampleToU8(v, maxval);
        }
    }
    return true;
}

static bool decodePnmToImage(const uint8_t* data, size_t len, Image& outImg, std::string& err) {
    if (len < 2 || data[0] != 'P') { err = "not a Netpbm file"; return false; }
    const uint8_t kind = data[1];
    PnmReader r{data, len, 2};

    auto checkDims = [&](uint32_t w, uint32_t h) -> bool {
        if (w == 0 || h == 0 || w > 262144 || h > 262144 || uint64_t(w) * uint64_t(h) * 4ull > Psd::MAX_DECODED_BYTES) {
            err = "invalid Netpbm image dimensions";
            return false;
        }
        return true;
    };

    if (kind == '1' || kind == '4') {
        uint32_t w = 0, h = 0;
        if (!r.uintVal(w) || !r.uintVal(h) || !checkDims(w, h)) return false;
        Image img{int(w), int(h)};
        if (kind == '4') {
            if (!r.singleWs()) { err = "missing whitespace after P4 header"; return false; }
            const size_t row = (size_t(w) + 7) / 8;
            if (r.remaining() < row * size_t(h)) { err = "truncated P4 raster"; return false; }
            const uint8_t* src = r.rest();
            for (uint32_t y = 0; y < h; ++y) {
                for (uint32_t x = 0; x < w; ++x) {
                    const uint8_t bit = (src[size_t(y) * row + (x >> 3)] >> (7 - (x & 7))) & 1u;
                    const uint8_t v = bit ? 0 : 255;
                    uint8_t* p = img.at(int(x), int(y));
                    p[0] = p[1] = p[2] = v; p[3] = 255;
                }
            }
        } else {
            for (uint32_t y = 0; y < h; ++y) {
                for (uint32_t x = 0; x < w; ++x) {
                    r.skipWsAndComments();
                    if (r.pos >= r.n) { err = "truncated P1 raster"; return false; }
                    const uint8_t c = r.b[r.pos++];
                    if (c != '0' && c != '1') { err = "invalid P1 digit"; return false; }
                    const uint8_t v = (c == '1') ? 0 : 255;
                    uint8_t* p = img.at(int(x), int(y));
                    p[0] = p[1] = p[2] = v; p[3] = 255;
                }
            }
        }
        outImg = std::move(img);
        return true;
    }

    if (kind == '2' || kind == '3' || kind == '5' || kind == '6') {
        uint32_t w = 0, h = 0, maxval = 0;
        if (!r.uintVal(w) || !r.uintVal(h) || !r.uintVal(maxval) || !checkDims(w, h)) return false;
        if (maxval == 0 || maxval > 65535) { err = "invalid Netpbm maxval"; return false; }
        const size_t ch = (kind == '2' || kind == '5') ? 1 : 3;
        const size_t n = size_t(w) * size_t(h) * ch;
        std::vector<uint8_t> samples;
        if (kind == '5' || kind == '6') {
            if (!r.singleWs()) { err = "missing whitespace after P5/P6 header"; return false; }
            if (!readBinaryU8(r.rest(), r.remaining(), n, maxval, samples, err)) return false;
        } else {
            samples.reserve((std::min)(n, r.remaining() / 2 + 1));
            for (size_t i = 0; i < n; ++i) {
                uint32_t v = 0;
                if (!r.uintVal(v) || v > maxval) { err = "invalid ASCII PNM sample"; return false; }
                samples.push_back(scaleSampleToU8(v, maxval));
            }
        }
        Image img{int(w), int(h)};
        const size_t np = size_t(w) * size_t(h);
        for (size_t i = 0; i < np; ++i) {
            if (ch == 1) {
                img.px[i * 4 + 0] = img.px[i * 4 + 1] = img.px[i * 4 + 2] = samples[i];
                img.px[i * 4 + 3] = 255;
            } else {
                img.px[i * 4 + 0] = samples[i * 3 + 0];
                img.px[i * 4 + 1] = samples[i * 3 + 1];
                img.px[i * 4 + 2] = samples[i * 3 + 2];
                img.px[i * 4 + 3] = 255;
            }
        }
        outImg = std::move(img);
        return true;
    }

    if (kind == '7') {
        uint32_t w = 0, h = 0, depth = 0, maxval = 0;
        bool hasW = false, hasH = false, hasD = false, hasM = false;
        std::string tupltype;
        std::string tok;
        for (;;) {
            if (!r.token(tok)) { err = "unexpected end of PAM header"; return false; }
            if (tok == "WIDTH") { if (!r.uintVal(w)) { err = "bad PAM WIDTH"; return false; } hasW = true; }
            else if (tok == "HEIGHT") { if (!r.uintVal(h)) { err = "bad PAM HEIGHT"; return false; } hasH = true; }
            else if (tok == "DEPTH") { if (!r.uintVal(depth)) { err = "bad PAM DEPTH"; return false; } hasD = true; }
            else if (tok == "MAXVAL") { if (!r.uintVal(maxval)) { err = "bad PAM MAXVAL"; return false; } hasM = true; }
            else if (tok == "TUPLTYPE") {
                std::string t;
                if (!r.token(t)) { err = "bad PAM TUPLTYPE"; return false; }
                if (!tupltype.empty()) tupltype.push_back(' ');
                tupltype += t;
            } else if (tok == "ENDHDR") {
                break;
            } else {
                err = "unknown PAM header field";
                return false;
            }
        }
        if (!r.pamEndHdr() || !hasW || !hasH || !hasD || !hasM || !checkDims(w, h)) {
            if (err.empty()) err = "incomplete PAM header";
            return false;
        }
        enum PamMode { PM_GRAY, PM_GRAYA, PM_RGB, PM_RGBA, PM_CMYK, PM_CMYKA } mode = PM_RGB;
        if ((tupltype == "BLACKANDWHITE" || tupltype == "GRAYSCALE" || tupltype.empty()) && depth == 1) mode = PM_GRAY;
        else if ((tupltype == "BLACKANDWHITE_ALPHA" || tupltype == "GRAYSCALE_ALPHA" || tupltype.empty()) && depth == 2) mode = PM_GRAYA;
        else if ((tupltype == "RGB" || tupltype.empty()) && depth == 3) mode = PM_RGB;
        else if ((tupltype == "RGB_ALPHA" || tupltype.empty()) && depth == 4) mode = PM_RGBA;
        else if (tupltype == "CMYK" && depth == 4) mode = PM_CMYK;
        else if (tupltype == "CMYK_ALPHA" && depth == 5) mode = PM_CMYKA;
        else { err = "unsupported PAM tuple type " + tupltype; return false; }

        const size_t np = size_t(w) * size_t(h);
        std::vector<uint8_t> samples;
        if (!readBinaryU8(r.rest(), r.remaining(), np * size_t(depth), maxval, samples, err)) return false;

        Image img{int(w), int(h)};
        for (size_t i = 0; i < np; ++i) {
            const uint8_t* s = samples.data() + i * depth;
            uint8_t* d = img.px.data() + i * 4;
            switch (mode) {
                case PM_GRAY: d[0] = d[1] = d[2] = s[0]; d[3] = 255; break;
                case PM_GRAYA: d[0] = d[1] = d[2] = s[0]; d[3] = s[1]; break;
                case PM_RGB: d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d[3] = 255; break;
                case PM_RGBA: d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d[3] = s[3]; break;
                case PM_CMYK:
                case PM_CMYKA: {
                    const float c = s[0] / 255.0f, m = s[1] / 255.0f, y = s[2] / 255.0f, k = s[3] / 255.0f;
                    d[0] = to8((1.0f - c) * (1.0f - k));
                    d[1] = to8((1.0f - m) * (1.0f - k));
                    d[2] = to8((1.0f - y) * (1.0f - k));
                    d[3] = (mode == PM_CMYKA) ? s[4] : 255;
                    break;
                }
            }
        }
        outImg = std::move(img);
        return true;
    }

    if (kind == 'F' || kind == 'f') {
        uint32_t w = 0, h = 0;
        std::string scaleStr;
        if (!r.uintVal(w) || !r.uintVal(h) || !r.token(scaleStr) || !checkDims(w, h)) {
            if (err.empty()) err = "invalid PFM header";
            return false;
        }
        const float scale = float(std::atof(scaleStr.c_str()));
        if (!std::isfinite(scale) || scale == 0.0f) { err = "invalid PFM scale"; return false; }
        if (!r.singleWs()) { err = "missing whitespace after PFM header"; return false; }
        const bool le = (scale < 0.0f);
        const size_t ch = (kind == 'F') ? 3 : 1;
        const size_t rowBytes = size_t(w) * ch * 4;
        if (r.remaining() < rowBytes * size_t(h)) { err = "truncated PFM raster"; return false; }
        const uint8_t* src = r.rest();

        auto rdF32 = [&](const uint8_t* p) -> float {
            uint32_t u = le ? (uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24))
                            : ((uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]));
            float f = 0.0f; std::memcpy(&f, &u, 4);
            return std::isfinite(f) ? f : 0.0f;
        };

        Image img{int(w), int(h)};
        for (uint32_t y = 0; y < h; ++y) {
            // PFM rows are stored bottom-to-top
            const uint32_t dstY = h - 1 - y;
            const uint8_t* row = src + size_t(y) * rowBytes;
            for (uint32_t x = 0; x < w; ++x) {
                uint8_t* d = img.at(int(x), int(dstY));
                if (ch == 1) {
                    const uint8_t g = to8(rdF32(row + size_t(x) * 4));
                    d[0] = d[1] = d[2] = g; d[3] = 255;
                } else {
                    d[0] = to8(rdF32(row + (size_t(x) * 3 + 0) * 4));
                    d[1] = to8(rdF32(row + (size_t(x) * 3 + 1) * 4));
                    d[2] = to8(rdF32(row + (size_t(x) * 3 + 2) * 4));
                    d[3] = 255;
                }
            }
        }
        outImg = std::move(img);
        return true;
    }

    err = "unknown Netpbm subtype";
    return false;
}

} // namespace

bool isPnmPath(const std::string& path) {
    const std::string e = lowerExt(path);
    return e == ".ppm" || e == ".pgm" || e == ".pbm" || e == ".pnm" || e == ".pam" || e == ".pfm";
}

bool importPnmBytes(const std::vector<uint8_t>& bytes, Doc& out, std::string& err) {
    Image img;
    if (!decodePnmToImage(bytes.data(), bytes.size(), img, err)) return false;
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

bool loadPnmDoc(const std::string& path, Doc& out, std::string& err) {
    std::ifstream f(u8path(path), std::ios::binary);
    if (!f) { err = "Can't open " + path; return false; }
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), {});
    if (!importPnmBytes(bytes, out, err)) return false;
    out.path = path;
    return true;
}

bool loadPnmFlatImage(const std::string& path, Image& out, std::string& err) {
    std::ifstream f(u8path(path), std::ios::binary);
    if (!f) { err = "Can't open " + path; return false; }
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), {});
    return decodePnmToImage(bytes.data(), bytes.size(), out, err);
}

// after PhotoCraft (crates/codecs/src/codecs/pnm.rs encode)
bool exportPnmBytes(const Doc& doc, const std::string& extHint, std::vector<uint8_t>& out, std::string& err) {
    if (doc.w <= 0 || doc.h <= 0) { err = "document has empty dimensions"; return false; }
    Image comp;
    composite(doc, comp, {0, 0, doc.w, doc.h}, false);
    const size_t np = size_t(doc.w) * size_t(doc.h);
    bool hasAlpha = false;
    for (size_t i = 0; i < np; ++i) if (comp.px[i * 4 + 3] < 255) { hasAlpha = true; break; }

    std::string ext = extHint;
    for (char& c : ext) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    out.clear();
    char hdr[160];

    if (ext == ".pfm") {
        const int n = std::snprintf(hdr, sizeof(hdr), "PF\n%d %d\n-1.0\n", doc.w, doc.h);
        out.insert(out.end(), hdr, hdr + n);
        for (int y = doc.h - 1; y >= 0; --y) {
            for (int x = 0; x < doc.w; ++x) {
                const uint8_t* p = comp.at(x, y);
                for (int c = 0; c < 3; ++c) {
                    const float f = float(p[c]) / 255.0f;
                    uint32_t u = 0; std::memcpy(&u, &f, 4);
                    out.push_back(uint8_t(u)); out.push_back(uint8_t(u >> 8));
                    out.push_back(uint8_t(u >> 16)); out.push_back(uint8_t(u >> 24));
                }
            }
        }
        return true;
    }

    if (ext == ".pgm") {
        const int n = std::snprintf(hdr, sizeof(hdr), "P5\n%d %d\n255\n", doc.w, doc.h);
        out.insert(out.end(), hdr, hdr + n);
        out.reserve(out.size() + np);
        for (size_t i = 0; i < np; ++i) {
            const float luma = 0.299f * comp.px[i * 4 + 0] + 0.587f * comp.px[i * 4 + 1] + 0.114f * comp.px[i * 4 + 2];
            out.push_back(uint8_t(std::clamp(int(luma + 0.5f), 0, 255)));
        }
        return true;
    }

    if (ext == ".pam" || (ext != ".ppm" && hasAlpha)) {
        const int n = std::snprintf(hdr, sizeof(hdr),
                                    "P7\nWIDTH %d\nHEIGHT %d\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n",
                                    doc.w, doc.h);
        out.insert(out.end(), hdr, hdr + n);
        out.insert(out.end(), comp.px.begin(), comp.px.end());
        return true;
    }

    // Default: P6 binary RGB
    const int n = std::snprintf(hdr, sizeof(hdr), "P6\n%d %d\n255\n", doc.w, doc.h);
    out.insert(out.end(), hdr, hdr + n);
    out.reserve(out.size() + np * 3);
    for (size_t i = 0; i < np; ++i) {
        out.push_back(comp.px[i * 4 + 0]);
        out.push_back(comp.px[i * 4 + 1]);
        out.push_back(comp.px[i * 4 + 2]);
    }
    return true;
}

bool savePnmDoc(const Doc& doc, const std::string& path, std::string& err) {
    std::vector<uint8_t> bytes;
    if (!exportPnmBytes(doc, lowerExt(path), bytes, err)) return false;
    std::ofstream f(u8path(path), std::ios::binary);
    if (!f) { err = "Can't write " + path; return false; }
    if (!bytes.empty()) f.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
    if (!f.good()) { err = "Can't write " + path; return false; }
    return true;
}

} // namespace Codecs
