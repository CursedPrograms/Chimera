// Chimera - TGA 2.0 scanline-bounded RLE writer and ZSoft PCX reader.
// Ported from PhotoCraft (github.com/storytold/photocraft, crates/codecs/src/codecs/{tga,pcx}.rs,
// MIT OR Apache-2.0).

#include "codecs_ext.h"
#include "util.h"

#include <algorithm>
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

inline uint16_t le16(const uint8_t* b, size_t i) {
    return uint16_t(uint16_t(b[i]) | (uint16_t(b[i + 1]) << 8));
}

// after PhotoCraft (crates/codecs/src/codecs/pcx.rs read_row)
static bool pcxReadRow(const uint8_t* b, size_t end, size_t& pos, std::vector<uint8_t>& out, std::string& err) {
    size_t n = 0;
    const size_t rowLen = out.size();
    while (n < rowLen) {
        if (pos >= end) { err = "truncated PCX pixel RLE"; return false; }
        const uint8_t code = b[pos++];
        size_t count = 1;
        uint8_t val = code;
        if (code >= 0xC0u) {
            count = size_t(code & 0x3Fu);
            if (pos >= end) { err = "truncated PCX RLE packet"; return false; }
            val = b[pos++];
        }
        if (count == 0 || count > rowLen - n) {
            err = "PCX RLE packet crosses a scanline or has zero length";
            return false;
        }
        std::memset(out.data() + n, val, count);
        n += count;
    }
    return true;
}

static bool decodePcxToImage(const uint8_t* b, size_t len, Image& outImg, float& outDpi, std::string& err) {
    static constexpr size_t kHeader = 128;
    if (!looksLikePcx(b, len)) { err = "invalid PCX header or unsupported pixel layout"; return false; }
    const uint32_t w = uint32_t(le16(b, 8) - le16(b, 4)) + 1;
    const uint32_t h = uint32_t(le16(b, 10) - le16(b, 6)) + 1;
    if (w == 0 || h == 0 || uint64_t(w) * uint64_t(h) * 4ull > Psd::MAX_DECODED_BYTES) {
        err = "PCX dimensions exceed limit";
        return false;
    }
    const size_t bits = b[3];
    const size_t planes = b[65];
    const size_t stride = le16(b, 66);
    const size_t rowLen = stride * planes;
    const bool vga = (bits == 8 && planes == 1 && len >= kHeader + 769 && b[len - 769] == 0x0C);
    if (bits == 8 && planes == 1 && !vga && le16(b, 68) != 2) {
        err = "8-bit indexed PCX has no 256-colour palette";
        return false;
    }
    const size_t imageEnd = vga ? (len - 769) : len;
    const size_t rem = rowLen % 63;
    const size_t minPackets = (rowLen / 63) * 2 + (rem == 0 ? 0 : (rem == 1 ? 1 : 2));
    if (imageEnd - kHeader < minPackets * size_t(h)) {
        err = "PCX pixel data is too short for the declared image";
        return false;
    }

    std::vector<uint8_t> row(rowLen, 0);
    Image img{int(w), int(h)};
    size_t pos = kHeader;
    for (uint32_t y = 0; y < h; ++y) {
        if (!pcxReadRow(b, imageEnd, pos, row, err)) return false;
        for (uint32_t x = 0; x < w; ++x) {
            uint8_t* dst = img.at(int(x), int(y));
            if (bits == 8 && planes == 3) {
                dst[0] = row[x];
                dst[1] = row[stride + x];
                dst[2] = row[2 * stride + x];
            } else {
                size_t idx = 0;
                if (bits == 8) {
                    idx = row[x];
                } else {
                    const size_t bit = size_t(x) * bits;
                    const size_t shift = 8 - bits - (bit % 8);
                    const size_t mask = (size_t(1) << bits) - 1;
                    for (size_t pl = 0; pl < planes; ++pl) {
                        const size_t sample = (size_t(row[pl * stride + bit / 8]) >> shift) & mask;
                        idx |= sample << (pl * bits);
                    }
                }
                if (vga) {
                    const size_t o = imageEnd + 1 + idx * 3;
                    dst[0] = b[o]; dst[1] = b[o + 1]; dst[2] = b[o + 2];
                } else if (bits == 8) {
                    dst[0] = dst[1] = dst[2] = uint8_t(idx);
                } else {
                    const size_t o = 16 + idx * 3;
                    dst[0] = b[o]; dst[1] = b[o + 1]; dst[2] = b[o + 2];
                }
            }
            dst[3] = 255;
        }
    }
    const uint16_t xdpi = le16(b, 12);
    const uint16_t ydpi = le16(b, 14);
    outDpi = (xdpi > 0 && ydpi > 0) ? float(xdpi) : 72.0f;
    outImg = std::move(img);
    return true;
}

} // namespace

// after PhotoCraft (crates/codecs/src/codecs/pcx.rs looks_like_pcx)
bool looksLikePcx(const uint8_t* b, size_t len) {
    if (len < 128 || b[0] != 0x0A || (b[1] != 0 && b[1] != 2 && b[1] != 3 && b[1] != 5) || b[2] != 1) return false;
    const uint8_t bits = b[3];
    const uint8_t planes = b[65];
    const uint32_t stride = le16(b, 66);
    const uint16_t x0 = le16(b, 4), y0 = le16(b, 6), x1 = le16(b, 8), y1 = le16(b, 10);
    if (x1 < x0 || y1 < y0) return false;
    if (bits != 1 && bits != 2 && bits != 4 && bits != 8) return false;
    if (planes < 1 || planes > 4) return false;
    const uint32_t width = uint32_t(x1 - x0) + 1;
    const uint32_t minStride = (width * uint32_t(bits) + 7) / 8;
    if (stride < minStride || stride == 0) return false;
    if (bits == 8 && planes != 1 && planes != 3) return false;
    if (bits != 8 && uint32_t(bits) * uint32_t(planes) > 4) return false;
    return true;
}

bool isPcxPath(const std::string& path) { return lowerExt(path) == ".pcx"; }

bool importPcxBytes(const std::vector<uint8_t>& bytes, Doc& out, std::string& err) {
    Image img;
    float dpi = 72.0f;
    if (!decodePcxToImage(bytes.data(), bytes.size(), img, dpi, err)) return false;
    Doc doc;
    doc.w = img.w;
    doc.h = img.h;
    doc.dpi = dpi;
    Layer bg;
    bg.name = "Background";
    bg.img = std::move(img);
    doc.layers.push_back(std::move(bg));
    doc.active = 0;
    ensureLayerUids(doc);
    out = std::move(doc);
    return true;
}

bool loadPcxDoc(const std::string& path, Doc& out, std::string& err) {
    std::ifstream f(u8path(path), std::ios::binary);
    if (!f) { err = "Can't open " + path; return false; }
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), {});
    if (!importPcxBytes(bytes, out, err)) return false;
    out.path = path;
    return true;
}

bool loadPcxFlatImage(const std::string& path, Image& out, std::string& err) {
    std::ifstream f(u8path(path), std::ios::binary);
    if (!f) { err = "Can't open " + path; return false; }
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), {});
    float dpi = 72.0f;
    return decodePcxToImage(bytes.data(), bytes.size(), out, dpi, err);
}

// ---- TGA 2.0 scanline-bounded RLE writer (after PhotoCraft crates/codecs/src/codecs/tga.rs) ----

bool isTgaPath(const std::string& path) { return lowerExt(path) == ".tga"; }

// after PhotoCraft (crates/codecs/src/codecs/tga.rs rle_row)
void tgaRleRow(const uint8_t* row, size_t pixels, size_t bpp, std::vector<uint8_t>& out) {
    static constexpr size_t kMaxPacket = 128;
    auto eq = [&](size_t a, size_t b) { return std::memcmp(row + a * bpp, row + b * bpp, bpp) == 0; };
    size_t i = 0;
    while (i < pixels) {
        size_t run = 1;
        while (i + run < pixels && run < kMaxPacket && eq(i + run, i)) ++run;
        if (run >= 2) {
            out.push_back(uint8_t(0x80u | (run - 1)));
            out.insert(out.end(), row + i * bpp, row + (i + 1) * bpp);
            i += run;
            continue;
        }
        const size_t start = i;
        while (i < pixels && i - start < kMaxPacket && !(i > start && i + 1 < pixels && eq(i, i + 1))) ++i;
        out.push_back(uint8_t(i - start - 1));
        out.insert(out.end(), row + start * bpp, row + i * bpp);
    }
}

// after PhotoCraft (crates/codecs/src/codecs/tga.rs encode)
bool exportTgaBytes(const Doc& doc, std::vector<uint8_t>& out, std::string& err) {
    if (doc.w <= 0 || doc.h <= 0) { err = "document has empty dimensions"; return false; }
    if (doc.w > 65535 || doc.h > 65535) { err = "TGA dimensions exceed 65535x65535"; return false; }

    Image comp;
    composite(doc, comp, {0, 0, doc.w, doc.h}, false);
    const size_t np = size_t(doc.w) * size_t(doc.h);
    bool hasAlpha = false;
    for (size_t i = 0; i < np; ++i) if (comp.px[i * 4 + 3] < 255) { hasAlpha = true; break; }

    const size_t bpp = hasAlpha ? 4 : 3;
    const uint8_t alphaBits = hasAlpha ? 8 : 0;
    const uint16_t w16 = uint16_t(doc.w);
    const uint16_t h16 = uint16_t(doc.h);

    out.clear();
    out.reserve(18 + np * bpp + 26);
    // TGA header: RLE true-color (type 10), bottom-left origin (descriptor bits 4..5 = 0)
    const uint8_t hdr[18] = {
        0, 0, 10, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        uint8_t(w16), uint8_t(w16 >> 8), uint8_t(h16), uint8_t(h16 >> 8),
        uint8_t(bpp * 8), alphaBits
    };
    out.insert(out.end(), hdr, hdr + 18);

    std::vector<uint8_t> row(size_t(doc.w) * bpp);
    for (int y = doc.h - 1; y >= 0; --y) {
        const uint8_t* src = comp.at(0, y);
        for (int x = 0; x < doc.w; ++x) {
            row[size_t(x) * bpp + 0] = src[x * 4 + 2]; // B
            row[size_t(x) * bpp + 1] = src[x * 4 + 1]; // G
            row[size_t(x) * bpp + 2] = src[x * 4 + 0]; // R
            if (hasAlpha) row[size_t(x) * bpp + 3] = src[x * 4 + 3];
        }
        tgaRleRow(row.data(), size_t(doc.w), bpp, out);
    }
    static constexpr uint8_t kFooter[26] = {
        0, 0, 0, 0, 0, 0, 0, 0,
        'T','R','U','E','V','I','S','I','O','N','-','X','F','I','L','E','.',0
    };
    out.insert(out.end(), kFooter, kFooter + 26);
    return true;
}

bool saveTgaDoc(const Doc& doc, const std::string& path, std::string& err) {
    std::vector<uint8_t> bytes;
    if (!exportTgaBytes(doc, bytes, err)) return false;
    std::ofstream f(u8path(path), std::ios::binary);
    if (!f) { err = "Can't write " + path; return false; }
    if (!bytes.empty()) f.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
    if (!f.good()) { err = "Can't write " + path; return false; }
    return true;
}

} // namespace Codecs
