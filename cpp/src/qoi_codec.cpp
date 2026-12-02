// Chimera - QOI (Quite OK Image, .qoi) lossless codec.
// After PhotoCraft (crates/codecs/src/codecs/via_image.rs Format::Qoi, MIT OR Apache-2.0) and the public QOI specification.

#include "codecs_ext.h"
#include "util.h"

#include <array>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace Codecs {

namespace {

inline uint8_t qoiHash(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    return uint8_t((uint32_t(r) * 3u + uint32_t(g) * 5u + uint32_t(b) * 7u + uint32_t(a) * 11u) & 63u);
}

static bool decodeQoiToImage(const uint8_t* data, size_t len, Image& outImg, std::string& err) {
    if (len < 14 + 8 || std::memcmp(data, "qoif", 4) != 0) {
        err = "not a QOI file";
        return false;
    }
    const uint32_t w = (uint32_t(data[4]) << 24) | (uint32_t(data[5]) << 16) | (uint32_t(data[6]) << 8) | uint32_t(data[7]);
    const uint32_t h = (uint32_t(data[8]) << 24) | (uint32_t(data[9]) << 16) | (uint32_t(data[10]) << 8) | uint32_t(data[11]);
    const uint8_t channels = data[12];
    const uint8_t colorspace = data[13];
    if (w == 0 || h == 0 || (channels != 3 && channels != 4) || colorspace > 1 ||
        uint64_t(w) * uint64_t(h) * 4ull > Psd::MAX_DECODED_BYTES) {
        err = "invalid QOI header";
        return false;
    }

    Image img{int(w), int(h)};
    std::array<std::array<uint8_t, 4>, 64> index{};
    std::array<uint8_t, 4> px = {0, 0, 0, 255};
    size_t pos = 14;
    const size_t dataEnd = len - 8;
    int run = 0;

    const size_t nPix = size_t(w) * size_t(h);
    for (size_t i = 0; i < nPix; ++i) {
        if (run > 0) {
            --run;
        } else if (pos < dataEnd) {
            const uint8_t b1 = data[pos++];
            if (b1 == 0xFEu) {
                if (pos + 3 > dataEnd) { err = "truncated QOI RGB op"; return false; }
                px[0] = data[pos++]; px[1] = data[pos++]; px[2] = data[pos++];
            } else if (b1 == 0xFFu) {
                if (pos + 4 > dataEnd) { err = "truncated QOI RGBA op"; return false; }
                px[0] = data[pos++]; px[1] = data[pos++]; px[2] = data[pos++]; px[3] = data[pos++];
            } else if ((b1 & 0xC0u) == 0x00u) {
                px = index[b1 & 0x3Fu];
            } else if ((b1 & 0xC0u) == 0x40u) {
                px[0] = uint8_t(px[0] + int((b1 >> 4) & 3u) - 2);
                px[1] = uint8_t(px[1] + int((b1 >> 2) & 3u) - 2);
                px[2] = uint8_t(px[2] + int(b1 & 3u) - 2);
            } else if ((b1 & 0xC0u) == 0x80u) {
                if (pos >= dataEnd) { err = "truncated QOI LUMA op"; return false; }
                const uint8_t b2 = data[pos++];
                const int vg = int(b1 & 0x3Fu) - 32;
                px[0] = uint8_t(px[0] + vg - 8 + int((b2 >> 4) & 0x0Fu));
                px[1] = uint8_t(px[1] + vg);
                px[2] = uint8_t(px[2] + vg - 8 + int(b2 & 0x0Fu));
            } else {
                run = int(b1 & 0x3Fu);
            }
            index[qoiHash(px[0], px[1], px[2], px[3])] = px;
        } else {
            err = "truncated QOI pixel stream";
            return false;
        }
        std::memcpy(img.px.data() + i * 4, px.data(), 4);
    }
    outImg = std::move(img);
    return true;
}

} // namespace

bool isQoiPath(const std::string& path) {
    if (path.size() < 4) return false;
    std::string ext = path.substr(path.size() - 4);
    for (char& c : ext) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return ext == ".qoi";
}

bool importQoiBytes(const std::vector<uint8_t>& bytes, Doc& out, std::string& err) {
    Image img;
    if (!decodeQoiToImage(bytes.data(), bytes.size(), img, err)) return false;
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

bool loadQoiDoc(const std::string& path, Doc& out, std::string& err) {
    std::ifstream f(u8path(path), std::ios::binary);
    if (!f) { err = "Can't open " + path; return false; }
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), {});
    if (!importQoiBytes(bytes, out, err)) return false;
    out.path = path;
    return true;
}

bool loadQoiFlatImage(const std::string& path, Image& out, std::string& err) {
    std::ifstream f(u8path(path), std::ios::binary);
    if (!f) { err = "Can't open " + path; return false; }
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), {});
    return decodeQoiToImage(bytes.data(), bytes.size(), out, err);
}

bool exportQoiBytes(const Doc& doc, std::vector<uint8_t>& out, std::string& err) {
    if (doc.w <= 0 || doc.h <= 0) { err = "document has empty dimensions"; return false; }
    Image comp;
    composite(doc, comp, {0, 0, doc.w, doc.h}, false);
    const size_t nPix = size_t(doc.w) * size_t(doc.h);
    bool hasAlpha = false;
    for (size_t i = 0; i < nPix; ++i) if (comp.px[i * 4 + 3] < 255) { hasAlpha = true; break; }

    out.clear();
    out.reserve(14 + nPix * 4 + 8);
    const uint32_t w = uint32_t(doc.w);
    const uint32_t h = uint32_t(doc.h);
    const uint8_t hdr[14] = {
        'q', 'o', 'i', 'f',
        uint8_t(w >> 24), uint8_t(w >> 16), uint8_t(w >> 8), uint8_t(w),
        uint8_t(h >> 24), uint8_t(h >> 16), uint8_t(h >> 8), uint8_t(h),
        uint8_t(hasAlpha ? 4 : 3), 0 // sRGB with linear alpha
    };
    out.insert(out.end(), hdr, hdr + 14);

    std::array<std::array<uint8_t, 4>, 64> index{};
    std::array<uint8_t, 4> prev = {0, 0, 0, 255};
    int run = 0;

    for (size_t i = 0; i < nPix; ++i) {
        std::array<uint8_t, 4> px = {
            comp.px[i * 4 + 0], comp.px[i * 4 + 1], comp.px[i * 4 + 2],
            hasAlpha ? comp.px[i * 4 + 3] : uint8_t(255)
        };
        if (px == prev) {
            ++run;
            if (run == 62 || i + 1 == nPix) {
                out.push_back(uint8_t(0xC0u | uint8_t(run - 1)));
                run = 0;
            }
        } else {
            if (run > 0) {
                out.push_back(uint8_t(0xC0u | uint8_t(run - 1)));
                run = 0;
            }
            const uint8_t hIdx = qoiHash(px[0], px[1], px[2], px[3]);
            if (index[hIdx] == px) {
                out.push_back(hIdx);
            } else {
                index[hIdx] = px;
                if (px[3] == prev[3]) {
                    const int8_t vr = int8_t(px[0] - prev[0]);
                    const int8_t vg = int8_t(px[1] - prev[1]);
                    const int8_t vb = int8_t(px[2] - prev[2]);
                    const int8_t vgR = int8_t(vr - vg);
                    const int8_t vgB = int8_t(vb - vg);
                    if (vr > -3 && vr < 2 && vg > -3 && vg < 2 && vb > -3 && vb < 2) {
                        out.push_back(uint8_t(0x40u | (uint8_t(vr + 2) << 4) | (uint8_t(vg + 2) << 2) | uint8_t(vb + 2)));
                    } else if (vgR > -9 && vgR < 8 && vg > -33 && vg < 32 && vgB > -9 && vgB < 8) {
                        out.push_back(uint8_t(0x80u | uint8_t(vg + 32)));
                        out.push_back(uint8_t((uint8_t(vgR + 8) << 4) | uint8_t(vgB + 8)));
                    } else {
                        out.push_back(0xFEu);
                        out.push_back(px[0]); out.push_back(px[1]); out.push_back(px[2]);
                    }
                } else {
                    out.push_back(0xFFu);
                    out.push_back(px[0]); out.push_back(px[1]); out.push_back(px[2]); out.push_back(px[3]);
                }
            }
            prev = px;
        }
    }
    static constexpr uint8_t kEnd[8] = {0, 0, 0, 0, 0, 0, 0, 1};
    out.insert(out.end(), kEnd, kEnd + 8);
    return true;
}

bool saveQoiDoc(const Doc& doc, const std::string& path, std::string& err) {
    std::vector<uint8_t> bytes;
    if (!exportQoiBytes(doc, bytes, err)) return false;
    std::ofstream f(u8path(path), std::ios::binary);
    if (!f) { err = "Can't write " + path; return false; }
    if (!bytes.empty()) f.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
    if (!f.good()) { err = "Can't write " + path; return false; }
    return true;
}

} // namespace Codecs
