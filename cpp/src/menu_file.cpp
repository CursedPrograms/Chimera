// Chimera - File menu commands and algorithms ported from PhotoCraft.
// after PhotoCraft (crates/engine/src/cmd/file_cmds/*, automate_cmds.rs, artboard_cmds.rs,
//                   print_cmds.rs, web_cmds/*, extra_cmds.rs, crates/algo/src/scancrop.rs)
#include "menu_file.h"
#include "ops.h"
#include "filters.h"
#include "merge.h"
#include "psd.h"
#include "codecs_ext.h"
#include "util.h"
#include "stb_image.h"
#include "stb_image_write.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <numeric>
#include <sstream>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace MenuFile {

static void vecWriter(void* ctx, void* data, int size) {
    auto* out = (std::vector<uint8_t>*)ctx;
    const auto* b = (const uint8_t*)data;
    out->insert(out->end(), b, b + size);
}

static bool writeBinaryFile(const std::string& path, const void* data, size_t len) {
    std::ofstream f(u8path(path), std::ios::binary);
    if (!f) return false;
    f.write((const char*)data, (std::streamsize)len);
    return (bool)f;
}

static std::string toLowerAscii(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

std::string sanitizeFilename(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == ' ') out.push_back((char)c);
        else out.push_back('_');
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
    while (!out.empty() && out.front() == ' ') out.erase(out.begin());
    if (out.empty()) out = "layer";
    return out;
}

static bool isImageExt(const std::string& extLower) {
    return extLower == ".png" || extLower == ".jpg" || extLower == ".jpeg" || extLower == ".bmp" ||
           extLower == ".tga" || extLower == ".tif" || extLower == ".tiff" || extLower == ".psd" ||
           extLower == ".psb" || extLower == ".qoi" || extLower == ".exr" || extLower == ".hdr" ||
           extLower == ".dds" || extLower == ".ppm" || extLower == ".pgm" || extLower == ".pam" ||
           extLower == ".pfm" || extLower == ".pcx" || extLower == ".chimera";
}

std::vector<std::string> listImagesInFolder(const std::string& dir, bool recursive) {
    std::vector<std::string> out;
    std::error_code ec;
    const fs::path root = u8path(dir);
    if (!fs::exists(root, ec) || !fs::is_directory(root, ec)) return out;
    if (recursive) {
        for (const auto& entry : fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec)) {
            if (!entry.is_regular_file(ec)) continue;
            const std::string ext = toLowerAscii(entry.path().extension().u8string());
            if (isImageExt(ext)) out.push_back(entry.path().u8string());
            if (out.size() >= 100000) break;
        }
    } else {
        for (const auto& entry : fs::directory_iterator(root, ec)) {
            if (!entry.is_regular_file(ec)) continue;
            const std::string ext = toLowerAscii(entry.path().extension().u8string());
            if (isImageExt(ext)) out.push_back(entry.path().u8string());
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

// =================================================================================================
// 1. File Info (XMP), after PhotoCraft (crates/engine/src/cmd/file_cmds/info.rs)
// =================================================================================================

std::string xmlEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 16);
    for (char c : s) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            default: out.push_back(c); break;
        }
    }
    return out;
}

// after PhotoCraft (crates/engine/src/cmd/file_cmds/info.rs xml_unescape)
std::string xmlUnescape(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    size_t i = 0;
    while (i < s.size()) {
        if (s[i] != '&') { out.push_back(s[i++]); continue; }
        size_t semi = s.find(';', i + 1);
        if (semi == std::string::npos || semi - i > 13) { out.push_back(s[i++]); continue; }
        const std::string ent = s.substr(i + 1, semi - i - 1);
        bool ok = true;
        if (ent == "lt") out.push_back('<');
        else if (ent == "gt") out.push_back('>');
        else if (ent == "quot") out.push_back('"');
        else if (ent == "apos") out.push_back('\'');
        else if (ent == "amp") out.push_back('&');
        else if (ent.size() >= 2 && ent[0] == '#') {
            uint32_t code = 0;
            bool hex = (ent[1] == 'x' || ent[1] == 'X');
            const char* p = ent.c_str() + (hex ? 2 : 1);
            char* endp = nullptr;
            unsigned long v = std::strtoul(p, &endp, hex ? 16 : 10);
            if (endp && *endp == '\0' && v > 0 && v <= 0x10FFFF) {
                code = (uint32_t)v;
                if (code < 0x80) out.push_back((char)code);
                else if (code < 0x800) {
                    out.push_back((char)(0xC0 | (code >> 6)));
                    out.push_back((char)(0x80 | (code & 0x3F)));
                } else if (code < 0x10000) {
                    out.push_back((char)(0xE0 | (code >> 12)));
                    out.push_back((char)(0x80 | ((code >> 6) & 0x3F)));
                    out.push_back((char)(0x80 | (code & 0x3F)));
                } else {
                    out.push_back((char)(0xF0 | (code >> 18)));
                    out.push_back((char)(0x80 | ((code >> 12) & 0x3F)));
                    out.push_back((char)(0x80 | ((code >> 6) & 0x3F)));
                    out.push_back((char)(0x80 | (code & 0x3F)));
                }
            } else ok = false;
        } else ok = false;
        if (ok) i = semi + 1;
        else out.push_back(s[i++]);
    }
    return out;
}

static bool findElement(const std::string& xmp, const std::string& tag, size_t startAt,
                        size_t& outStart, size_t& outEnd, std::string& outInner) {
    const std::string open = "<" + tag;
    size_t from = startAt;
    while (true) {
        size_t i = xmp.find(open, from);
        if (i == std::string::npos) return false;
        size_t after = i + open.size();
        if (after < xmp.size()) {
            char c = xmp[after];
            if (c == '>' || c == ' ' || c == '/' || c == '\n' || c == '\r' || c == '\t') {
                size_t gt = xmp.find('>', i);
                if (gt == std::string::npos) return false;
                if (gt > 0 && xmp[gt - 1] == '/') {
                    outStart = i; outEnd = gt + 1; outInner.clear(); return true;
                }
                const std::string close = "</" + tag + ">";
                size_t cl = xmp.find(close, gt + 1);
                if (cl == std::string::npos) return false;
                outStart = i; outEnd = cl + close.size();
                outInner = xmp.substr(gt + 1, cl - (gt + 1));
                return true;
            }
        }
        from = after;
    }
}

static std::string trimWs(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace((unsigned char)s[a])) ++a;
    while (b > a && std::isspace((unsigned char)s[b - 1])) --b;
    return s.substr(a, b - a);
}

static std::vector<std::string> liValues(const std::string& inner) {
    std::vector<std::string> out;
    size_t pos = 0, s0 = 0, s1 = 0;
    std::string val;
    while (findElement(inner, "rdf:li", pos, s0, s1, val)) {
        out.push_back(xmlUnescape(trimWs(val)));
        pos = s1;
    }
    if (out.empty() && inner.find('<') == std::string::npos) {
        const std::string t = trimWs(inner);
        if (!t.empty()) out.push_back(xmlUnescape(t));
    }
    return out;
}

static bool findAttr(const std::string& xmp, const std::string& prop, std::string& outVal) {
    const std::string key = " " + prop + "=\"";
    size_t i = xmp.find(key);
    if (i == std::string::npos) return false;
    size_t v0 = i + key.size();
    size_t v1 = xmp.find('"', v0);
    if (v1 == std::string::npos) return false;
    outVal = xmlUnescape(xmp.substr(v0, v1 - v0));
    return true;
}

// after PhotoCraft (crates/engine/src/cmd/file_cmds/info.rs read_file_info)
FileInfo readFileInfoXmp(const std::string& xmp) {
    FileInfo info;
    auto readVals = [&](const std::string& prop) -> std::vector<std::string> {
        size_t s0 = 0, s1 = 0; std::string inner;
        if (findElement(xmp, prop, 0, s0, s1, inner)) return liValues(inner);
        std::string attr;
        if (findAttr(xmp, prop, attr)) return {attr};
        return {};
    };
    auto firstOf = [&](const std::string& prop) -> std::string {
        auto v = readVals(prop);
        return v.empty() ? std::string() : v[0];
    };
    info.title = firstOf("dc:title");
    {
        auto v = readVals("dc:creator");
        for (size_t i = 0; i < v.size(); ++i) {
            if (i) info.author += "; ";
            info.author += v[i];
        }
    }
    info.description = firstOf("dc:description");
    info.keywords = readVals("dc:subject");
    info.copyright = firstOf("dc:rights");
    info.authorTitle = firstOf("photoshop:AuthorsPosition");
    const std::string marked = firstOf("xmpRights:Marked");
    if (marked == "True") info.copyrightStatus = 1;
    else if (marked == "False") info.copyrightStatus = 2;
    else info.copyrightStatus = 0;
    info.copyrightUrl = firstOf("xmpRights:WebStatement");
    return info;
}

// after PhotoCraft (crates/engine/src/cmd/file_cmds/info.rs write_file_info)
std::string writeFileInfoXmp(const FileInfo& info) {
    std::ostringstream ss;
    ss << "<?xpacket begin=\"\" id=\"W5M0MpCehiHzreSzNTczkc9d\"?>\n"
       << "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\">\n"
       << " <rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">\n"
       << "  <rdf:Description rdf:about=\"\""
       << " xmlns:dc=\"http://purl.org/dc/elements/1.1/\""
       << " xmlns:photoshop=\"http://ns.adobe.com/photoshop/1.0/\""
       << " xmlns:xmpRights=\"http://ns.adobe.com/xap/1.0/rights/\">\n";
    auto putAlt = [&](const char* prop, const std::string& val) {
        if (val.empty()) return;
        ss << "   <" << prop << "><rdf:Alt><rdf:li xml:lang=\"x-default\">"
           << xmlEscape(val) << "</rdf:li></rdf:Alt></" << prop << ">\n";
    };
    putAlt("dc:title", info.title);
    if (!info.author.empty()) {
        ss << "   <dc:creator><rdf:Seq><rdf:li>" << xmlEscape(info.author) << "</rdf:li></rdf:Seq></dc:creator>\n";
    }
    putAlt("dc:description", info.description);
    if (!info.keywords.empty()) {
        ss << "   <dc:subject><rdf:Bag>";
        for (const auto& kw : info.keywords) {
            if (!kw.empty()) ss << "<rdf:li>" << xmlEscape(kw) << "</rdf:li>";
        }
        ss << "</rdf:Bag></dc:subject>\n";
    }
    putAlt("dc:rights", info.copyright);
    if (!info.authorTitle.empty()) {
        ss << "   <photoshop:AuthorsPosition>" << xmlEscape(info.authorTitle) << "</photoshop:AuthorsPosition>\n";
    }
    if (info.copyrightStatus == 1) ss << "   <xmpRights:Marked>True</xmpRights:Marked>\n";
    else if (info.copyrightStatus == 2) ss << "   <xmpRights:Marked>False</xmpRights:Marked>\n";
    if (!info.copyrightUrl.empty()) {
        ss << "   <xmpRights:WebStatement>" << xmlEscape(info.copyrightUrl) << "</xmpRights:WebStatement>\n";
    }
    ss << "  </rdf:Description>\n </rdf:RDF>\n</x:xmpmeta>\n<?xpacket end=\"w\"?>\n";
    return ss.str();
}

static std::string shortNum(double v, int decimals) {
    char buf[64];
    snprintf(buf, sizeof buf, "%.*f", std::clamp(decimals, 0, 12), v);
    std::string s(buf);
    if (s.find('.') != std::string::npos) {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    return s;
}

// after PhotoCraft (crates/engine/src/cmd/file_cmds/info.rs exposure_text)
std::string exposureText(double t) {
    if (!std::isfinite(t) || t <= 0.0) return "";
    const double r = 1.0 / t;
    const double n = std::round(r);
    const bool fraction = std::isfinite(n) && n >= 1.0 && n <= 1e9 &&
                          (t < 0.1 || (t < 1.0 && n > 1.0 && std::abs(r - n) <= r * 0.01));
    if (fraction) return "1/" + std::to_string((uint64_t)n) + " s";
    const double mag = std::floor(std::log10(std::abs(t)));
    const int dec = std::isfinite(mag) ? (int)std::clamp(2.0 - mag, 0.0, 12.0) : 0;
    return shortNum(t, dec) + " s";
}

// after PhotoCraft (crates/engine/src/cmd/file_cmds/info.rs date_text)
std::string dateText(const std::string& raw) {
    const std::string s = trimWs(raw);
    auto isDig = [&](size_t idx) { return idx < s.size() && std::isdigit((unsigned char)s[idx]); };
    auto isSep = [&](size_t idx, const char* set) { return idx < s.size() && std::strchr(set, s[idx]) != nullptr; };
    if (!(isDig(0) && isDig(1) && isDig(2) && isDig(3) && isSep(4, ":-") &&
          isDig(5) && isDig(6) && isSep(7, ":-") && isDig(8) && isDig(9))) return s;
    std::string date = s.substr(0, 4) + "-" + s.substr(5, 2) + "-" + s.substr(8, 2);
    if (isSep(10, " T") && isDig(11) && isDig(12) && isSep(13, ":") &&
        isDig(14) && isDig(15) && isSep(16, ":") && isDig(17) && isDig(18)) {
        return date + " " + s.substr(11, 8);
    }
    return date;
}

// =================================================================================================
// 2. Open Recent, after PhotoCraft (crates/ui-egui/src/menus.rs open_recent_tests)
// =================================================================================================

void RecentFiles::push(const std::string& path) {
    if (path.empty()) return;
    items.erase(std::remove(items.begin(), items.end(), path), items.end());
    items.insert(items.begin(), path);
    if (items.size() > cap) items.resize(cap);
}

bool RecentFiles::remove(const std::string& path) {
    auto it = std::find(items.begin(), items.end(), path);
    if (it == items.end()) return false;
    items.erase(it);
    return true;
}

void RecentFiles::clear() { items.clear(); }

bool RecentFiles::load(const std::string& cfgPath) {
    std::ifstream f(u8path(cfgPath));
    if (!f) return false;
    items.clear();
    std::string line;
    while (std::getline(f, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
        if (!line.empty() && std::find(items.begin(), items.end(), line) == items.end()) {
            items.push_back(line);
            if (items.size() >= cap) break;
        }
    }
    return true;
}

bool RecentFiles::save(const std::string& cfgPath) const {
    std::ofstream f(u8path(cfgPath));
    if (!f) return false;
    for (const auto& p : items) f << p << "\n";
    return (bool)f;
}

// =================================================================================================
// 3. New from Clipboard (Win32 CF_DIB / CF_DIBV5)
// =================================================================================================

bool readClipboardImage(Image& out, std::string& err) {
#ifdef _WIN32
    if (!OpenClipboard(nullptr)) { err = "Cannot open the system clipboard"; return false; }
    HANDLE h = GetClipboardData(CF_DIBV5);
    if (!h) h = GetClipboardData(CF_DIB);
    if (!h) { CloseClipboard(); err = "No image on the clipboard"; return false; }
    const uint8_t* ptr = (const uint8_t*)GlobalLock(h);
    if (!ptr) { CloseClipboard(); err = "Cannot read clipboard data"; return false; }
    const BITMAPINFOHEADER* bih = (const BITMAPINFOHEADER*)ptr;
    const int w = bih->biWidth;
    const int rawH = bih->biHeight;
    const int hAbs = rawH < 0 ? -rawH : rawH;
    const bool topDown = rawH < 0;
    const int bpp = bih->biBitCount;
    if (w <= 0 || hAbs <= 0 || w > 16384 || hAbs > 16384 || (bpp != 24 && bpp != 32)) {
        GlobalUnlock(h); CloseClipboard();
        err = "Unsupported clipboard bitmap format";
        return false;
    }
    size_t offset = bih->biSize;
    if (bih->biCompression == BI_BITFIELDS && bih->biSize == sizeof(BITMAPINFOHEADER)) offset += 12;
    const uint8_t* src = ptr + offset;
    const size_t stride = (((size_t)w * (size_t)bpp + 31) / 32) * 4;
    out = Image(w, hAbs);
    bool anyAlpha = false;
    if (bpp == 32) {
        for (int y = 0; y < hAbs && !anyAlpha; ++y) {
            const uint8_t* row = src + (size_t)(topDown ? y : (hAbs - 1 - y)) * stride;
            for (int x = 0; x < w; ++x) if (row[x * 4 + 3] != 0) { anyAlpha = true; break; }
        }
    }
    for (int y = 0; y < hAbs; ++y) {
        const uint8_t* row = src + (size_t)(topDown ? y : (hAbs - 1 - y)) * stride;
        for (int x = 0; x < w; ++x) {
            uint8_t* dst = out.at(x, y);
            if (bpp == 32) {
                dst[0] = row[x * 4 + 2];
                dst[1] = row[x * 4 + 1];
                dst[2] = row[x * 4 + 0];
                dst[3] = anyAlpha ? row[x * 4 + 3] : 255;
            } else {
                dst[0] = row[x * 3 + 2];
                dst[1] = row[x * 3 + 1];
                dst[2] = row[x * 3 + 0];
                dst[3] = 255;
            }
        }
    }
    GlobalUnlock(h);
    CloseClipboard();
    return true;
#else
    err = "Clipboard image import is Windows-only in this build";
    return false;
#endif
}

// =================================================================================================
// 4. Automate > Crop and Straighten Photos, after PhotoCraft (crates/algo/src/scancrop.rs)
// =================================================================================================

std::array<std::array<double, 2>, 4> FoundPhoto::corners() const {
    const double rad = angle * 3.14159265358979323846 / 180.0;
    const double s = std::sin(rad), c = std::cos(rad);
    const double hw = width * 0.5, hh = height * 0.5;
    const double pts[4][2] = {{-hw, -hh}, {hw, -hh}, {hw, hh}, {-hw, hh}};
    std::array<std::array<double, 2>, 4> out{};
    for (int i = 0; i < 4; ++i) {
        out[i][0] = center[0] + c * pts[i][0] - s * pts[i][1];
        out[i][1] = center[1] + s * pts[i][0] + c * pts[i][1];
    }
    return out;
}

// after PhotoCraft (crates/algo/src/scancrop.rs otsu)
static float scancropOtsu(const std::vector<float>& v) {
    constexpr int B = 256;
    double hist[B] = {};
    for (float x : v) {
        const float cx = std::clamp(x, 0.0f, 1.0f);
        hist[(int)(cx * (B - 1))] += 1.0;
    }
    double total = 0.0, sum = 0.0;
    for (int i = 0; i < B; ++i) { total += hist[i]; sum += (double)i * hist[i]; }
    double wb = 0.0, sb = 0.0, best = 0.0;
    int thr = 0;
    for (int i = 0; i < B; ++i) {
        wb += hist[i];
        if (wb == 0.0) continue;
        const double wf = total - wb;
        if (wf == 0.0) break;
        sb += (double)i * hist[i];
        const double mb = sb / wb, mf = (sum - sb) / wf;
        const double between = wb * wf * (mb - mf) * (mb - mf);
        if (between > best) { best = between; thr = i; }
    }
    return ((float)thr + 0.5f) / (float)(B - 1);
}

// after PhotoCraft (crates/algo/src/scancrop.rs morph)
static std::vector<uint8_t> scancropMorph(int w, int h, const std::vector<uint8_t>& m, int r, bool dilate) {
    auto pass = [&](const std::vector<uint8_t>& src, bool horiz) {
        std::vector<uint8_t> out((size_t)w * h, 0);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                bool acc = !dilate;
                for (int d = -r; d <= r; ++d) {
                    const int xx = horiz ? x + d : x;
                    const int yy = horiz ? y : y + d;
                    const bool v = (xx >= 0 && yy >= 0 && xx < w && yy < h) ? (src[(size_t)yy * w + xx] != 0) : false;
                    if (dilate) acc = acc || v; else acc = acc && v;
                }
                out[(size_t)y * w + x] = acc ? 1 : 0;
            }
        }
        return out;
    };
    return pass(pass(m, true), false);
}

// after PhotoCraft (crates/algo/src/scancrop.rs convex_hull)
static std::vector<std::array<double, 2>> scancropConvexHull(std::vector<std::array<double, 2>> pts) {
    std::sort(pts.begin(), pts.end(), [](const auto& a, const auto& b) {
        return a[0] < b[0] || (a[0] == b[0] && a[1] < b[1]);
    });
    pts.erase(std::unique(pts.begin(), pts.end()), pts.end());
    if (pts.size() < 3) return pts;
    auto cross = [](const std::array<double, 2>& o, const std::array<double, 2>& a, const std::array<double, 2>& b) {
        return (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0]);
    };
    std::vector<std::array<double, 2>> lower, upper;
    for (const auto& p : pts) {
        while (lower.size() >= 2 && cross(lower[lower.size() - 2], lower.back(), p) <= 0.0) lower.pop_back();
        lower.push_back(p);
    }
    for (auto it = pts.rbegin(); it != pts.rend(); ++it) {
        while (upper.size() >= 2 && cross(upper[upper.size() - 2], upper.back(), *it) <= 0.0) upper.pop_back();
        upper.push_back(*it);
    }
    lower.pop_back();
    upper.pop_back();
    lower.insert(lower.end(), upper.begin(), upper.end());
    return lower;
}

// after PhotoCraft (crates/algo/src/scancrop.rs min_rect)
static void scancropMinRect(const std::vector<std::array<double, 2>>& hull,
                            double outCenter[2], double& outW, double& outH, double& outAng) {
    double bestArea = std::numeric_limits<double>::max();
    double bestC[2] = {0.0, 0.0}, bestW = 0.0, bestH = 0.0, bestAng = 0.0;
    const size_t n = hull.size();
    for (size_t i = 0; i < n; ++i) {
        const auto& a = hull[i];
        const auto& b = hull[(i + 1) % n];
        const double th = std::atan2(b[1] - a[1], b[0] - a[0]);
        const double s = std::sin(th), c = std::cos(th);
        double x0 = std::numeric_limits<double>::max(), y0 = x0;
        double x1 = -x0, y1 = -x0;
        for (const auto& p : hull) {
            const double u = c * p[0] + s * p[1];
            const double v = -s * p[0] + c * p[1];
            x0 = std::min(x0, u); x1 = std::max(x1, u);
            y0 = std::min(y0, v); y1 = std::max(y1, v);
        }
        const double area = (x1 - x0) * (y1 - y0);
        if (area < bestArea) {
            bestArea = area;
            const double cu = (x0 + x1) * 0.5, cv = (y0 + y1) * 0.5;
            bestC[0] = c * cu - s * cv;
            bestC[1] = s * cu + c * cv;
            bestW = x1 - x0;
            bestH = y1 - y0;
            bestAng = th * 180.0 / 3.14159265358979323846;
        }
    }
    while (bestAng > 45.0) { bestAng -= 90.0; std::swap(bestW, bestH); }
    while (bestAng < -45.0) { bestAng += 90.0; std::swap(bestW, bestH); }
    outCenter[0] = bestC[0]; outCenter[1] = bestC[1];
    outW = bestW; outH = bestH; outAng = bestAng;
}

// after PhotoCraft (crates/algo/src/scancrop.rs find_photos)
std::vector<FoundPhoto> findScannedPhotos(int w, int h, const std::vector<std::array<float, 4>>& rgba) {
    std::vector<FoundPhoto> out;
    if (w < 8 || h < 8 || (int)rgba.size() < w * h) return out;
    const int k = std::max(1, (std::max(w, h) + 799) / 800);
    const int sw = (w + k - 1) / k, sh = (h + k - 1) / k;
    std::vector<std::array<float, 3>> smallPx((size_t)sw * sh, {0.0f, 0.0f, 0.0f});
    std::vector<uint32_t> cnt((size_t)sw * sh, 0);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const size_t idx = (size_t)(y / k) * sw + (x / k);
            const auto& p = rgba[(size_t)y * w + x];
            smallPx[idx][0] += p[0]; smallPx[idx][1] += p[1]; smallPx[idx][2] += p[2];
            cnt[idx] += 1;
        }
    }
    for (size_t i = 0; i < smallPx.size(); ++i) {
        const float inv = 1.0f / (float)std::max(1u, cnt[i]);
        smallPx[i][0] *= inv; smallPx[i][1] *= inv; smallPx[i][2] *= inv;
    }
    std::vector<std::array<float, 3>> border;
    border.reserve((size_t)(sw + sh) * 2);
    for (int x = 0; x < sw; ++x) { border.push_back(smallPx[x]); border.push_back(smallPx[(size_t)(sh - 1) * sw + x]); }
    for (int y = 0; y < sh; ++y) { border.push_back(smallPx[(size_t)y * sw]); border.push_back(smallPx[(size_t)y * sw + (sw - 1)]); }
    float bg[3] = {};
    for (int c = 0; c < 3; ++c) {
        std::vector<float> vals(border.size());
        for (size_t i = 0; i < border.size(); ++i) vals[i] = border[i][c];
        std::nth_element(vals.begin(), vals.begin() + vals.size() / 2, vals.end());
        bg[c] = vals[vals.size() / 2];
    }
    const float invSqrt3 = 1.0f / std::sqrt(3.0f);
    std::vector<float> dist(smallPx.size());
    for (size_t i = 0; i < smallPx.size(); ++i) {
        const float dr = smallPx[i][0] - bg[0], dg = smallPx[i][1] - bg[1], db = smallPx[i][2] - bg[2];
        dist[i] = std::sqrt(dr * dr + dg * dg + db * db) * invSqrt3;
    }
    const float thr = std::max(0.04f, scancropOtsu(dist));
    std::vector<uint8_t> mask(smallPx.size(), 0);
    for (size_t i = 0; i < dist.size(); ++i) mask[i] = dist[i] > thr ? 1 : 0;
    const int r = std::max(1, std::max(sw, sh) / 200);
    mask = scancropMorph(sw, sh, scancropMorph(sw, sh, mask, r, true), r, false);
    mask = scancropMorph(sw, sh, scancropMorph(sw, sh, mask, 1, false), 1, true);

    std::vector<uint32_t> label((size_t)sw * sh, UINT32_MAX);
    std::vector<std::vector<size_t>> comps;
    for (size_t s = 0; s < mask.size(); ++s) {
        if (!mask[s] || label[s] != UINT32_MAX) continue;
        const uint32_t id = (uint32_t)comps.size();
        std::vector<size_t> stk = {s}, px;
        label[s] = id;
        while (!stk.empty()) {
            const size_t cur = stk.back(); stk.pop_back();
            px.push_back(cur);
            const int x = (int)(cur % sw), y = (int)(cur / sw);
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    const int xx = x + dx, yy = y + dy;
                    if (xx < 0 || yy < 0 || xx >= sw || yy >= sh) continue;
                    const size_t j = (size_t)yy * sw + xx;
                    if (mask[j] && label[j] == UINT32_MAX) { label[j] = id; stk.push_back(j); }
                }
            }
        }
        comps.push_back(std::move(px));
    }

    const double total = (double)sw * sh;
    for (const auto& c : comps) {
        if ((double)c.size() <= total * 0.01) continue;
        std::vector<std::array<double, 2>> pts;
        for (size_t idx : c) {
            const int x = (int)(idx % sw), y = (int)(idx / sw);
            const bool edge = x == 0 || y == 0 || x + 1 == sw || y + 1 == sh ||
                              !mask[idx - 1] || !mask[idx + 1] || !mask[idx - sw] || !mask[idx + sw];
            if (!edge) continue;
            const double dx = (double)x * k, dy = (double)y * k, dk = (double)k;
            pts.push_back({dx, dy});
            pts.push_back({dx + dk, dy});
            pts.push_back({dx, dy + dk});
            pts.push_back({dx + dk, dy + dk});
        }
        const auto hull = scancropConvexHull(std::move(pts));
        if (hull.size() < 3) continue;
        FoundPhoto fp;
        scancropMinRect(hull, fp.center, fp.width, fp.height, fp.angle);
        const double inset = (double)k;
        fp.width = std::max(1.0, fp.width - 2.0 * inset);
        fp.height = std::max(1.0, fp.height - 2.0 * inset);
        fp.area = (double)c.size() / total;
        out.push_back(fp);
    }
    if (out.empty()) return out;
    double minSide = std::numeric_limits<double>::max();
    for (const auto& fp : out) minSide = std::min(minSide, std::min(fp.width, fp.height));
    const double band = std::max(1.0, minSide) / 3.0;
    std::sort(out.begin(), out.end(), [&](const FoundPhoto& a, const FoundPhoto& b) {
        const double ra = std::floor(a.center[1] / band), rb = std::floor(b.center[1] / band);
        if (ra != rb) return ra < rb;
        return a.center[0] < b.center[0];
    });
    return out;
}

static float catmullRomW(float t) {
    t = std::abs(t);
    if (t < 1.0f) return 1.5f * t * t * t - 2.5f * t * t + 1.0f;
    if (t < 2.0f) return -0.5f * t * t * t + 2.5f * t * t - 4.0f * t + 2.0f;
    return 0.0f;
}

static void sampleBicubicRGBA(const Image& img, double sx, double sy, uint8_t out[4]) {
    const int ix = (int)std::floor(sx - 0.5), iy = (int)std::floor(sy - 0.5);
    const float fx = (float)(sx - 0.5 - ix), fy = (float)(sy - 0.5 - iy);
    float acc[4] = {};
    for (int dy = -1; dy <= 2; ++dy) {
        const float wy = catmullRomW(dy - fy);
        const int yy = std::clamp(iy + dy, 0, img.h - 1);
        for (int dx = -1; dx <= 2; ++dx) {
            const float w = wy * catmullRomW(dx - fx);
            const int xx = std::clamp(ix + dx, 0, img.w - 1);
            const uint8_t* p = img.at(xx, yy);
            for (int c = 0; c < 4; ++c) acc[c] += p[c] * w;
        }
    }
    for (int c = 0; c < 3; ++c) out[c] = (uint8_t)std::clamp((int)std::lround(acc[c]), 0, 255);
    out[3] = 255;
}

// after PhotoCraft (crates/engine/src/cmd/photo_cmds.rs crop_and_straighten)
std::vector<Doc> cropAndStraightenDoc(const Doc& src, std::string& err) {
    std::vector<Doc> docs;
    Image flat(src.w, src.h);
    composite(src, flat, {0, 0, src.w, src.h}, false);
    const Rect area = src.hasSel() ? src.selBounds().clip(src.w, src.h) : Rect{0, 0, src.w, src.h};
    if (area.empty()) { err = "The selection is empty"; return docs; }
    const int aw = area.x1 - area.x0, ah = area.y1 - area.y0;
    std::vector<std::array<float, 4>> rgba((size_t)aw * ah);
    for (int y = 0; y < ah; ++y) {
        for (int x = 0; x < aw; ++x) {
            const uint8_t* p = flat.at(area.x0 + x, area.y0 + y);
            const float a = p[3] / 255.0f;
            rgba[(size_t)y * aw + x] = {
                (p[0] / 255.0f) * a + (1.0f - a),
                (p[1] / 255.0f) * a + (1.0f - a),
                (p[2] / 255.0f) * a + (1.0f - a),
                1.0f
            };
        }
    }
    auto found = findScannedPhotos(aw, ah, rgba);
    if (found.empty()) { err = "No photos found on a uniform background"; return docs; }
    for (size_t k = 0; k < found.size(); ++k) {
        auto fp = found[k];
        fp.center[0] += (double)area.x0;
        fp.center[1] += (double)area.y0;
        const int pw = std::max(1, (int)std::lround(fp.width));
        const int ph = std::max(1, (int)std::lround(fp.height));
        const double rad = fp.angle * 3.14159265358979323846 / 180.0;
        const double s = std::sin(rad), c = std::cos(rad);
        Doc nd = newDoc(pw, ph, true);
        nd.dpi = src.dpi;
        nd.layers[0].name = "Background";
        for (int y = 0; y < ph; ++y) {
            const double ly = (y + 0.5) - ph * 0.5;
            for (int x = 0; x < pw; ++x) {
                const double lx = (x + 0.5) - pw * 0.5;
                const double sx = fp.center[0] + c * lx - s * ly;
                const double sy = fp.center[1] + s * lx + c * ly;
                sampleBicubicRGBA(flat, sx, sy, nd.layers[0].img.at(x, y));
            }
        }
        docs.push_back(std::move(nd));
    }
    return docs;
}

// =================================================================================================
// 5. Automate > Fit Image, after PhotoCraft (crates/engine/src/cmd/file_cmds/processing.rs fit_image)
// =================================================================================================

bool fitImageDoc(Doc& d, int maxW, int maxH, bool dontEnlarge, int& outW, int& outH) {
    outW = d.w; outH = d.h;
    if (d.w <= 0 || d.h <= 0) return false;
    const double w = (double)d.w, h = (double)d.h;
    const double bw = maxW > 0 ? (double)maxW : w;
    const double bh = maxH > 0 ? (double)maxH : h;
    const double k = std::min(bw / w, bh / h);
    const int nw = std::max(1, (int)std::lround(w * k));
    const int nh = std::max(1, (int)std::lround(h * k));
    if ((k > 1.0 && dontEnlarge) || (nw == d.w && nh == d.h)) return false;
    resizeImage(d, nw, nh);
    outW = nw; outH = nh;
    return true;
}

// =================================================================================================
// 6. Automate > Contact Sheet II, after PhotoCraft (crates/engine/src/cmd/automate_cmds.rs)
// =================================================================================================

double unitsToPx(double v, const std::string& unit, double dpi) {
    if (unit == "cm") return v * dpi / 2.54;
    if (unit == "mm") return v * dpi / 25.4;
    if (unit == "px" || unit == "pixels") return v;
    return v * dpi;
}

static Image rotate90CwImage(const Image& src) {
    Image dst(src.h, src.w);
    for (int y = 0; y < src.h; ++y) {
        for (int x = 0; x < src.w; ++x) {
            memcpy(dst.at(src.h - 1 - y, x), src.at(x, y), 4);
        }
    }
    return dst;
}

static Image resizeImageSimple(const Image& src, int nw, int nh) {
    Image dst(nw, nh);
    const double sx = (double)src.w / (double)nw;
    const double sy = (double)src.h / (double)nh;
    for (int y = 0; y < nh; ++y) {
        const double fy = (y + 0.5) * sy;
        for (int x = 0; x < nw; ++x) {
            const double fx = (x + 0.5) * sx;
            sampleBicubicRGBA(src, fx, fy, dst.at(x, y));
            // Keep source alpha accurately via bilinear lookup
            const int ix = std::clamp((int)std::floor(fx - 0.5), 0, src.w - 1);
            const int iy = std::clamp((int)std::floor(fy - 0.5), 0, src.h - 1);
            const int ix1 = std::clamp(ix + 1, 0, src.w - 1);
            const int iy1 = std::clamp(iy + 1, 0, src.h - 1);
            const float tx = std::clamp((float)(fx - 0.5 - ix), 0.0f, 1.0f);
            const float ty = std::clamp((float)(fy - 0.5 - iy), 0.0f, 1.0f);
            const float a00 = src.at(ix, iy)[3], a10 = src.at(ix1, iy)[3];
            const float a01 = src.at(ix, iy1)[3], a11 = src.at(ix1, iy1)[3];
            const float a = (a00 * (1 - tx) + a10 * tx) * (1 - ty) + (a01 * (1 - tx) + a11 * tx) * ty;
            dst.at(x, y)[3] = (uint8_t)std::clamp((int)std::lround(a), 0, 255);
        }
    }
    return dst;
}

// after PhotoCraft (crates/engine/src/cmd/automate_cmds.rs contact_sheet)
std::vector<Doc> buildContactSheet(const std::vector<std::string>& files, const ContactSheetOpts& opts,
                                   std::vector<std::string>& errors) {
    std::vector<Doc> pages;
    if (files.empty()) return pages;
    const int pw = std::clamp(opts.widthPx, 16, 16384);
    const int ph = std::clamp(opts.heightPx, 16, 16384);
    const int cols = std::clamp(opts.columns, 1, 100);
    const int rows = std::clamp(opts.rows, 1, 100);
    const double gap = std::max(2.0, std::min(pw, ph) * 0.014);
    const double hs = opts.autoSpacing ? gap : std::max(0.0, (double)opts.hSpacingPx);
    const double vs = opts.autoSpacing ? gap : std::max(0.0, (double)opts.vSpacingPx);
    const double captionPx = opts.caption ? std::max(14.0, (double)opts.fontSize * 1.5) : 0.0;
    const double cellW = std::max(1.0, ((double)pw - (double)(cols + 1) * hs) / (double)cols);
    const double cellH = std::max(1.0, ((double)ph - (double)(rows + 1) * vs) / (double)rows);
    const double boxH = std::max(1.0, cellH - captionPx);
    const size_t perPage = (size_t)cols * (size_t)rows;

    for (size_t start = 0; start < files.size(); start += perPage) {
        Doc sheet = newDoc(pw, ph, true);
        sheet.dpi = std::clamp(opts.dpi, 1.0f, 10000.0f);
        const size_t end = std::min(files.size(), start + perPage);
        for (size_t idx = start; idx < end; ++idx) {
            const int k = (int)(idx - start);
            const int c = opts.acrossFirst ? (k % cols) : (k / rows);
            const int r = opts.acrossFirst ? (k / cols) : (k % rows);
            const double x0 = hs + (double)c * (cellW + hs);
            const double y0 = vs + (double)r * (cellH + vs);
            Image src; std::string err;
            if (!loadImage(files[idx], src, err)) {
                errors.push_back(files[idx] + ": " + err);
                continue;
            }
            auto fitScale = [&](int w, int h) { return std::min(cellW / std::max(1, w), boxH / std::max(1, h)); };
            if (opts.rotateForBestFit && fitScale(src.h, src.w) > fitScale(src.w, src.h) * 1.001) {
                src = rotate90CwImage(src);
            }
            const double sc = fitScale(src.w, src.h);
            const int tw = std::max(1, (int)std::lround(src.w * sc));
            const int th = std::max(1, (int)std::lround(src.h * sc));
            Image thumb = resizeImageSimple(src, tw, th);
            const std::string stem = u8path(files[idx]).stem().u8string();
            Layer l;
            l.name = stem;
            l.img = std::move(thumb);
            l.x = (int)std::lround(x0 + (cellW - tw) * 0.5);
            l.y = (int)std::lround(y0 + (boxH - th) * 0.5);
            addLayer(sheet, std::move(l));
            if (opts.caption) {
                Text tx;
                tx.str = stem;
                tx.size = std::clamp(opts.fontSize, 8.0f, 72.0f);
                tx.x = (float)(x0 + cellW * 0.5);
                tx.y = (float)(y0 + boxH + std::max(2.0, (captionPx - tx.size) * 0.25));
                tx.align = 1; // center
                Fill f; f.kind = FILL_SOLID; f.colour[0] = f.colour[1] = f.colour[2] = 0.0f;
                addTextLayer(sheet, tx, f);
            }
        }
        if (opts.flatten) flatten(sheet);
        pages.push_back(std::move(sheet));
    }
    return pages;
}

// =================================================================================================
// 7. Export > Layers to Files, after PhotoCraft (crates/engine/src/cmd/file_cmds/export.rs)
// =================================================================================================

static bool saveImageFormat(const Doc& one, const std::string& path, const std::string& fmtLower, int jpgQuality, std::string& err) {
    if (fmtLower == "chimera") return saveProject(one, path, err);
    if (fmtLower == "jpg" || fmtLower == "jpeg") {
        Image flat(one.w, one.h);
        composite(one, flat, {0, 0, one.w, one.h}, false);
        std::vector<uint8_t> rgb((size_t)flat.w * flat.h * 3);
        for (size_t i = 0; i < (size_t)flat.w * flat.h; ++i) {
            const uint8_t* p = &flat.px[i * 4];
            const float a = p[3] / 255.0f;
            rgb[i * 3 + 0] = (uint8_t)std::clamp((int)std::lround(p[0] * a + 255.0f * (1.0f - a)), 0, 255);
            rgb[i * 3 + 1] = (uint8_t)std::clamp((int)std::lround(p[1] * a + 255.0f * (1.0f - a)), 0, 255);
            rgb[i * 3 + 2] = (uint8_t)std::clamp((int)std::lround(p[2] * a + 255.0f * (1.0f - a)), 0, 255);
        }
        std::vector<uint8_t> buf;
        if (!stbi_write_jpg_to_func(vecWriter, &buf, flat.w, flat.h, 3, rgb.data(), std::clamp(jpgQuality, 1, 100))) {
            err = "JPEG encode failed"; return false;
        }
        return writeBinaryFile(path, buf.data(), buf.size());
    }
    if (fmtLower == "bmp") {
        Image flat(one.w, one.h);
        composite(one, flat, {0, 0, one.w, one.h}, false);
        std::vector<uint8_t> buf;
        if (!stbi_write_bmp_to_func(vecWriter, &buf, flat.w, flat.h, 4, flat.px.data())) { err = "BMP encode failed"; return false; }
        return writeBinaryFile(path, buf.data(), buf.size());
    }
    return saveImage(one, path, err);
}

// after PhotoCraft (crates/engine/src/cmd/file_cmds/export.rs export_layers_report_with)
bool exportLayersToFiles(const Doc& d, const LayerExportOpts& opts, LayerExportReport& report, std::string& err) {
    report = {};
    const std::string fmt = toLowerAscii(opts.format.empty() ? "png" : opts.format);
    if (opts.dir.empty()) { err = "Missing output directory"; return false; }
    std::error_code ec;
    fs::create_directories(u8path(opts.dir), ec);
    const std::string basePrefix = sanitizeFilename(opts.prefix.empty()
        ? (d.path.empty() ? std::string("Untitled") : u8path(d.path).stem().u8string())
        : opts.prefix);
    int exportIdx = 0;
    for (int li = (int)d.layers.size() - 1; li >= 0; --li) {
        const Layer& l = d.layers[li];
        const bool shown = layerShown(d, li);
        if (opts.visibleOnly && !shown) {
            report.skipped.push_back({li, l.name, "hidden by visibleOnly"});
            continue;
        }
        const int num = exportIdx++;
        if (l.isAdjust()) {
            report.skipped.push_back({li, l.name, "adjustment layer has no pixels of its own"});
            continue;
        }
        Doc one;
        one.w = d.w; one.h = d.h; one.dpi = d.dpi; one.light = d.light;
        Layer only = l;
        only.visible = true; only.clip = false; only.groupId = 0;
        one.layers.push_back(std::move(only));
        one.active = 0;
        if (opts.trim) {
            Image comp(one.w, one.h);
            composite(one, comp, {0, 0, one.w, one.h}, false);
            int x0 = one.w, y0 = one.h, x1 = 0, y1 = 0;
            for (int y = 0; y < comp.h; ++y) {
                for (int x = 0; x < comp.w; ++x) {
                    if (comp.at(x, y)[3] > 0) {
                        x0 = std::min(x0, x); y0 = std::min(y0, y);
                        x1 = std::max(x1, x + 1); y1 = std::max(y1, y + 1);
                    }
                }
            }
            if (x1 > x0 && y1 > y0 && (x0 > 0 || y0 > 0 || x1 < one.w || y1 < one.h)) {
                Doc trimmed = newDoc(x1 - x0, y1 - y0, false);
                trimmed.dpi = one.dpi;
                trimmed.layers[0].img = Image(x1 - x0, y1 - y0);
                for (int y = 0; y < trimmed.h; ++y) {
                    memcpy(trimmed.layers[0].img.at(0, y), comp.at(x0, y0 + y), (size_t)trimmed.w * 4);
                }
                one = std::move(trimmed);
            }
        }
        char numBuf[16];
        snprintf(numBuf, sizeof numBuf, "%04d", num);
        const std::string fname = basePrefix + "_" + numBuf + "_" + sanitizeFilename(l.name) + "." + fmt;
        const std::string full = (u8path(opts.dir) / u8path(fname)).u8string();
        if (!saveImageFormat(one, full, fmt, opts.jpgQuality, err)) return false;
        report.files.push_back(full);
    }
    return true;
}

// =================================================================================================
// 8. Export > Artboards to PDF, after PhotoCraft (crates/engine/src/cmd/artboard_cmds.rs raster_pdf)
// =================================================================================================

std::vector<uint8_t> rasterPdf(const std::vector<PdfPage>& pages) {
    std::vector<uint8_t> out;
    auto pushStr = [&](const std::string& s) { out.insert(out.end(), s.begin(), s.end()); };
    const uint8_t hdr[] = {'%', 'P', 'D', 'F', '-', '1', '.', '4', '\n', '%', 0xe2, 0xe3, 0xcf, 0xd3, '\n'};
    out.insert(out.end(), std::begin(hdr), std::end(hdr));
    std::vector<size_t> offsets;
    auto addObj = [&](const uint8_t* data, size_t len) {
        offsets.push_back(out.size());
        pushStr(std::to_string(offsets.size()) + " 0 obj\n");
        out.insert(out.end(), data, data + len);
        pushStr("\nendobj\n");
    };
    auto addObjStr = [&](const std::string& body) { addObj((const uint8_t*)body.data(), body.size()); };
    std::string kids;
    for (size_t i = 0; i < pages.size(); ++i) {
        if (i) kids += " ";
        kids += std::to_string(3 + i * 3) + " 0 R";
    }
    addObjStr("<< /Type /Catalog /Pages 2 0 R >>");
    addObjStr("<< /Type /Pages /Kids [" + kids + "] /Count " + std::to_string(pages.size()) + " >>");
    for (size_t i = 0; i < pages.size(); ++i) {
        const PdfPage& pg = pages[i];
        const double k = 72.0 / std::max(1.0, (double)pg.dpi);
        const double pw = pg.w * k, ph = pg.h * k;
        const size_t contentsId = 4 + i * 3, imageId = 5 + i * 3;
        char pageBuf[256];
        snprintf(pageBuf, sizeof pageBuf,
                 "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 %.3f %.3f] /Resources << /XObject << /Im0 %zu 0 R >> >> /Contents %zu 0 R >>",
                 pw, ph, imageId, contentsId);
        addObjStr(pageBuf);
        char streamBuf[128];
        snprintf(streamBuf, sizeof streamBuf, "q %.3f 0 0 %.3f 0 0 cm /Im0 Do Q", pw, ph);
        const std::string st(streamBuf);
        addObjStr("<< /Length " + std::to_string(st.size()) + " >>\nstream\n" + st + "\nendstream");
        std::string imgHdr = "<< /Type /XObject /Subtype /Image /Width " + std::to_string(pg.w) +
                             " /Height " + std::to_string(pg.h) +
                             " /ColorSpace /DeviceRGB /BitsPerComponent 8 /Filter /DCTDecode /Length " +
                             std::to_string(pg.jpeg.size()) + " >>\nstream\n";
        std::vector<uint8_t> imgObj(imgHdr.begin(), imgHdr.end());
        imgObj.insert(imgObj.end(), pg.jpeg.begin(), pg.jpeg.end());
        const char* tail = "\nendstream";
        imgObj.insert(imgObj.end(), tail, tail + strlen(tail));
        addObj(imgObj.data(), imgObj.size());
    }
    const size_t xref = out.size();
    pushStr("xref\n0 " + std::to_string(offsets.size() + 1) + "\n0000000000 65535 f \n");
    for (size_t o : offsets) {
        char line[32];
        snprintf(line, sizeof line, "%010zu 00000 n \n", o);
        pushStr(line);
    }
    pushStr("trailer\n<< /Size " + std::to_string(offsets.size() + 1) + " /Root 1 0 R >>\nstartxref\n" +
            std::to_string(xref) + "\n%%EOF\n");
    return out;
}

// after PhotoCraft (crates/engine/src/cmd/artboard_cmds.rs chosen_artboards): top of Layers panel first
static std::vector<int> chosenArtboardIndices(const Doc& d, const std::vector<int>& filter) {
    std::vector<int> out;
    for (int i = (int)d.artboards.size() - 1; i >= 0; --i) {
        if (filter.empty() || std::find(filter.begin(), filter.end(), i) != filter.end()) out.push_back(i);
    }
    return out;
}

// after PhotoCraft (crates/engine/src/cmd/artboard_cmds.rs artboards_to_files)
bool exportArtboardsToFiles(const Doc& d, const ArtboardExportOpts& opts, std::vector<std::string>& outFiles, std::string& err) {
    outFiles.clear();
    if (d.artboards.empty()) { err = "The document has no artboards"; return false; }
    if (opts.dir.empty()) { err = "Missing output directory"; return false; }
    std::string fmt = toLowerAscii(opts.format.empty() ? "png" : opts.format);
    if (!fmt.empty() && fmt[0] == '.') fmt.erase(fmt.begin());
    const auto chosen = chosenArtboardIndices(d, opts.indices);
    if (chosen.empty()) { err = "No matching artboards"; return false; }
    // Build all single-artboard docs before writing so a failure leaves no partial set behind
    std::vector<std::pair<int, Doc>> docs;
    docs.reserve(chosen.size());
    for (int bi : chosen) {
        Doc one;
        if (!makeArtboardDocument(d, bi, one)) {
            err = "Could not build artboard document for " + d.artboards[bi].name;
            return false;
        }
        docs.push_back({bi, std::move(one)});
    }
    std::error_code ec;
    fs::create_directories(u8path(opts.dir), ec);
    if (ec) { err = "Could not create output folder"; return false; }
    std::string prefix = opts.prefix;
    if (prefix.empty() && opts.useDocPrefix) {
        prefix = d.path.empty() ? std::string("Untitled") : u8path(d.path).stem().u8string();
    }
    const std::string cleanPrefix = prefix.empty() ? std::string() : sanitizeFilename(prefix);
    for (size_t i = 0; i < docs.size(); ++i) {
        const int bi = docs[i].first;
        const Doc& one = docs[i].second;
        char numBuf[16];
        snprintf(numBuf, sizeof numBuf, "%04zu", i);
        const std::string cleanName = sanitizeFilename(d.artboards[bi].name);
        const std::string fname = cleanPrefix.empty()
            ? (std::string(numBuf) + "_" + cleanName + "." + fmt)
            : (cleanPrefix + "_" + numBuf + "_" + cleanName + "." + fmt);
        const std::string full = (u8path(opts.dir) / u8path(fname)).u8string();
        if (fmt == "psd" || fmt == "psb") {
            if (!saveImageFormat(one, full, fmt, opts.jpgQuality, err)) return false;
        } else {
            Image img;
            if (!renderArtboard(d, d.artboards[bi].groupId, img) || img.w <= 0 || img.h <= 0) {
                err = "Could not render artboard " + d.artboards[bi].name;
                return false;
            }
            Doc flat = newDoc(img.w, img.h, false);
            flat.dpi = d.dpi;
            flat.layers[0].img = std::move(img);
            if (!saveImageFormat(flat, full, fmt, opts.jpgQuality, err)) return false;
        }
        outFiles.push_back(full);
    }
    return true;
}

bool exportArtboardsToPdf(const Doc& d, const std::string& path, int jpgQuality, int& pageCount, std::string& err,
                          const std::vector<int>& indices) {
    pageCount = 0;
    if (d.artboards.empty()) { err = "The document has no artboards"; return false; }
    const auto chosen = chosenArtboardIndices(d, indices);
    if (chosen.empty()) { err = "No matching artboards"; return false; }
    std::vector<PdfPage> pages;
    for (int bi : chosen) {
        const Artboard& ab = d.artboards[bi];
        Image img;
        if (!renderArtboard(d, ab.groupId, img) || img.w <= 0 || img.h <= 0) continue;
        std::vector<uint8_t> rgb((size_t)img.w * img.h * 3);
        for (size_t i = 0; i < (size_t)img.w * img.h; ++i) {
            const uint8_t* p = &img.px[i * 4];
            const float a = p[3] / 255.0f;
            rgb[i * 3 + 0] = (uint8_t)std::clamp((int)std::lround(p[0] * a + 255.0f * (1.0f - a)), 0, 255);
            rgb[i * 3 + 1] = (uint8_t)std::clamp((int)std::lround(p[1] * a + 255.0f * (1.0f - a)), 0, 255);
            rgb[i * 3 + 2] = (uint8_t)std::clamp((int)std::lround(p[2] * a + 255.0f * (1.0f - a)), 0, 255);
        }
        PdfPage pg;
        pg.w = img.w; pg.h = img.h; pg.dpi = d.dpi;
        if (!stbi_write_jpg_to_func(vecWriter, &pg.jpeg, img.w, img.h, 3, rgb.data(), std::clamp(jpgQuality, 1, 100))) {
            err = "JPEG encode failed for artboard " + ab.name;
            return false;
        }
        pages.push_back(std::move(pg));
    }
    if (pages.empty()) { err = "No artboards could be rendered"; return false; }
    const auto pdf = rasterPdf(pages);
    if (!writeBinaryFile(path, pdf.data(), pdf.size())) { err = "Cannot write " + path; return false; }
    pageCount = (int)pages.size();
    return true;
}

// =================================================================================================
// 9. Export > Color Lookup Tables (.cube), after PhotoCraft (crates/engine/src/cmd/file_cmds/export.rs)
// =================================================================================================

bool bakeCubeLut(const Doc& d, int gridSize, const std::string& title, std::string& outCube, int& layerCount, std::string& err) {
    const int n = std::clamp(gridSize, 2, 65);
    std::vector<const Layer*> adjs;
    for (int i = 0; i < (int)d.layers.size(); ++i) {
        if (layerShown(d, i) && d.layers[i].isAdjust()) adjs.push_back(&d.layers[i]);
    }
    if (adjs.empty()) { err = "No visible adjustment layers to export"; return false; }
    std::vector<AdjPrepared*> preps;
    preps.reserve(adjs.size());
    for (const Layer* l : adjs) preps.push_back(adjPrepare(l->adj));

    std::string cleanTitle = title.empty() ? "Chimera LUT" : title;
    std::replace(cleanTitle.begin(), cleanTitle.end(), '"', '\'');
    std::ostringstream ss;
    ss << "TITLE \"" << cleanTitle << "\"\n"
       << "# Created by Chimera\n"
       << "LUT_3D_SIZE " << n << "\n"
       << "DOMAIN_MIN 0.0 0.0 0.0\n"
       << "DOMAIN_MAX 1.0 1.0 1.0\n";
    const float step = 1.0f / (float)(n - 1);
    char line[64];
    // .cube order: red changes fastest, then green, then blue.
    for (int b = 0; b < n; ++b) {
        for (int g = 0; g < n; ++g) {
            for (int r = 0; r < n; ++r) {
                float rgb[3] = {r * step, g * step, b * step};
                for (size_t i = 0; i < adjs.size(); ++i) {
                    float orig[3] = {rgb[0], rgb[1], rgb[2]};
                    adjApply(adjs[i]->adj, preps[i], rgb, b * n + r, g);
                    const float op = std::clamp(adjs[i]->opacity, 0.0f, 1.0f);
                    if (op < 1.0f) {
                        for (int c = 0; c < 3; ++c) rgb[c] = orig[c] + (rgb[c] - orig[c]) * op;
                    }
                }
                snprintf(line, sizeof line, "%.6f %.6f %.6f\n",
                         std::clamp(rgb[0], 0.0f, 1.0f),
                         std::clamp(rgb[1], 0.0f, 1.0f),
                         std::clamp(rgb[2], 0.0f, 1.0f));
                ss << line;
            }
        }
    }
    for (AdjPrepared* p : preps) adjFree(p);
    outCube = ss.str();
    layerCount = (int)adjs.size();
    return true;
}

// =================================================================================================
// 10. Export > Paths to Illustrator (.ai), after PhotoCraft (crates/engine/src/cmd/print_cmds.rs)
// =================================================================================================

static std::string psCommentText(const std::string& s) {
    std::string out = s;
    for (char& c : out) if ((unsigned char)c < 32) c = ' ';
    return out;
}

bool pathsToAi(const Doc& d, const std::string& which, std::string& outAi, int& pathCount, std::string& err) {
    const double dpi = std::max(1.0, (double)d.dpi);
    const double k = 72.0 / dpi;
    const double w = (double)d.w * k, h = (double)d.h * k;
    std::vector<std::pair<std::string, const BezierPath*>> chosen;
    if (which == "all" || which.empty()) {
        for (const auto& p : d.paths) chosen.push_back({p.name, &p.path});
        if (!d.workPath.empty()) chosen.push_back({"Work Path", &d.workPath});
    } else if (which == "work") {
        if (!d.workPath.empty()) chosen.push_back({"Work Path", &d.workPath});
    } else {
        for (const auto& p : d.paths) if (p.name == which) chosen.push_back({p.name, &p.path});
    }
    std::string docName = d.path.empty() ? "Untitled" : u8path(d.path).filename().u8string();
    for (char& c : docName) if (c == '(' || c == ')') c = '_';
    std::ostringstream ss;
    ss << std::fixed << std::setprecision(4);
    ss << "%!PS-Adobe-2.0 EPSF-1.2\n%%Creator: Chimera\n"
       << "%%Title: (" << psCommentText(docName) << ")\n"
       << "%%BoundingBox: 0 0 " << (long long)std::ceil(w) << " " << (long long)std::ceil(h) << "\n"
       << "%%HiResBoundingBox: 0 0 " << w << " " << h << "\n"
       << "%AI3_Cropmarks: 0 0 " << w << " " << h << "\n"
       << "%%DocumentProcessColors: Black\n%%EndComments\n%%EndProlog\n%%BeginSetup\n%%EndSetup\n";
    auto ptX = [&](double x) { return x * k; };
    auto ptY = [&](double y) { return h - y * k; };
    pathCount = 0;
    for (const auto& entry : chosen) {
        std::vector<const Subpath*> subs;
        for (const Subpath& sp : *entry.second) if (!sp.knots.empty()) subs.push_back(&sp);
        if (subs.empty()) continue;
        ++pathCount;
        ss << "%%Note: " << psCommentText(entry.first) << "\n";
        const bool compound = subs.size() > 1;
        if (compound) ss << "*u\n";
        for (const Subpath* sp : subs) {
            ss << ptX(sp->knots[0].ax) << " " << ptY(sp->knots[0].ay) << " m\n";
            const size_t n = sp->knots.size();
            const size_t segs = sp->closed ? n : (n > 1 ? n - 1 : 0);
            for (size_t i = 0; i < segs; ++i) {
                const Knot& a = sp->knots[i];
                const Knot& b = sp->knots[(i + 1) % n];
                const bool straight = (a.ox == a.ax && a.oy == a.ay && b.ix == b.ax && b.iy == b.ay);
                if (straight) {
                    ss << ptX(b.ax) << " " << ptY(b.ay) << " L\n";
                } else {
                    ss << ptX(a.ox) << " " << ptY(a.oy) << " "
                       << ptX(b.ix) << " " << ptY(b.iy) << " "
                       << ptX(b.ax) << " " << ptY(b.ay) << " C\n";
                }
            }
            ss << (sp->closed ? "n\n" : "N\n");
        }
        if (compound) ss << "*U\n";
    }
    ss << "%%PageTrailer\n%%Trailer\n%%EOF\n";
    if (pathCount == 0) { err = "No paths to export"; return false; }
    outAi = ss.str();
    return true;
}

// =================================================================================================
// 11. Export > Save for Web (Legacy) & Export As, after PhotoCraft (crates/engine/src/cmd/web_cmds/*)
// =================================================================================================

Image quantizeMedianCut(const Image& src, int maxColors, bool dither) {
    const int K = std::clamp(maxColors, 2, 256);
    struct Entry { uint8_t r, g, b; };
    std::vector<Entry> samples;
    samples.reserve((size_t)src.w * src.h);
    const int step = std::max(1, (int)std::sqrt((double)src.w * src.h / 65536.0));
    for (int y = 0; y < src.h; y += step) {
        for (int x = 0; x < src.w; x += step) {
            const uint8_t* p = src.at(x, y);
            if (p[3] > 16) samples.push_back({p[0], p[1], p[2]});
        }
    }
    if (samples.empty()) samples.push_back({0, 0, 0});
    struct Box { size_t a, b; int range; int axis; };
    auto makeBox = [&](size_t a, size_t b) {
        int mn[3] = {255, 255, 255}, mx[3] = {0, 0, 0};
        for (size_t i = a; i < b; ++i) {
            mn[0] = std::min<int>(mn[0], samples[i].r); mx[0] = std::max<int>(mx[0], samples[i].r);
            mn[1] = std::min<int>(mn[1], samples[i].g); mx[1] = std::max<int>(mx[1], samples[i].g);
            mn[2] = std::min<int>(mn[2], samples[i].b); mx[2] = std::max<int>(mx[2], samples[i].b);
        }
        int r0 = mx[0] - mn[0], r1 = mx[1] - mn[1], r2 = mx[2] - mn[2];
        int axis = r0 >= r1 && r0 >= r2 ? 0 : (r1 >= r2 ? 1 : 2);
        return Box{a, b, std::max({r0, r1, r2}), axis};
    };
    std::vector<Box> boxes = {makeBox(0, samples.size())};
    while ((int)boxes.size() < K) {
        int best = -1, bestRange = 0;
        for (int i = 0; i < (int)boxes.size(); ++i) {
            if (boxes[i].b - boxes[i].a >= 2 && boxes[i].range > bestRange) { best = i; bestRange = boxes[i].range; }
        }
        if (best < 0) break;
        Box bx = boxes[best];
        const size_t mid = (bx.a + bx.b) / 2;
        std::nth_element(samples.begin() + bx.a, samples.begin() + mid, samples.begin() + bx.b,
                         [&](const Entry& u, const Entry& v) {
                             return bx.axis == 0 ? u.r < v.r : (bx.axis == 1 ? u.g < v.g : u.b < v.b);
                         });
        boxes[best] = makeBox(bx.a, mid);
        boxes.push_back(makeBox(mid, bx.b));
    }
    std::vector<std::array<int, 3>> pal;
    pal.reserve(boxes.size());
    for (const Box& bx : boxes) {
        long long sr = 0, sg = 0, sb = 0;
        const size_t cnt = std::max<size_t>(1, bx.b - bx.a);
        for (size_t i = bx.a; i < bx.b; ++i) { sr += samples[i].r; sg += samples[i].g; sb += samples[i].b; }
        pal.push_back({(int)(sr / cnt), (int)(sg / cnt), (int)(sb / cnt)});
    }
    Image out(src.w, src.h);
    std::vector<float> errBuf((size_t)src.w * src.h * 3, 0.0f);
    for (int y = 0; y < src.h; ++y) {
        for (int x = 0; x < src.w; ++x) {
            const uint8_t* sp = src.at(x, y);
            uint8_t* dp = out.at(x, y);
            if (sp[3] <= 16) { dp[0] = dp[1] = dp[2] = dp[3] = 0; continue; }
            const size_t ei = ((size_t)y * src.w + x) * 3;
            const int r = std::clamp((int)std::lround(sp[0] + errBuf[ei + 0]), 0, 255);
            const int g = std::clamp((int)std::lround(sp[1] + errBuf[ei + 1]), 0, 255);
            const int b = std::clamp((int)std::lround(sp[2] + errBuf[ei + 2]), 0, 255);
            int bestIdx = 0, bestDist = INT_MAX;
            for (int i = 0; i < (int)pal.size(); ++i) {
                const int dr = r - pal[i][0], dg = g - pal[i][1], db = b - pal[i][2];
                const int dd = dr * dr + dg * dg + db * db;
                if (dd < bestDist) { bestDist = dd; bestIdx = i; }
            }
            dp[0] = (uint8_t)pal[bestIdx][0];
            dp[1] = (uint8_t)pal[bestIdx][1];
            dp[2] = (uint8_t)pal[bestIdx][2];
            dp[3] = 255;
            if (dither) {
                const float er = (float)(r - pal[bestIdx][0]);
                const float eg = (float)(g - pal[bestIdx][1]);
                const float eb = (float)(b - pal[bestIdx][2]);
                auto pushErr = [&](int nx, int ny, float w) {
                    if (nx < 0 || ny < 0 || nx >= src.w || ny >= src.h) return;
                    const size_t ni = ((size_t)ny * src.w + nx) * 3;
                    errBuf[ni + 0] += er * w; errBuf[ni + 1] += eg * w; errBuf[ni + 2] += eb * w;
                };
                pushErr(x + 1, y, 7.0f / 16.0f);
                pushErr(x - 1, y + 1, 3.0f / 16.0f);
                pushErr(x, y + 1, 5.0f / 16.0f);
                pushErr(x + 1, y + 1, 1.0f / 16.0f);
            }
        }
    }
    return out;
}

// after PhotoCraft (crates/engine/src/cmd/web_cmds/save_web.rs html_table)
std::string htmlSliceTable(const std::string& title, int w, int h,
                           const std::vector<std::pair<Rect, std::string>>& cells) {
    std::vector<int> xs, ys;
    for (const auto& c : cells) { xs.push_back(c.first.x0); xs.push_back(c.first.x1); ys.push_back(c.first.y0); ys.push_back(c.first.y1); }
    std::sort(xs.begin(), xs.end()); xs.erase(std::unique(xs.begin(), xs.end()), xs.end());
    std::sort(ys.begin(), ys.end()); ys.erase(std::unique(ys.begin(), ys.end()), ys.end());
    const size_t nc = xs.size() > 1 ? xs.size() - 1 : 0;
    const size_t nr = ys.size() > 1 ? ys.size() - 1 : 0;
    auto colOf = [&](int x) { return (size_t)(std::lower_bound(xs.begin(), xs.end(), x) - xs.begin()); };
    auto rowOf = [&](int y) { return (size_t)(std::lower_bound(ys.begin(), ys.end(), y) - ys.begin()); };
    std::vector<uint8_t> taken(nc * nr, 0);
    std::vector<std::vector<std::pair<size_t, std::string>>> byRow(nr);
    for (const auto& c : cells) {
        const size_t c0 = colOf(c.first.x0), c1 = colOf(c.first.x1);
        const size_t r0 = rowOf(c.first.y0), r1 = rowOf(c.first.y1);
        bool overlap = false;
        for (size_t j = r0; j < r1 && !overlap; ++j)
            for (size_t i = c0; i < c1; ++i)
                if (j * nc + i < taken.size() && taken[j * nc + i]) { overlap = true; break; }
        if (overlap || r0 >= nr) continue;
        for (size_t j = r0; j < r1; ++j)
            for (size_t i = c0; i < c1; ++i)
                if (j * nc + i < taken.size()) taken[j * nc + i] = 1;
        std::ostringstream td;
        td << "\t\t<td";
        if (c1 - c0 > 1) td << " colspan=\"" << (c1 - c0) << "\"";
        if (r1 - r0 > 1) td << " rowspan=\"" << (r1 - r0) << "\"";
        td << "><img src=\"" << xmlEscape(c.second) << "\" width=\"" << (c.first.x1 - c.first.x0)
           << "\" height=\"" << (c.first.y1 - c.first.y0) << "\" alt=\"\"></td>\n";
        byRow[r0].push_back({c0, td.str()});
    }
    const std::string tEsc = xmlEscape(title);
    std::ostringstream ss;
    ss << "<html>\n<head>\n<title>" << tEsc << "</title>\n<meta http-equiv=\"Content-Type\" content=\"text/html; charset=utf-8\">\n</head>\n"
       << "<body bgcolor=\"#FFFFFF\" leftmargin=\"0\" topmargin=\"0\" marginwidth=\"0\" marginheight=\"0\">\n"
       << "<!-- Save for Web Slices (" << tEsc << ") -->\n"
       << "<table id=\"Table_01\" width=\"" << w << "\" height=\"" << h << "\" border=\"0\" cellpadding=\"0\" cellspacing=\"0\">\n";
    for (auto& row : byRow) {
        std::sort(row.begin(), row.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        ss << "\t<tr>\n";
        for (const auto& cell : row) ss << cell.second;
        ss << "\t</tr>\n";
    }
    ss << "</table>\n<!-- End Save for Web Slices -->\n</body>\n</html>\n";
    return ss.str();
}

bool saveForWebEncode(const Doc& d, const SaveForWebOpts& opts, SaveForWebResult& res, std::string& err) {
    res = {};
    Image flat(d.w, d.h);
    composite(d, flat, {0, 0, d.w, d.h}, false);
    const float sc = std::clamp(opts.scalePct, 1.0f, 400.0f) * 0.01f;
    const int nw = std::max(1, (int)std::lround(d.w * sc));
    const int nh = std::max(1, (int)std::lround(d.h * sc));
    Image work = (nw == d.w && nh == d.h) ? std::move(flat) : resizeImageSimple(flat, nw, nh);
    const bool flattenMatte = (!opts.transparency) || (opts.format == 2);
    if (flattenMatte) {
        for (int y = 0; y < work.h; ++y) {
            for (int x = 0; x < work.w; ++x) {
                uint8_t* p = work.at(x, y);
                const float a = p[3] / 255.0f;
                for (int c = 0; c < 3; ++c) {
                    p[c] = (uint8_t)std::clamp((int)std::lround(p[c] * a + opts.matte[c] * (1.0f - a)), 0, 255);
                }
                p[3] = 255;
            }
        }
    }
    res.outW = work.w; res.outH = work.h;
    if (opts.format == 1) {
        work = quantizeMedianCut(work, opts.colors, opts.dither);
        if (!stbi_write_png_to_func(vecWriter, &res.bytes, work.w, work.h, 4, work.px.data(), work.w * 4)) {
            err = "PNG-8 encode failed"; return false;
        }
        res.preview = std::move(work);
        return true;
    }
    if (opts.format == 2) {
        std::vector<uint8_t> rgb((size_t)work.w * work.h * 3);
        for (size_t i = 0; i < (size_t)work.w * work.h; ++i) {
            rgb[i * 3 + 0] = work.px[i * 4 + 0];
            rgb[i * 3 + 1] = work.px[i * 4 + 1];
            rgb[i * 3 + 2] = work.px[i * 4 + 2];
        }
        if (!stbi_write_jpg_to_func(vecWriter, &res.bytes, work.w, work.h, 3, rgb.data(), std::clamp(opts.quality, 1, 100))) {
            err = "JPEG encode failed"; return false;
        }
        int dw = 0, dh = 0, dc = 0;
        uint8_t* dec = stbi_load_from_memory(res.bytes.data(), (int)res.bytes.size(), &dw, &dh, &dc, 4);
        if (dec) {
            res.preview = Image(dw, dh);
            memcpy(res.preview.px.data(), dec, res.preview.px.size());
            stbi_image_free(dec);
        } else {
            res.preview = std::move(work);
        }
        return true;
    }
    if (opts.format == 3) {
        if (!stbi_write_bmp_to_func(vecWriter, &res.bytes, work.w, work.h, 4, work.px.data())) {
            err = "BMP encode failed"; return false;
        }
        res.preview = std::move(work);
        return true;
    }
    if (opts.format == 4) {
        if (!stbi_write_tga_to_func(vecWriter, &res.bytes, work.w, work.h, 4, work.px.data())) {
            err = "TGA encode failed"; return false;
        }
        res.preview = std::move(work);
        return true;
    }
    // PNG-24
    if (!stbi_write_png_to_func(vecWriter, &res.bytes, work.w, work.h, 4, work.px.data(), work.w * 4)) {
        err = "PNG encode failed"; return false;
    }
    res.preview = std::move(work);
    return true;
}

bool exportDocAs(const Doc& d, const std::string& path, float scalePct, int jpgQuality, std::string& err) {
    Doc copy = d;
    const float sc = std::clamp(scalePct, 1.0f, 400.0f) * 0.01f;
    const int nw = std::max(1, (int)std::lround(d.w * sc));
    const int nh = std::max(1, (int)std::lround(d.h * sc));
    if (nw != d.w || nh != d.h) resizeImage(copy, nw, nh);
    std::string ext = toLowerAscii(u8path(path).extension().u8string());
    if (!ext.empty() && ext[0] == '.') ext.erase(ext.begin());
    return saveImageFormat(copy, path, ext, jpgQuality, err);
}

// =================================================================================================
// 12. Scripts, after PhotoCraft (crates/engine/src/cmd/file_cmds/processing.rs & extra_cmds.rs)
// =================================================================================================

static bool isPixelLayerEmpty(const Layer& l) {
    if (l.isAdjust() || l.isFill() || l.isShape() || l.isText() || l.isSmart) return false;
    for (size_t i = 3; i < l.img.px.size(); i += 4) if (l.img.px[i] > 0) return false;
    return true;
}

// after PhotoCraft (crates/engine/src/cmd/extra_cmds.rs delete_empty_layers)
int deleteAllEmptyLayers(Doc& d) {
    int removed = 0;
    for (int i = (int)d.layers.size() - 1; i >= 0 && d.layers.size() > 1; --i) {
        if (isPixelLayerEmpty(d.layers[i])) {
            d.layers.erase(d.layers.begin() + i);
            ++removed;
            if (d.active >= (int)d.layers.size()) d.active = (int)d.layers.size() - 1;
            else if (i < d.active) --d.active;
        }
    }
    d.active = std::clamp(d.active, 0, std::max(0, (int)d.layers.size() - 1));
    return removed;
}

// after PhotoCraft (crates/engine/src/cmd/file_cmds/processing.rs flatten_all_effects)
int flattenAllLayerEffects(Doc& d) {
    int count = 0;
    for (Layer& l : d.layers) {
        if (l.isAdjust() || !layerHasEffects(l)) continue;
        rasterizeLayerStyle(d, l);
        ++count;
    }
    return count;
}

// after PhotoCraft (crates/engine/src/cmd/file_cmds/processing.rs flatten_all_masks)
int flattenAllMasks(Doc& d, int& skipped) {
    int count = 0;
    skipped = 0;
    const int savedActive = d.active;
    for (int i = 0; i < (int)d.layers.size(); ++i) {
        Layer& l = d.layers[i];
        const bool masked = (l.hasMask && l.maskOn) || l.hasVectorMask;
        if (!masked) continue;
        if (l.isAdjust() || l.isFill() || l.isShape() || l.isText() || l.isSmart) {
            ++skipped;
            continue;
        }
        d.active = i;
        if (l.hasVectorMask) {
            if (l.vectorMaskOn) {
                for (int y = 0; y < l.img.h; ++y) {
                    for (int x = 0; x < l.img.w; ++x) {
                        const uint8_t vm = l.vectorMaskAt(l.x + x, l.y + y);
                        uint8_t* p = l.img.at(x, y);
                        p[3] = (uint8_t)((p[3] * vm + 127) / 255);
                    }
                }
            }
            l.hasVectorMask = false;
            l.vectorMaskPath.clear();
            l.vectorMaskRaster.clear();
        }
        if (l.hasMask) applyMask(d);
        ++count;
    }
    d.active = std::clamp(savedActive, 0, std::max(0, (int)d.layers.size() - 1));
    return count;
}

// after PhotoCraft (crates/engine/src/cmd/file_cmds/processing.rs load_files_into_stack)
bool loadFilesIntoStack(const std::vector<std::string>& paths, bool align, bool makeSmart, Doc& out, std::string& err) {
    if (paths.empty()) { err = "No files to load"; return false; }
    std::vector<std::pair<std::string, Image>> loaded;
    int maxW = 1, maxH = 1;
    for (const auto& p : paths) {
        Image img; std::string e;
        if (!loadImage(p, img, e)) { err = p + ": " + e; return false; }
        maxW = std::max(maxW, img.w);
        maxH = std::max(maxH, img.h);
        loaded.push_back({u8path(p).filename().u8string(), std::move(img)});
    }
    out = Doc();
    out.w = maxW; out.h = maxH; out.dpi = 72.0f;
    for (auto& item : loaded) {
        Layer l;
        l.name = item.first;
        l.img = std::move(item.second);
        out.layers.push_back(std::move(l));
    }
    out.active = (int)out.layers.size() - 1;
    if (align && out.layers.size() >= 2) {
        std::vector<int> indices(out.layers.size());
        std::iota(indices.begin(), indices.end(), 0);
        Merge::AutoAlignOpts ao;
        ao.projection = Merge::Layout::Auto;
        Merge::AutoAlignResult ares;
        Merge::autoAlignLayers(out, indices, ao, ares, err);
    }
    if (makeSmart && !out.layers.empty()) {
        for (int i = 0; i < (int)out.layers.size(); ++i) convertLayerForSmartFilters(out, i);
    }
    return true;
}

// after PhotoCraft (crates/engine/src/cmd/file_cmds/processing.rs image_processor)
ImageProcessorReport runImageProcessor(const ImageProcessorOpts& opts) {
    ImageProcessorReport rep;
    if (opts.outputDir.empty()) { rep.errors.push_back("Missing output folder"); return rep; }
    std::error_code ec;
    fs::create_directories(u8path(opts.outputDir), ec);
    const std::string fmt = toLowerAscii(opts.format.empty() ? "jpg" : opts.format);
    for (const auto& p : opts.inputPaths) {
        Doc d; std::string err;
        if (!openDoc(p, d, err)) { rep.errors.push_back(p + ": " + err); continue; }
        if (opts.resize && (opts.maxW > 0 || opts.maxH > 0)) {
            int ow = 0, oh = 0;
            fitImageDoc(d, opts.maxW, opts.maxH, true, ow, oh);
        }
        const std::string outName = sanitizeFilename(u8path(p).stem().u8string()) + "." + fmt;
        const std::string outPath = (u8path(opts.outputDir) / u8path(outName)).u8string();
        if (!saveImageFormat(d, outPath, fmt, opts.jpgQuality, err)) {
            rep.errors.push_back(p + ": " + err);
            continue;
        }
        rep.files.push_back(outPath);
    }
    return rep;
}

// =================================================================================================
// 13. Package, after PhotoCraft (crates/engine/src/cmd/print_cmds.rs package)
// =================================================================================================

bool packageDocument(const Doc& d, const std::string& folder, PackageReport& report, std::string& err) {
    report = {};
    if (folder.empty()) { err = "Missing target folder"; return false; }
    std::error_code ec;
    const fs::path root = u8path(folder);
    fs::create_directories(root, ec);
    if (ec) { err = "Cannot create folder " + folder; return false; }
    Doc copy = d;
    const fs::path linksDir = root / "Links";
    for (Layer& l : copy.layers) {
        if (l.smartLinkedPath.empty()) continue;
        const fs::path srcPath = u8path(l.smartLinkedPath);
        if (!fs::exists(srcPath, ec) || !fs::is_regular_file(srcPath, ec)) {
            report.missingLinks.push_back(l.smartLinkedPath);
            continue;
        }
        fs::create_directories(linksDir, ec);
        fs::path dst = linksDir / srcPath.filename();
        int n = 2;
        while (fs::exists(dst, ec)) {
            dst = linksDir / (srcPath.stem().u8string() + "_" + std::to_string(n++) + srcPath.extension().u8string());
        }
        if (fs::copy_file(srcPath, dst, fs::copy_options::none, ec)) {
            report.copiedLinks.push_back(dst.u8string());
            l.smartLinkedPath = (fs::path("Links") / dst.filename()).u8string();
        } else {
            report.missingLinks.push_back(l.smartLinkedPath);
        }
    }
    const std::string base = sanitizeFilename(d.path.empty() ? "Untitled" : u8path(d.path).stem().u8string());
    report.projectPath = (root / (base + ".chimera")).u8string();
    return saveProject(copy, report.projectPath, err);
}

} // namespace MenuFile
