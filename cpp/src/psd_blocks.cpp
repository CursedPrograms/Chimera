// Chimera - PSD tagged blocks, resources, effects, adjustments, paths, comps, artboards, text and slices.
// Ported from PhotoCraft (github.com/storytold/photocraft, crates/io/src/{effects_map,adjust_map,blocks,comps_map,
// vector_map,slices_map,channel_map}.rs, crates/psd/src/{path,metadata,slices}.rs, crates/text/src/{engine_data,psd}.rs,
// MIT OR Apache-2.0).

#include "psd.h"
#include "blend.h"
#include "lutfile.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <unordered_map>

namespace Psd {

namespace {

inline uint16_t rd16(const uint8_t* d, size_t len, size_t at, bool& ok) {
    if (at + 2 > len) { ok = false; return 0; }
    return uint16_t((uint16_t(d[at]) << 8) | uint16_t(d[at + 1]));
}
inline int16_t rdi16(const uint8_t* d, size_t len, size_t at, bool& ok) {
    return static_cast<int16_t>(rd16(d, len, at, ok));
}
inline uint32_t rd32(const uint8_t* d, size_t len, size_t at, bool& ok) {
    if (at + 4 > len) { ok = false; return 0; }
    return (uint32_t(d[at]) << 24) | (uint32_t(d[at + 1]) << 16) | (uint32_t(d[at + 2]) << 8) | uint32_t(d[at + 3]);
}
inline float rdf32(const uint8_t* d, size_t len, size_t at, bool& ok) {
    const uint32_t bits = rd32(d, len, at, ok);
    float v = 0.0f;
    std::memcpy(&v, &bits, 4);
    return v;
}
inline double rdf64(const uint8_t* d, size_t len, size_t at, bool& ok) {
    if (at + 8 > len) { ok = false; return 0.0; }
    const uint64_t hi = rd32(d, len, at, ok);
    const uint64_t lo = rd32(d, len, at + 4, ok);
    const uint64_t bits = (hi << 32) | lo;
    double v = 0.0;
    std::memcpy(&v, &bits, 8);
    return v;
}

inline std::optional<double> dNum(const Value* v) {
    if (!v) return std::nullopt;
    switch (v->kind) {
        case Value::Double: return std::isfinite(v->dbl) ? std::optional<double>(v->dbl) : std::nullopt;
        case Value::UnitFloat: return std::isfinite(v->dbl) ? std::optional<double>(v->dbl) : std::nullopt;
        case Value::Integer: return double(v->i32);
        case Value::LargeInteger: return double(v->i64);
        default: return std::nullopt;
    }
}

inline std::optional<int64_t> dInt(const Descriptor& d, const char* key) {
    const Value* v = d.get(key);
    if (!v) return std::nullopt;
    switch (v->kind) {
        case Value::Integer: return int64_t(v->i32);
        case Value::LargeInteger: return v->i64;
        case Value::Double:
        case Value::UnitFloat: return std::isfinite(v->dbl) ? std::optional<int64_t>(int64_t(std::llround(v->dbl))) : std::nullopt;
        default: return std::nullopt;
    }
}

inline bool dBool(const Descriptor& d, const char* key, bool defVal = false) {
    const Value* v = d.get(key);
    if (v && v->kind == Value::Boolean) return v->boolean;
    return defVal;
}

inline const Descriptor* dDesc(const Descriptor& d, const char* key) {
    const Value* v = d.get(key);
    if (v && (v->kind == Value::DescriptorObj || v->kind == Value::GlobalObject) && v->desc) return v->desc.get();
    return nullptr;
}

inline std::optional<std::string> dEnum(const Descriptor& d, const char* key) {
    const Value* v = d.get(key);
    if (v && v->kind == Value::Enumerated) return v->enumValue.asString();
    return std::nullopt;
}

inline std::optional<std::string> dText(const Descriptor& d, const char* key) {
    const Value* v = d.get(key);
    if (v && v->kind == Value::Text) return v->text.toStringLossy();
    return std::nullopt;
}

inline float dF(const Descriptor& d, const char* key, float defVal) {
    if (auto v = dNum(d.get(key))) return float(*v);
    return defVal;
}

inline float dPct(const Descriptor& d, const char* key, float defVal) {
    return dF(d, key, defVal * 100.0f) / 100.0f;
}

inline Value unitF(const char u[4], float v) {
    return Value::makeUnitFloat(u, double(v));
}

inline uint16_t q255(float v) {
    return uint16_t(std::round(std::clamp(v, 0.0f, 1.0f) * 255.0f));
}
inline int16_t clampI16(float v) {
    return int16_t(std::clamp(std::round(v), -32768.0f, 32767.0f));
}

static bool parsePrefixDesc(const uint8_t* data, size_t len, Descriptor& out) {
    VersionedDescriptor vd;
    size_t used = 0;
    if (VersionedDescriptor::parsePrefix(data, len, vd, used)) return false;
    out = std::move(vd.descriptor);
    return true;
}

inline float remEuclid(float a, float b) {
    float r = std::fmod(a, b);
    if (r < 0.0f) r += b;
    return r;
}

} // namespace

// ---- Color & Gradient descriptor helpers (after PhotoCraft channel_map.rs & blocks.rs) ----

// after PhotoCraft (crates/io/src/channel_map.rs hsb_to_rgb)
std::array<float, 3> hsbToRgb(float hDeg, float s, float v) {
    const float h = std::isfinite(hDeg) ? (remEuclid(hDeg, 360.0f) / 60.0f) : 0.0f;
    s = std::clamp(s, 0.0f, 1.0f);
    v = std::clamp(v, 0.0f, 1.0f);
    const int hi = int(std::floor(h));
    const float f = h - float(hi);
    const float p = v * (1.0f - s);
    const float q = v * (1.0f - s * f);
    const float t = v * (1.0f - s * (1.0f - f));
    switch (hi) {
        case 0: return {v, t, p};
        case 1: return {q, v, p};
        case 2: return {p, v, t};
        case 3: return {p, q, v};
        case 4: return {t, p, v};
        default: return {v, p, q};
    }
}

// after PhotoCraft (crates/io/src/channel_map.rs decode_known_color)
std::optional<std::array<float, 3>> decodeKnownColor(uint16_t space, const std::array<uint16_t, 4>& c) {
    auto n = [](uint16_t v) { return float(v) / 65535.0f; };
    switch (space) {
        case 0: return std::array<float, 3>{n(c[0]), n(c[1]), n(c[2])}; // RGB
        case 1: return hsbToRgb(n(c[0]) * 360.0f, n(c[1]), n(c[2]));     // HSB
        case 2: { // CMYK stored inverted (65535 = no ink)
            const float k = n(c[3]);
            return std::array<float, 3>{n(c[0]) * k, n(c[1]) * k, n(c[2]) * k};
        }
        case 7: { // Lab
            const float L = float((std::min)(c[0], uint16_t(10000))) / 10000.0f;
            const float a = float(static_cast<int16_t>(c[1])) / 100.0f;
            const float b = float(static_cast<int16_t>(c[2])) / 100.0f;
            return labToSrgb({L, (a + 128.0f) / 255.0f, (b + 128.0f) / 255.0f});
        }
        case 8: { // Grayscale (0 = white, 10000 = black)
            const float v = 1.0f - float((std::min)(c[0], uint16_t(10000))) / 10000.0f;
            return std::array<float, 3>{v, v, v};
        }
        default: return std::nullopt;
    }
}

// after PhotoCraft (crates/io/src/blocks.rs color_from_desc)
std::optional<std::array<float, 3>> colorFromDesc(const Descriptor& d) {
    auto g = [&](const char* k) -> std::optional<float> {
        if (auto v = dNum(d.get(k))) return float(*v);
        return std::nullopt;
    };
    const std::string cid = d.classId.asString();
    if (d.get("redFloat")) {
        auto r = g("redFloat"), gr = g("greenFloat"), b = g("blueFloat");
        if (r && gr && b) return std::array<float, 3>{std::clamp(*r, 0.0f, 1.0f), std::clamp(*gr, 0.0f, 1.0f), std::clamp(*b, 0.0f, 1.0f)};
    }
    if (cid == "RGBC") {
        auto r = g("Rd  "), gr = g("Grn "), b = g("Bl  ");
        if (r && gr && b) return std::array<float, 3>{std::clamp(*r / 255.0f, 0.0f, 1.0f), std::clamp(*gr / 255.0f, 0.0f, 1.0f), std::clamp(*b / 255.0f, 0.0f, 1.0f)};
    }
    if (cid == "CMYC") {
        auto c = g("Cyn "), m = g("Mgnt"), y = g("Ylw "), k = g("Blck");
        if (c && m && y && k) {
            const float kf = 1.0f - std::clamp(*k / 100.0f, 0.0f, 1.0f);
            return std::array<float, 3>{(1.0f - std::clamp(*c / 100.0f, 0.0f, 1.0f)) * kf,
                                        (1.0f - std::clamp(*m / 100.0f, 0.0f, 1.0f)) * kf,
                                        (1.0f - std::clamp(*y / 100.0f, 0.0f, 1.0f)) * kf};
        }
    }
    if (cid == "Grsc") {
        if (auto gry = g("Gry ")) {
            const float v = std::clamp(1.0f - *gry / 100.0f, 0.0f, 1.0f);
            return std::array<float, 3>{v, v, v};
        }
    }
    if (cid == "LbCl") {
        auto l = g("Lmnc"), a = g("A   "), b = g("B   ");
        if (l && a && b) return labToSrgb({*l / 100.0f, (*a + 128.0f) / 255.0f, (*b + 128.0f) / 255.0f});
    }
    if (cid == "HSBC") {
        auto h = g("H   "), s = g("Strt"), br = g("Brgh");
        if (h && s && br) return hsbToRgb(*h, *s / 100.0f, *br / 100.0f);
    }
    auto r = g("Rd  "), gr = g("Grn "), b = g("Bl  ");
    if (r && gr && b) return std::array<float, 3>{std::clamp(*r / 255.0f, 0.0f, 1.0f), std::clamp(*gr / 255.0f, 0.0f, 1.0f), std::clamp(*b / 255.0f, 0.0f, 1.0f)};
    return std::nullopt;
}

Descriptor colorToDesc(const float rgb[3]) {
    Descriptor d = Descriptor::make("RGBC");
    d.with("Rd  ", Value::makeDouble(double(std::clamp(rgb[0], 0.0f, 1.0f)) * 255.0))
     .with("Grn ", Value::makeDouble(double(std::clamp(rgb[1], 0.0f, 1.0f)) * 255.0))
     .with("Bl  ", Value::makeDouble(double(std::clamp(rgb[2], 0.0f, 1.0f)) * 255.0));
    return d;
}

static int gradientStyleFromDesc(const Descriptor& d) {
    auto s = dEnum(d, "Type");
    if (!s) return FXG_LINEAR;
    if (*s == "Rdl ") return FXG_RADIAL;
    if (*s == "Angl") return FXG_ANGLE;
    if (*s == "Rflc") return FXG_REFLECTED;
    if (*s == "Dmnd") return FXG_DIAMOND;
    return FXG_LINEAR;
}

static Value gradientStyleValue(int style) {
    const char* v = "Lnr ";
    switch (style) {
        case FXG_RADIAL: v = "Rdl "; break;
        case FXG_ANGLE: v = "Angl"; break;
        case FXG_REFLECTED: v = "Rflc"; break;
        case FXG_DIAMOND: v = "Dmnd"; break;
        default: v = "Lnr "; break;
    }
    return Value::makeEnum("GrdT", v);
}

static FxGradient parseFxGradient(const Descriptor& d) {
    FxGradient g;
    g.style = gradientStyleFromDesc(d);
    g.angle = dF(d, "Angl", 90.0f);
    g.scale = dPct(d, "Scl ", 1.0f);
    g.reverse = dBool(d, "Rvrs", false);
    g.align = dBool(d, "Algn", true);
    if (const Descriptor* off = dDesc(d, "Ofst")) {
        g.offset[0] = dPct(*off, "Hrzn", 0.0f);
        g.offset[1] = dPct(*off, "Vrtc", 0.0f);
    }
    if (const Descriptor* grd = dDesc(d, "Grad")) {
        struct CStop { float t; std::array<float, 3> c; };
        std::vector<CStop> cstops;
        if (const Value* clrs = grd->get("Clrs"); clrs && clrs->kind == Value::List) {
            for (const auto& it : clrs->list) {
                if (it.kind == Value::DescriptorObj && it.desc) {
                    const float loc = dF(*it.desc, "Lctn", 0.0f) / 4096.0f;
                    const Descriptor* cd = dDesc(*it.desc, "Clr ");
                    if (cd) if (auto col = colorFromDesc(*cd)) cstops.push_back({std::clamp(loc, 0.0f, 1.0f), *col});
                }
            }
        }
        std::stable_sort(cstops.begin(), cstops.end(), [](const CStop& a, const CStop& b) { return a.t < b.t; });
        if (!cstops.empty()) {
            g.stops.clear();
            for (const auto& s : cstops) {
                g.stops.push_back(s.t);
                g.stops.push_back(s.c[0]);
                g.stops.push_back(s.c[1]);
                g.stops.push_back(s.c[2]);
            }
        }
        struct OStop { float t; float a; };
        std::vector<OStop> ostops;
        if (const Value* trns = grd->get("Trns"); trns && trns->kind == Value::List) {
            for (const auto& it : trns->list) {
                if (it.kind == Value::DescriptorObj && it.desc) {
                    const float loc = dF(*it.desc, "Lctn", 0.0f) / 4096.0f;
                    const float op = dPct(*it.desc, "Opct", 1.0f);
                    ostops.push_back({std::clamp(loc, 0.0f, 1.0f), std::clamp(op, 0.0f, 1.0f)});
                }
            }
        }
        std::stable_sort(ostops.begin(), ostops.end(), [](const OStop& a, const OStop& b) { return a.t < b.t; });
        bool allOpaque = true;
        for (const auto& o : ostops) if (o.a < 1.0f - 1e-4f) allOpaque = false;
        if (!ostops.empty() && !allOpaque) {
            g.opacity.clear();
            for (const auto& o : ostops) { g.opacity.push_back(o.t); g.opacity.push_back(o.a); }
        }
    }
    return g;
}

static Descriptor writeGradientDesc(const std::vector<float>& stops, const std::vector<float>& opacity) {
    std::vector<Value> clrs;
    for (size_t i = 0; i + 3 < stops.size(); i += 4) {
        const float rgb[3] = {stops[i + 1], stops[i + 2], stops[i + 3]};
        Descriptor s = Descriptor::make("Clrt");
        s.with("Clr ", Value::makeDesc(colorToDesc(rgb)))
         .with("Type", Value::makeEnum("Clry", "UsrS"))
         .with("Lctn", Value::makeInt(int32_t(std::round(std::clamp(stops[i], 0.0f, 1.0f) * 4096.0f))))
         .with("Mdpn", Value::makeInt(50));
        clrs.push_back(Value::makeDesc(s));
    }
    std::vector<Value> trns;
    if (!opacity.empty()) {
        for (size_t i = 0; i + 1 < opacity.size(); i += 2) {
            Descriptor s = Descriptor::make("TrnS");
            s.with("Opct", unitF("#Prc", opacity[i + 1] * 100.0f))
             .with("Lctn", Value::makeInt(int32_t(std::round(std::clamp(opacity[i], 0.0f, 1.0f) * 4096.0f))))
             .with("Mdpn", Value::makeInt(50));
            trns.push_back(Value::makeDesc(s));
        }
    } else {
        for (int loc : {0, 4096}) {
            Descriptor s = Descriptor::make("TrnS");
            s.with("Opct", unitF("#Prc", 100.0f)).with("Lctn", Value::makeInt(loc)).with("Mdpn", Value::makeInt(50));
            trns.push_back(Value::makeDesc(s));
        }
    }
    Descriptor d = Descriptor::make("Grdn");
    d.with("Nm  ", Value::makeText(UnicodeString::fromUtf8Nul("Custom")))
     .with("GrdF", Value::makeEnum("GrdF", "CstS"))
     .with("Intr", Value::makeDouble(0.0))
     .with("Clrs", Value::makeList(std::move(clrs)))
     .with("Trns", Value::makeList(std::move(trns)));
    return d;
}

// ---- Blend If (after PhotoCraft crates/io/src/blocks.rs) ----

void applyBlendIfFromRanges(const BlendingRanges& br, Layer& l) {
    // Reset to default full ranges first
    for (int ch = 0; ch < 4; ++ch) {
        l.blendIf[ch][0][0] = 0; l.blendIf[ch][0][1] = 0; l.blendIf[ch][0][2] = 255; l.blendIf[ch][0][3] = 255;
        l.blendIf[ch][1][0] = 0; l.blendIf[ch][1][1] = 0; l.blendIf[ch][1][2] = 255; l.blendIf[ch][1][3] = 255;
    }
    const auto rs = br.ranges();
    const size_t n = (std::min)(rs.size(), size_t(4));
    for (size_t ch = 0; ch < n; ++ch) {
        for (int k = 0; k < 4; ++k) {
            l.blendIf[ch][0][k] = rs[ch].source[k];
            l.blendIf[ch][1][k] = rs[ch].dest[k];
        }
    }
}

BlendingRanges rangesFromLayerBlendIf(const Layer& l, size_t channels) {
    const size_t n = (std::max)(channels + 1, size_t(4));
    BlendingRanges br;
    br.data.reserve(n * 8);
    for (size_t ch = 0; ch < n; ++ch) {
        if (ch < 4) {
            for (int k = 0; k < 4; ++k) br.data.push_back(l.blendIf[ch][0][k]);
            for (int k = 0; k < 4; ++k) br.data.push_back(l.blendIf[ch][1][k]);
        } else {
            static const uint8_t kFull[8] = {0, 0, 255, 255, 0, 0, 255, 255};
            br.data.insert(br.data.end(), kFull, kFull + 8);
        }
    }
    return br;
}

// ---- Layer Effects lfx2 / lrFX (after PhotoCraft crates/io/src/effects_map.rs) ----
namespace {

struct FxBlendPair { int chimera; const char* code; const char* longName; };
const FxBlendPair kFxBlends[27] = {
    {BM_Normal,       "Nrml", "normal"},
    {BM_Dissolve,     "Dslv", "dissolve"},
    {BM_Darken,       "Drkn", "darken"},
    {BM_Multiply,     "Mltp", "multiply"},
    {BM_ColorBurn,    "CBrn", "colorBurn"},
    {BM_LinearBurn,   "linearBurn", "linearBurn"},
    {BM_DarkerColor,  "darkerColor", "darkerColor"},
    {BM_Lighten,      "Lghn", "lighten"},
    {BM_Screen,       "Scrn", "screen"},
    {BM_ColorDodge,   "CDdg", "colorDodge"},
    {BM_LinearDodge,  "linearDodge", "linearDodge"},
    {BM_LighterColor, "lighterColor", "lighterColor"},
    {BM_Overlay,      "Ovrl", "overlay"},
    {BM_SoftLight,    "SftL", "softLight"},
    {BM_HardLight,    "HrdL", "hardLight"},
    {BM_VividLight,   "vividLight", "vividLight"},
    {BM_LinearLight,  "linearLight", "linearLight"},
    {BM_PinLight,     "pinLight", "pinLight"},
    {BM_HardMix,      "hardMix", "hardMix"},
    {BM_Difference,   "Dfrn", "difference"},
    {BM_Exclusion,    "Xclu", "exclusion"},
    {BM_Subtract,     "blendSubtraction", "blendSubtraction"},
    {BM_Divide,       "blendDivide", "blendDivide"},
    {BM_Hue,          "H   ", "hue"},
    {BM_Saturation,   "Strt", "saturation"},
    {BM_Color,        "Clr ", "color"},
    {BM_Luminosity,   "Lmns", "luminosity"},
};

int fxBlendFromId(const std::string& id, int defMode) {
    for (const auto& p : kFxBlends) {
        if (id == p.code || id == p.longName) return p.chimera;
    }
    if (id.size() == 4) {
        std::array<uint8_t, 4> k{uint8_t(id[0]), uint8_t(id[1]), uint8_t(id[2]), uint8_t(id[3])};
        const auto bm = PsdBlendMode::fromKey(k);
        if (bm.kind != BlendModeKind::Unknown) return psdBlendToChimera(bm);
    }
    return defMode;
}

Value fxBlendValue(int mode) {
    for (const auto& p : kFxBlends) {
        if (p.chimera == mode) return Value::makeEnum("BlnM", p.code);
    }
    return Value::makeEnum("BlnM", "Nrml");
}

int fxBlendOf(const Descriptor& d, const char* key, int defMode) {
    if (auto e = dEnum(d, key)) return fxBlendFromId(*e, defMode);
    return defMode;
}

FxContour parseFxContour(const Descriptor& d, const char* key) {
    FxContour out;
    const Descriptor* c = dDesc(d, key);
    if (!c) return out;
    std::string nm = dText(*c, "Nm  ").value_or("");
    std::vector<float> xy;
    std::vector<uint8_t> corners;
    bool anyCorner = false;
    if (const Value* crv = c->get("Crv "); crv && crv->kind == Value::List) {
        for (const auto& it : crv->list) {
            if (it.kind == Value::DescriptorObj && it.desc) {
                xy.push_back(dF(*it.desc, "Hrzn", 0.0f) / 255.0f);
                xy.push_back(dF(*it.desc, "Vrtc", 0.0f) / 255.0f);
                const bool corner = (it.desc->get("Cnty") && it.desc->get("Cnty")->kind == Value::Boolean && !it.desc->get("Cnty")->boolean);
                corners.push_back(corner ? 1 : 0);
                if (corner) anyCorner = true;
            }
        }
    }
    if (!anyCorner) corners.clear();
    const bool isLin = (xy.size() == 4 && xy[0] == 0.0f && xy[1] == 0.0f && xy[2] == 1.0f && xy[3] == 1.0f);
    if (xy.empty() || (isLin && (nm.empty() || nm == "Linear"))) return out;
    out.name = nm.empty() ? "Custom" : nm;
    out.xy = std::move(xy);
    out.corners = std::move(corners);
    return out;
}

// after PhotoCraft (crates/io/src/effects_map.rs psd_contour_points / contour_value): cap at 16 points (#9556)
Value writeFxContour(const FxContour& c) {
    constexpr size_t MAX_PTS = 16;
    std::vector<std::pair<float, float>> pts;
    if (c.linear()) {
        pts = {{0.0f, 0.0f}, {1.0f, 1.0f}};
    } else {
        for (size_t i = 0; i + 1 < c.xy.size(); i += 2) pts.push_back({c.xy[i], c.xy[i + 1]});
    }
    std::vector<size_t> kept;
    if (pts.size() <= MAX_PTS) {
        for (size_t i = 0; i < pts.size(); ++i) kept.push_back(i);
    } else {
        kept = {0, pts.size() - 1};
        while (kept.size() < MAX_PTS) {
            float bestOff = -1.0f;
            size_t bestIdx = 0;
            for (size_t w = 0; w + 1 < kept.size(); ++w) {
                const size_t a = kept[w], b = kept[w + 1];
                const float span = pts[b].first - pts[a].first;
                for (size_t i = a + 1; i < b; ++i) {
                    const float t = (span != 0.0f && std::isfinite(span)) ? (pts[i].first - pts[a].first) / span : 0.0f;
                    const float off = std::fabs(pts[i].second - (pts[a].second + t * (pts[b].second - pts[a].second)));
                    if (std::isfinite(off) && off > bestOff) { bestOff = off; bestIdx = i; }
                }
            }
            if (bestOff < 0.0f) break;
            auto it = std::lower_bound(kept.begin(), kept.end(), bestIdx);
            kept.insert(it, bestIdx);
        }
    }
    std::vector<Value> list;
    for (size_t i : kept) {
        Descriptor p = Descriptor::make("CrPt");
        p.with("Hrzn", Value::makeDouble(double(pts[i].first) * 255.0))
         .with("Vrtc", Value::makeDouble(double(pts[i].second) * 255.0));
        if (i < c.corners.size() && c.corners[i]) p.with("Cnty", Value::makeBool(false));
        list.push_back(Value::makeDesc(p));
    }
    Descriptor shpc = Descriptor::make("ShpC");
    shpc.with("Nm  ", Value::makeText(UnicodeString::fromUtf8Nul(c.name.empty() ? "Linear" : c.name)))
        .with("Crv ", Value::makeList(std::move(list)));
    return Value::makeDesc(shpc);
}

void setColor(float dst[3], const Descriptor& d, const char* key, const float def[3]) {
    if (const Descriptor* cd = dDesc(d, key)) {
        if (auto c = colorFromDesc(*cd)) { dst[0] = (*c)[0]; dst[1] = (*c)[1]; dst[2] = (*c)[2]; return; }
    }
    dst[0] = def[0]; dst[1] = def[1]; dst[2] = def[2];
}

std::optional<LayerEffect> parseOneFx(const char* key, const Descriptor& d) {
    if (d.get("present") && d.get("present")->kind == Value::Boolean && !d.get("present")->boolean) return std::nullopt;
    static constexpr float kBlack[3] = {0, 0, 0};
    static constexpr float kWhite[3] = {1, 1, 1};

    if (std::strcmp(key, "DrSh") == 0 || std::strcmp(key, "IrSh") == 0) {
        const bool inner = (key[0] == 'I');
        LayerEffect e = defaultEffect(inner ? FX_INNER_SHADOW : FX_DROP_SHADOW);
        e.enabled = dBool(d, "enab", true);
        e.blend = fxBlendOf(d, "Md  ", BM_Multiply);
        e.opacity = dPct(d, "Opct", 0.75f);
        setColor(e.color, d, "Clr ", kBlack);
        e.angle = dF(d, "lagl", 120.0f);
        e.globalLight = dBool(d, "uglg", true);
        e.distance = dF(d, "Dstn", 5.0f);
        e.spread = dPct(d, "Ckmt", 0.0f);
        e.size = dF(d, "blur", 5.0f);
        e.contour = parseFxContour(d, "TrnS");
        e.antiAlias = dBool(d, "AntA", false);
        e.noise = dPct(d, "Nose", 0.0f);
        e.knocksOut = !inner && dBool(d, "layerConceals", true);
        return e;
    }
    if (std::strcmp(key, "OrGl") == 0 || std::strcmp(key, "IrGl") == 0) {
        const bool inner = (key[0] == 'I');
        LayerEffect e = defaultEffect(inner ? FX_INNER_GLOW : FX_OUTER_GLOW);
        e.enabled = dBool(d, "enab", true);
        e.blend = fxBlendOf(d, "Md  ", BM_Screen);
        e.opacity = dPct(d, "Opct", 0.75f);
        if (d.get("Grad")) {
            e.paint = FXP_GRADIENT;
            e.gradient = parseFxGradient(d);
        } else {
            e.paint = FXP_COLOR;
            setColor(e.color, d, "Clr ", kBlack);
        }
        e.technique = (dEnum(d, "GlwT") == std::string("PrBL")) ? GLOW_PRECISE : GLOW_SOFTER;
        e.spread = dPct(d, "Ckmt", 0.0f);
        e.size = dF(d, "blur", 5.0f);
        e.contour = parseFxContour(d, "TrnS");
        e.antiAlias = dBool(d, "AntA", false);
        e.range = dPct(d, "Inpr", 0.5f);
        e.jitter = dPct(d, "ShdN", 0.0f);
        e.noise = dPct(d, "Nose", 0.0f);
        e.source = (inner && dEnum(d, "glwS") == std::string("SrcC")) ? GLOW_CENTER : GLOW_EDGE;
        return e;
    }
    if (std::strcmp(key, "FrFX") == 0) {
        LayerEffect e = defaultEffect(FX_STROKE);
        e.enabled = dBool(d, "enab", true);
        e.blend = fxBlendOf(d, "Md  ", BM_Normal);
        e.opacity = dPct(d, "Opct", 1.0f);
        e.size = dF(d, "Sz  ", 3.0f);
        auto styl = dEnum(d, "Styl");
        if (styl == "InsF") e.position = STROKE_INSIDE;
        else if (styl == "CtrF") e.position = STROKE_CENTER;
        else e.position = STROKE_OUTSIDE;
        auto pnt = dEnum(d, "PntT");
        if (pnt == "GrFl") {
            e.paint = FXP_GRADIENT;
            e.gradient = parseFxGradient(d);
        } else if (pnt == "Ptrn") {
            e.paint = FXP_PATTERN;
            if (const Descriptor* p = dDesc(d, "Ptrn")) e.pattern = dText(*p, "Nm  ").value_or("");
            e.patternScale = dPct(d, "Scl ", 1.0f);
        } else {
            e.paint = FXP_COLOR;
            setColor(e.color, d, "Clr ", kBlack);
        }
        e.overprint = dBool(d, "overprint", false);
        return e;
    }
    if (std::strcmp(key, "SoFi") == 0) {
        LayerEffect e = defaultEffect(FX_COLOR_OVERLAY);
        e.enabled = dBool(d, "enab", true);
        e.blend = fxBlendOf(d, "Md  ", BM_Normal);
        e.opacity = dPct(d, "Opct", 1.0f);
        setColor(e.color, d, "Clr ", kBlack);
        return e;
    }
    if (std::strcmp(key, "GrFl") == 0) {
        LayerEffect e = defaultEffect(FX_GRADIENT_OVERLAY);
        e.enabled = dBool(d, "enab", true);
        e.blend = fxBlendOf(d, "Md  ", BM_Normal);
        e.opacity = dPct(d, "Opct", 1.0f);
        e.gradient = parseFxGradient(d);
        e.dither = dBool(d, "Dthr", false);
        return e;
    }
    if (std::strcmp(key, "patternFill") == 0) {
        LayerEffect e = defaultEffect(FX_PATTERN_OVERLAY);
        e.enabled = dBool(d, "enab", true);
        e.blend = fxBlendOf(d, "Md  ", BM_Normal);
        e.opacity = dPct(d, "Opct", 1.0f);
        if (const Descriptor* p = dDesc(d, "Ptrn")) e.pattern = dText(*p, "Nm  ").value_or("");
        e.patternScale = dPct(d, "Scl ", 1.0f);
        e.patternAngle = dF(d, "Angl", 0.0f);
        e.link = dBool(d, "Algn", true);
        if (const Descriptor* ph = dDesc(d, "phase")) {
            e.phase[0] = dF(*ph, "Hrzn", 0.0f);
            e.phase[1] = dF(*ph, "Vrtc", 0.0f);
        }
        return e;
    }
    if (std::strcmp(key, "ChFX") == 0) {
        LayerEffect e = defaultEffect(FX_SATIN);
        e.enabled = dBool(d, "enab", true);
        e.blend = fxBlendOf(d, "Md  ", BM_Multiply);
        e.opacity = dPct(d, "Opct", 0.5f);
        setColor(e.color, d, "Clr ", kBlack);
        e.angle = dF(d, "lagl", 19.0f);
        e.distance = dF(d, "Dstn", 11.0f);
        e.size = dF(d, "blur", 14.0f);
        e.contour = parseFxContour(d, "MpgS");
        e.antiAlias = dBool(d, "AntA", false);
        e.invert = dBool(d, "Invr", false);
        return e;
    }
    if (std::strcmp(key, "ebbl") == 0) {
        LayerEffect e = defaultEffect(FX_BEVEL);
        e.enabled = dBool(d, "enab", true);
        auto st = dEnum(d, "bvlS");
        if (st == "OtrB") e.bevelStyle = BEVEL_OUTER;
        else if (st == "Embs") e.bevelStyle = BEVEL_EMBOSS;
        else if (st == "PlEb") e.bevelStyle = BEVEL_PILLOW;
        else if (st == "strokeEmboss") e.bevelStyle = BEVEL_STROKE_EMBOSS;
        else e.bevelStyle = BEVEL_INNER;
        auto tc = dEnum(d, "bvlT");
        if (tc == "PrBL") e.bevelTechnique = BEVEL_CHISEL_HARD;
        else if (tc == "Slmt") e.bevelTechnique = BEVEL_CHISEL_SOFT;
        else e.bevelTechnique = BEVEL_SMOOTH;
        e.depth = dPct(d, "srgR", 1.0f);
        e.up = (dEnum(d, "bvlD") != std::string("Out "));
        e.size = dF(d, "blur", 5.0f);
        e.soften = dF(d, "Sftn", 0.0f);
        e.angle = dF(d, "lagl", 120.0f);
        e.altitude = dF(d, "Lald", 30.0f);
        e.globalLight = dBool(d, "uglg", true);
        e.gloss = parseFxContour(d, "TrnS");
        e.glossAntiAlias = dBool(d, "antialiasGloss", false);
        e.hiBlend = fxBlendOf(d, "hglM", BM_Screen);
        e.hiOpacity = dPct(d, "hglO", 0.75f);
        setColor(e.hiColor, d, "hglC", kWhite);
        e.shBlend = fxBlendOf(d, "sdwM", BM_Multiply);
        e.shOpacity = dPct(d, "sdwO", 0.75f);
        setColor(e.shColor, d, "sdwC", kBlack);
        e.hasBevelContour = dBool(d, "useShape", false);
        if (e.hasBevelContour) {
            e.bevelContour = parseFxContour(d, "MpgS");
            e.bevelContourRange = dPct(d, "Inpr", 0.5f);
            e.bevelContourAntiAlias = dBool(d, "AntA", false);
        }
        e.hasTexture = dBool(d, "useTexture", false);
        if (e.hasTexture) {
            if (const Descriptor* p = dDesc(d, "Ptrn")) e.pattern = dText(*p, "Nm  ").value_or("");
            e.patternScale = dPct(d, "Scl ", 1.0f);
            e.textureDepth = dPct(d, "textureDepth", 1.0f);
            e.textureInvert = dBool(d, "InvT", false);
            e.link = dBool(d, "Algn", true);
            if (const Descriptor* ph = dDesc(d, "phase")) {
                e.phase[0] = dF(*ph, "Hrzn", 0.0f);
                e.phase[1] = dF(*ph, "Vrtc", 0.0f);
            }
        }
        return e;
    }
    return std::nullopt;
}

const std::pair<const char*, const char*> kFxKinds[10] = {
    {"DrSh", "dropShadowMulti"},
    {"IrSh", "innerShadowMulti"},
    {"OrGl", ""},
    {"IrGl", ""},
    {"ebbl", ""},
    {"ChFX", ""},
    {"SoFi", "solidFillMulti"},
    {"GrFl", "gradientFillMulti"},
    {"patternFill", ""},
    {"FrFX", "frameFXMulti"},
};

void addCommonFx(Descriptor& d, const LayerEffect& e) {
    d.with("enab", Value::makeBool(e.enabled))
     .with("present", Value::makeBool(true))
     .with("showInDialog", Value::makeBool(true))
     .with("Md  ", fxBlendValue(e.blend))
     .with("Opct", unitF("#Prc", e.opacity * 100.0f));
}

void addGradientKeys(Descriptor& d, const FxGradient& g) {
    d.with("Grad", Value::makeDesc(writeGradientDesc(g.stops, g.opacity)))
     .with("Angl", unitF("#Ang", g.angle))
     .with("Type", gradientStyleValue(g.style))
     .with("Rvrs", Value::makeBool(g.reverse))
     .with("Algn", Value::makeBool(g.align))
     .with("Scl ", unitF("#Prc", g.scale * 100.0f));
    Descriptor ofst = Descriptor::make("Pnt ");
    ofst.with("Hrzn", unitF("#Prc", g.offset[0] * 100.0f)).with("Vrtc", unitF("#Prc", g.offset[1] * 100.0f));
    d.with("Ofst", Value::makeDesc(ofst));
}

std::pair<const char*, Descriptor> writeOneFx(const LayerEffect& e) {
    switch (e.kind) {
        case FX_DROP_SHADOW:
        case FX_INNER_SHADOW: {
            const bool inner = (e.kind == FX_INNER_SHADOW);
            const char* k = inner ? "IrSh" : "DrSh";
            Descriptor d = Descriptor::make(k);
            addCommonFx(d, e);
            d.with("Clr ", Value::makeDesc(colorToDesc(e.color)))
             .with("uglg", Value::makeBool(e.globalLight))
             .with("lagl", unitF("#Ang", e.angle))
             .with("Dstn", unitF("#Pxl", e.distance))
             .with("Ckmt", unitF("#Pxl", e.spread * 100.0f))
             .with("blur", unitF("#Pxl", e.size))
             .with("Nose", unitF("#Prc", e.noise * 100.0f))
             .with("AntA", Value::makeBool(e.antiAlias))
             .with("TrnS", writeFxContour(e.contour));
            if (!inner) d.with("layerConceals", Value::makeBool(e.knocksOut));
            return {k, std::move(d)};
        }
        case FX_OUTER_GLOW:
        case FX_INNER_GLOW: {
            const bool inner = (e.kind == FX_INNER_GLOW);
            const char* k = inner ? "IrGl" : "OrGl";
            Descriptor d = Descriptor::make(k);
            addCommonFx(d, e);
            if (e.paint == FXP_GRADIENT) addGradientKeys(d, e.gradient);
            else d.with("Clr ", Value::makeDesc(colorToDesc(e.color)));
            d.with("GlwT", Value::makeEnum("BETE", e.technique == GLOW_PRECISE ? "PrBL" : "SfBL"))
             .with("Ckmt", unitF("#Pxl", e.spread * 100.0f))
             .with("blur", unitF("#Pxl", e.size))
             .with("Nose", unitF("#Prc", e.noise * 100.0f))
             .with("ShdN", unitF("#Prc", e.jitter * 100.0f))
             .with("AntA", Value::makeBool(e.antiAlias))
             .with("TrnS", writeFxContour(e.contour))
             .with("Inpr", unitF("#Prc", e.range * 100.0f));
            if (inner) d.with("glwS", Value::makeEnum("IGSr", e.source == GLOW_CENTER ? "SrcC" : "SrcE"));
            return {k, std::move(d)};
        }
        case FX_STROKE: {
            Descriptor d = Descriptor::make("FrFX");
            addCommonFx(d, e);
            const char* styl = (e.position == STROKE_INSIDE) ? "InsF" : (e.position == STROKE_CENTER ? "CtrF" : "OutF");
            d.with("Styl", Value::makeEnum("FStl", styl))
             .with("Sz  ", unitF("#Pxl", e.size))
             .with("overprint", Value::makeBool(e.overprint));
            if (e.paint == FXP_GRADIENT) {
                d.with("PntT", Value::makeEnum("FrFl", "GrFl"));
                addGradientKeys(d, e.gradient);
            } else if (e.paint == FXP_PATTERN) {
                Descriptor p = Descriptor::make("Ptrn");
                p.with("Nm  ", Value::makeText(UnicodeString::fromUtf8Nul(e.pattern)));
                d.with("PntT", Value::makeEnum("FrFl", "Ptrn"))
                 .with("Ptrn", Value::makeDesc(p))
                 .with("Scl ", unitF("#Prc", e.patternScale * 100.0f));
            } else {
                d.with("PntT", Value::makeEnum("FrFl", "SClr"))
                 .with("Clr ", Value::makeDesc(colorToDesc(e.color)));
            }
            return {"FrFX", std::move(d)};
        }
        case FX_COLOR_OVERLAY: {
            Descriptor d = Descriptor::make("SoFi");
            addCommonFx(d, e);
            d.with("Clr ", Value::makeDesc(colorToDesc(e.color)));
            return {"SoFi", std::move(d)};
        }
        case FX_GRADIENT_OVERLAY: {
            Descriptor d = Descriptor::make("GrFl");
            addCommonFx(d, e);
            addGradientKeys(d, e.gradient);
            d.with("Dthr", Value::makeBool(e.dither));
            return {"GrFl", std::move(d)};
        }
        case FX_PATTERN_OVERLAY: {
            Descriptor d = Descriptor::make("patternFill");
            addCommonFx(d, e);
            Descriptor p = Descriptor::make("Ptrn");
            p.with("Nm  ", Value::makeText(UnicodeString::fromUtf8Nul(e.pattern)));
            d.with("Ptrn", Value::makeDesc(p)).with("Scl ", unitF("#Prc", e.patternScale * 100.0f));
            if (e.patternAngle != 0.0f) d.with("Angl", unitF("#Ang", e.patternAngle));
            d.with("Algn", Value::makeBool(e.link));
            Descriptor ph = Descriptor::make("Pnt ");
            ph.with("Hrzn", Value::makeDouble(e.phase[0])).with("Vrtc", Value::makeDouble(e.phase[1]));
            d.with("phase", Value::makeDesc(ph));
            return {"patternFill", std::move(d)};
        }
        case FX_SATIN: {
            Descriptor d = Descriptor::make("ChFX");
            addCommonFx(d, e);
            d.with("Clr ", Value::makeDesc(colorToDesc(e.color)))
             .with("AntA", Value::makeBool(e.antiAlias))
             .with("Invr", Value::makeBool(e.invert))
             .with("lagl", unitF("#Ang", e.angle))
             .with("Dstn", unitF("#Pxl", e.distance))
             .with("blur", unitF("#Pxl", e.size))
             .with("MpgS", writeFxContour(e.contour));
            return {"ChFX", std::move(d)};
        }
        case FX_BEVEL:
        default: {
            Descriptor d = Descriptor::make("ebbl");
            const char* st = "InrB";
            if (e.bevelStyle == BEVEL_OUTER) st = "OtrB";
            else if (e.bevelStyle == BEVEL_EMBOSS) st = "Embs";
            else if (e.bevelStyle == BEVEL_PILLOW) st = "PlEb";
            else if (e.bevelStyle == BEVEL_STROKE_EMBOSS) st = "strokeEmboss";
            const char* tc = (e.bevelTechnique == BEVEL_CHISEL_HARD) ? "PrBL" : (e.bevelTechnique == BEVEL_CHISEL_SOFT ? "Slmt" : "SfBL");
            d.with("enab", Value::makeBool(e.enabled))
             .with("present", Value::makeBool(true))
             .with("showInDialog", Value::makeBool(true))
             .with("hglM", fxBlendValue(e.hiBlend))
             .with("hglC", Value::makeDesc(colorToDesc(e.hiColor)))
             .with("hglO", unitF("#Prc", e.hiOpacity * 100.0f))
             .with("sdwM", fxBlendValue(e.shBlend))
             .with("sdwC", Value::makeDesc(colorToDesc(e.shColor)))
             .with("sdwO", unitF("#Prc", e.shOpacity * 100.0f))
             .with("bvlT", Value::makeEnum("bvlT", tc))
             .with("bvlS", Value::makeEnum("BESl", st))
             .with("uglg", Value::makeBool(e.globalLight))
             .with("lagl", unitF("#Ang", e.angle))
             .with("Lald", unitF("#Ang", e.altitude))
             .with("srgR", unitF("#Prc", e.depth * 100.0f))
             .with("blur", unitF("#Pxl", e.size))
             .with("bvlD", Value::makeEnum("BESs", e.up ? "In  " : "Out "))
             .with("TrnS", writeFxContour(e.gloss))
             .with("antialiasGloss", Value::makeBool(e.glossAntiAlias))
             .with("Sftn", unitF("#Pxl", e.soften));
            if (e.hasBevelContour) {
                d.with("useShape", Value::makeBool(true))
                 .with("MpgS", writeFxContour(e.bevelContour))
                 .with("AntA", Value::makeBool(e.bevelContourAntiAlias))
                 .with("Inpr", unitF("#Prc", e.bevelContourRange * 100.0f));
            } else {
                d.with("useShape", Value::makeBool(false));
            }
            if (e.hasTexture) {
                Descriptor p = Descriptor::make("Ptrn");
                p.with("Nm  ", Value::makeText(UnicodeString::fromUtf8Nul(e.pattern)));
                d.with("useTexture", Value::makeBool(true))
                 .with("InvT", Value::makeBool(e.textureInvert))
                 .with("Scl ", unitF("#Prc", e.patternScale * 100.0f))
                 .with("textureDepth", unitF("#Prc", e.textureDepth * 100.0f))
                 .with("Ptrn", Value::makeDesc(p))
                 .with("Algn", Value::makeBool(e.link));
                Descriptor ph = Descriptor::make("Pnt ");
                ph.with("Hrzn", Value::makeDouble(e.phase[0])).with("Vrtc", Value::makeDouble(e.phase[1]));
                d.with("phase", Value::makeDesc(ph));
            } else {
                d.with("useTexture", Value::makeBool(false));
            }
            return {"ebbl", std::move(d)};
        }
    }
}

} // namespace

// after PhotoCraft (crates/io/src/effects_map.rs parse_lfx2)
std::optional<std::pair<bool, std::vector<LayerEffect>>> parseLfx2(const uint8_t* data, size_t len) {
    if (len < 4) return std::nullopt;
    Descriptor desc;
    if (!parsePrefixDesc(data + 4, len - 4, desc)) return std::nullopt;
    const bool master = dBool(desc, "masterFXSwitch", true);
    std::vector<LayerEffect> out;
    for (const auto& km : kFxKinds) {
        const Value* multi = (km.second[0] != '\0') ? desc.get(km.second) : nullptr;
        if (multi && multi->kind == Value::List) {
            for (const auto& it : multi->list) {
                if (it.kind == Value::DescriptorObj && it.desc) {
                    if (auto fx = parseOneFx(km.first, *it.desc)) out.push_back(std::move(*fx));
                }
            }
        } else if (const Descriptor* single = dDesc(desc, km.first)) {
            if (auto fx = parseOneFx(km.first, *single)) out.push_back(std::move(*fx));
        }
    }
    return std::make_pair(master, std::move(out));
}

// after PhotoCraft (crates/io/src/effects_map.rs parse_lrfx)
std::optional<std::pair<bool, std::vector<LayerEffect>>> parseLrfx(const uint8_t* d, size_t len) {
    bool ok = true;
    const uint16_t count = rd16(d, len, 2, ok);
    if (!ok) return std::nullopt;
    auto fixed = [](uint32_t v) { return float(static_cast<int32_t>(v)) / 65536.0f; };
    auto colorAt = [&](size_t at, float out[3]) -> bool {
        bool cok = true;
        out[0] = float(rd16(d, len, at + 2, cok) >> 8) / 255.0f;
        out[1] = float(rd16(d, len, at + 4, cok) >> 8) / 255.0f;
        out[2] = float(rd16(d, len, at + 6, cok) >> 8) / 255.0f;
        return cok;
    };
    auto blendAt = [&](size_t at) -> int {
        if (at + 8 > len) return BM_Normal;
        std::array<uint8_t, 4> k{d[at + 4], d[at + 5], d[at + 6], d[at + 7]};
        return psdBlendToChimera(PsdBlendMode::fromKey(k));
    };
    size_t at = 4;
    std::vector<LayerEffect> out;
    for (uint16_t i = 0; i < count; ++i) {
        if (at + 12 > len || std::memcmp(d + at, "8BIM", 4) != 0) return std::nullopt;
        const char* key = reinterpret_cast<const char*>(d + at + 4);
        const uint32_t sz = rd32(d, len, at + 8, ok);
        if (!ok) return std::nullopt;
        const size_t b = at + 12;
        if (b + sz > len) return std::nullopt;
        if (std::memcmp(key, "dsdw", 4) == 0 || std::memcmp(key, "isdw", 4) == 0) {
            const bool isDrop = (key[0] == 'd');
            LayerEffect e = defaultEffect(isDrop ? FX_DROP_SHADOW : FX_INNER_SHADOW);
            bool eok = true;
            e.size = fixed(rd32(d, len, b + 4, eok));
            e.angle = fixed(rd32(d, len, b + 12, eok));
            e.distance = fixed(rd32(d, len, b + 16, eok));
            if (!eok || !colorAt(b + 20, e.color) || b + 41 > len) return std::nullopt;
            e.blend = blendAt(b + 30);
            e.enabled = (d[b + 38] != 0);
            e.globalLight = (d[b + 39] != 0);
            e.opacity = float(d[b + 40]) / 255.0f;
            e.knocksOut = isDrop;
            out.push_back(std::move(e));
        } else if (std::memcmp(key, "oglw", 4) == 0 || std::memcmp(key, "iglw", 4) == 0) {
            const bool isOuter = (key[0] == 'o');
            LayerEffect e = defaultEffect(isOuter ? FX_OUTER_GLOW : FX_INNER_GLOW);
            bool eok = true;
            e.size = fixed(rd32(d, len, b + 4, eok));
            if (!eok || !colorAt(b + 12, e.color) || b + 32 > len) return std::nullopt;
            e.blend = blendAt(b + 22);
            e.enabled = (d[b + 30] != 0);
            e.opacity = float(d[b + 31]) / 255.0f;
            out.push_back(std::move(e));
        } else if (std::memcmp(key, "sofi", 4) == 0) {
            LayerEffect e = defaultEffect(FX_COLOR_OVERLAY);
            e.blend = blendAt(b + 4);
            if (!colorAt(b + 12, e.color) || b + 24 > len) return std::nullopt;
            e.opacity = float(d[b + 22]) / 255.0f;
            e.enabled = (d[b + 23] != 0);
            out.push_back(std::move(e));
        }
        at = b + sz;
    }
    return std::make_pair(true, std::move(out));
}

// after PhotoCraft (crates/io/src/effects_map.rs write_lfx2)
std::vector<uint8_t> writeLfx2(bool masterSwitch, const std::vector<LayerEffect>& effects) {
    Descriptor d = Descriptor::make("null");
    d.with("Scl ", unitF("#Prc", 100.0f)).with("masterFXSwitch", Value::makeBool(masterSwitch));
    std::vector<std::pair<const char*, Descriptor>> encoded;
    encoded.reserve(effects.size());
    for (const auto& fx : effects) encoded.push_back(writeOneFx(fx));
    for (const auto& km : kFxKinds) {
        std::vector<Descriptor> ofKind;
        for (const auto& item : encoded) {
            if (std::strcmp(item.first, km.first) == 0) ofKind.push_back(item.second);
        }
        if (ofKind.empty()) continue;
        if (ofKind.size() == 1 || km.second[0] == '\0') {
            d.with(km.first, Value::makeDesc(ofKind[0]));
        } else {
            std::vector<Value> list;
            for (const auto& item : ofKind) list.push_back(Value::makeDesc(item));
            d.with(km.second, Value::makeList(std::move(list)));
        }
    }
    std::vector<uint8_t> out;
    putU32(out, 0);
    VersionedDescriptor::make(std::move(d)).write(out);
    return out;
}

// ---- Adjustment Layers (after PhotoCraft crates/io/src/adjust_map.rs & encode.rs) ----

static const std::array<uint8_t, 4> kAdjKeys[16] = {
    {'l','e','v','l'}, {'c','u','r','v'}, {'h','u','e','2'}, {'b','r','i','t'},
    {'n','v','r','t'}, {'t','h','r','s'}, {'p','o','s','t'}, {'e','x','p','A'},
    {'v','i','b','A'}, {'b','l','n','c'}, {'m','i','x','r'}, {'g','r','d','m'},
    {'p','h','f','l'}, {'s','e','l','c'}, {'b','l','w','h'}, {'c','l','r','L'},
};

bool isAdjustmentKey(const std::array<uint8_t, 4>& key) {
    for (const auto& k : kAdjKeys) if (k == key) return true;
    return false;
}

bool isExtendedBrit(const uint8_t* cged, size_t cgedLen) {
    if (!cged || cgedLen == 0) return false;
    Descriptor desc;
    if (!parsePrefixDesc(cged, cgedLen, desc)) return false;
    static const char* kKnown[9] = {"Vrsn", "Brgh", "Cntr", "means", "Lab ", "useLegacy", "Auto", "presetKind", "presetFileName"};
    for (const auto& kv : desc.items) {
        bool ok = false;
        for (const char* n : kKnown) if (kv.first.is(n)) { ok = true; break; }
        if (!ok) return true;
    }
    return false;
}

static bool parseLevelsRec(const uint8_t* d, size_t len, size_t at, LevelsCh& out) {
    bool ok = true;
    out.inBlack = float(rd16(d, len, at, ok)) / 255.0f;
    out.inWhite = float(rd16(d, len, at + 2, ok)) / 255.0f;
    out.outBlack = float(rd16(d, len, at + 4, ok)) / 255.0f;
    out.outWhite = float(rd16(d, len, at + 6, ok)) / 255.0f;
    out.gamma = float(rd16(d, len, at + 8, ok)) / 100.0f;
    return ok;
}

// after PhotoCraft (crates/io/src/adjust_map.rs parse)
std::optional<Adjustment> parseAdjustment(const std::array<uint8_t, 4>& key, const uint8_t* d, size_t len,
                                          const uint8_t* cged, size_t cgedLen, ColorModeValue docMode) {
    auto kEq = [&](const char s[4]) {
        return key[0] == uint8_t(s[0]) && key[1] == uint8_t(s[1]) && key[2] == uint8_t(s[2]) && key[3] == uint8_t(s[3]);
    };
    bool ok = true;

    if (kEq("nvrt")) return Adjustment::make(ADJ_INVERT);
    if (kEq("thrs")) {
        const uint16_t v = rd16(d, len, 0, ok);
        if (!ok) return std::nullopt;
        Adjustment a = Adjustment::make(ADJ_THRESHOLD);
        a.v[0] = float(v) / 255.0f;
        return a;
    }
    if (kEq("post")) {
        const uint16_t v = rd16(d, len, 0, ok);
        if (!ok) return std::nullopt;
        Adjustment a = Adjustment::make(ADJ_POSTERIZE);
        a.v[0] = float(std::clamp<int>(int(v), 2, 255));
        return a;
    }
    if (kEq("brit")) {
        if (isExtendedBrit(cged, cgedLen)) return std::nullopt;
        Adjustment a = Adjustment::make(ADJ_BRIGHTNESS_CONTRAST);
        if (cged && cgedLen > 0) {
            Descriptor desc;
            if (parsePrefixDesc(cged, cgedLen, desc)) {
                auto br = dNum(desc.get("Brgh"));
                auto cn = dNum(desc.get("Cntr"));
                if (br && cn) {
                    a.v[0] = float(*br);
                    a.v[1] = float(*cn);
                    a.flag = dBool(desc, "useLegacy", false);
                    return a;
                }
            }
        }
        const int16_t br = rdi16(d, len, 0, ok);
        const int16_t cn = rdi16(d, len, 2, ok);
        if (!ok) return std::nullopt;
        a.v[0] = float(br);
        a.v[1] = float(cn);
        a.flag = true;
        return a;
    }
    if (kEq("hue2")) {
        if (len < 16) return std::nullopt;
        const bool colorize = (d[2] != 0);
        const size_t base = colorize ? 4 : 10;
        const int16_t hue = rdi16(d, len, base, ok);
        const int16_t sat = rdi16(d, len, base + 2, ok);
        const int16_t lit = rdi16(d, len, base + 4, ok);
        if (!ok) return std::nullopt;
        Adjustment a = Adjustment::make(ADJ_HUE_SATURATION);
        a.flag = colorize;
        a.v[0] = colorize ? remEuclid(float(hue), 360.0f) : float(hue);
        a.v[1] = float(sat);
        a.v[2] = float(lit);
        for (int i = 0; i < 6; ++i) {
            const size_t at = 16 + size_t(i) * 14;
            bool rok = true;
            float b0 = float(rdi16(d, len, at + 0, rok));
            float b1 = float(rdi16(d, len, at + 2, rok));
            float b2 = float(rdi16(d, len, at + 4, rok));
            float b3 = float(rdi16(d, len, at + 6, rok));
            float rh = float(rdi16(d, len, at + 8, rok));
            float rs = float(rdi16(d, len, at + 10, rok));
            float rl = float(rdi16(d, len, at + 12, rok));
            if (rok) {
                a.ranges[i].bounds[0] = b0; a.ranges[i].bounds[1] = b1;
                a.ranges[i].bounds[2] = b2; a.ranges[i].bounds[3] = b3;
                a.ranges[i].hue = rh; a.ranges[i].sat = rs; a.ranges[i].light = rl;
            }
        }
        return a;
    }
    if (kEq("expA")) {
        const float ex = rdf32(d, len, 2, ok);
        const float of = rdf32(d, len, 6, ok);
        const float ga = rdf32(d, len, 10, ok);
        if (!ok) return std::nullopt;
        Adjustment a = Adjustment::make(ADJ_EXPOSURE);
        a.v[0] = ex; a.v[1] = of; a.v[2] = ga;
        return a;
    }
    if (kEq("levl")) {
        Adjustment a = Adjustment::make(ADJ_LEVELS);
        if (!parseLevelsRec(d, len, 2, a.levels[0]) ||
            !parseLevelsRec(d, len, 12, a.levels[1]) ||
            !parseLevelsRec(d, len, 22, a.levels[2]) ||
            !parseLevelsRec(d, len, 32, a.levels[3])) return std::nullopt;
        if (docMode == ColorMode::Grayscale) a.levels[2] = a.levels[3] = a.levels[1];
        return a;
    }
    if (kEq("curv")) {
        if (len < 7) return std::nullopt;
        const bool pencil = (d[0] != 0);
        const uint16_t ver = rd16(d, len, 1, ok);
        const uint32_t bits = rd32(d, len, 3, ok);
        if (!ok || (ver != 1 && ver != 4)) return std::nullopt;
        Adjustment a = Adjustment::make(ADJ_CURVES);
        size_t at = 7;
        for (int bit = 0; bit < 32; ++bit) {
            if ((bits & (uint32_t(1) << bit)) == 0) continue;
            if (pencil) {
                if (at + 256 > len) return std::nullopt;
                if (bit < 4) {
                    a.curve[bit].clear();
                    for (int i = 0; i < 256; i += 16) {
                        a.curve[bit].push_back(float(i) / 255.0f);
                        a.curve[bit].push_back(float(d[at + i]) / 255.0f);
                    }
                    a.curve[bit].push_back(1.0f);
                    a.curve[bit].push_back(float(d[at + 255]) / 255.0f);
                }
                at += 256;
            } else {
                const uint16_t n = rd16(d, len, at, ok);
                if (!ok) return std::nullopt;
                at += 2;
                std::vector<float> pts;
                pts.reserve(size_t(n) * 2);
                for (uint16_t i = 0; i < n; ++i) {
                    const uint16_t outv = rd16(d, len, at, ok);
                    const uint16_t inv = rd16(d, len, at + 2, ok);
                    if (!ok) return std::nullopt;
                    at += 4;
                    pts.push_back(float(inv) / 255.0f);
                    pts.push_back(float(outv) / 255.0f);
                }
                if (bit < 4) a.curve[bit] = std::move(pts);
            }
        }
        if (docMode == ColorMode::Grayscale) a.curve[2] = a.curve[3] = a.curve[1];
        return a;
    }
    if (kEq("selc")) {
        if (len < 84 || rd16(d, len, 0, ok) != 1 || !ok) return std::nullopt;
        Adjustment a = Adjustment::make(ADJ_SELECTIVE_COLOR);
        a.flag = (rd16(d, len, 2, ok) == 0);
        for (int r = 0; r < 9; ++r) {
            for (int k = 0; k < 4; ++k) {
                a.selective[r][k] = float(rdi16(d, len, 4 + size_t(r + 1) * 8 + size_t(k) * 2, ok));
            }
        }
        return ok ? std::optional<Adjustment>(a) : std::nullopt;
    }
    if (kEq("clrL")) {
        if (len < 2 || rd16(d, len, 0, ok) != 1 || !ok) return std::nullopt;
        Descriptor desc;
        if (!parsePrefixDesc(d + 2, len - 2, desc)) return std::nullopt;
        const Value* raw = desc.get("LUT3DFileData");
        if (!raw || raw->kind != Value::RawData || raw->bytes.empty()) return std::nullopt;
        const std::string fmt = dEnum(desc, "LUTFormat").value_or("LUTFormatCUBE");
        const std::string ext = (fmt == "LUTFormat3DL") ? "x.3dl" : (fmt == "LUTFormatLOOK" ? "x.look" : "x.cube");
        LutFile lf;
        std::string lerr;
        if (!parseLut(ext, std::string(reinterpret_cast<const char*>(raw->bytes.data()), raw->bytes.size()), lf, lerr)) return std::nullopt;
        if (!lf.domainIsDefault()) return std::nullopt;
        Adjustment a = Adjustment::make(ADJ_COLOR_LOOKUP);
        a.lutName = dText(desc, "LUT3DFileName").value_or(dText(desc, "NM  ").value_or(""));
        a.lutSize = lf.size;
        a.lut = std::make_shared<std::vector<float>>(std::move(lf.data));
        a.flag = false;
        a.flag2 = dBool(desc, "Dthr", false);
        return a;
    }
    if (kEq("grdm")) {
        const uint16_t ver = rd16(d, len, 0, ok);
        if (!ok || (ver != 1 && ver != 3) || len < 8) return std::nullopt;
        Adjustment a = Adjustment::make(ADJ_GRADIENT_MAP);
        a.flag = (d[2] != 0);
        a.flag2 = (d[3] != 0);
        size_t at = (ver == 3) ? 8 : 4;
        const uint32_t nameUnits = rd32(d, len, at, ok);
        if (!ok || nameUnits > 100000) return std::nullopt;
        at += 4 + size_t(nameUnits) * 2;
        const uint16_t n = rd16(d, len, at, ok);
        if (!ok || n < 2) return std::nullopt;
        at += 2;
        a.stops.clear();
        for (uint16_t i = 0; i < n; ++i) {
            const float loc = std::clamp(float(rd32(d, len, at, ok)) / 4096.0f, 0.0f, 1.0f);
            const uint16_t space = rd16(d, len, at + 8, ok);
            std::array<uint16_t, 4> c = {
                rd16(d, len, at + 10, ok), rd16(d, len, at + 12, ok),
                rd16(d, len, at + 14, ok), rd16(d, len, at + 16, ok)
            };
            if (!ok) return std::nullopt;
            auto rgb = decodeKnownColor(space, c);
            if (!rgb) return std::nullopt;
            a.stops.push_back({loc, (*rgb)[0], (*rgb)[1], (*rgb)[2]});
            at += 20;
        }
        std::stable_sort(a.stops.begin(), a.stops.end(), [](const auto& x, const auto& y) { return x[0] < y[0]; });
        return a;
    }
    if (kEq("vibA")) {
        Descriptor desc;
        if (!parsePrefixDesc(d, len, desc)) return std::nullopt;
        Adjustment a = Adjustment::make(ADJ_VIBRANCE);
        a.v[0] = std::clamp(dF(desc, "vibrance", 0.0f), -100.0f, 100.0f);
        a.v[1] = std::clamp(dF(desc, "Strt", 0.0f), -100.0f, 100.0f);
        return a;
    }
    if (kEq("blnc")) {
        if (len < 19) return std::nullopt;
        Adjustment a = Adjustment::make(ADJ_COLOR_BALANCE);
        for (int t = 0; t < 3; ++t) {
            for (int c = 0; c < 3; ++c) {
                a.balance[t][c] = std::clamp(float(rdi16(d, len, size_t(t * 3 + c) * 2, ok)), -100.0f, 100.0f);
            }
        }
        a.flag = (d[18] != 0);
        return ok ? std::optional<Adjustment>(a) : std::nullopt;
    }
    if (kEq("blwh")) {
        Descriptor desc;
        if (!parsePrefixDesc(d, len, desc)) return std::nullopt;
        Adjustment a = Adjustment::make(ADJ_BLACK_WHITE);
        static const char* kBwKeys[6] = {"Rd  ", "Yllw", "Grn ", "Cyn ", "Bl  ", "Mgnt"};
        for (int i = 0; i < 6; ++i) {
            if (auto v = dNum(desc.get(kBwKeys[i]))) a.bw[i] = std::clamp(float(*v), -200.0f, 300.0f);
        }
        a.flag = dBool(desc, "useTint", false);
        if (a.flag) {
            if (const Descriptor* tc = dDesc(desc, "tintColor")) {
                if (auto rgb = colorFromDesc(*tc)) { a.tint[0] = (*rgb)[0]; a.tint[1] = (*rgb)[1]; a.tint[2] = (*rgb)[2]; }
            }
        }
        return a;
    }
    if (kEq("phfl")) {
        const uint16_t ver = rd16(d, len, 0, ok);
        if (!ok) return std::nullopt;
        std::array<float, 3> rgb{0, 0, 0};
        size_t at = 0;
        if (ver == 2) {
            const uint16_t space = rd16(d, len, 2, ok);
            if (!ok || (space != 0 && space != 2 && space != 7 && space != 8)) return std::nullopt;
            std::array<uint16_t, 4> c = {rd16(d, len, 4, ok), rd16(d, len, 6, ok), rd16(d, len, 8, ok), rd16(d, len, 10, ok)};
            if (!ok) return std::nullopt;
            rgb = decodeKnownColor(space, c).value_or(std::array<float, 3>{c[0] / 65535.0f, c[1] / 65535.0f, c[2] / 65535.0f});
            at = 12;
        } else if (ver == 3) {
            // Relative D50 XYZ with 1.0 = 32768 (after PhotoCraft adjust_map.rs PHFL_XYZ_ONE)
            const float rx = float(rd32(d, len, 2, ok)) / 32768.0f;
            const float ry = float(rd32(d, len, 6, ok)) / 32768.0f;
            const float rz = float(rd32(d, len, 10, ok)) / 32768.0f;
            if (!ok || rx > 2.0f || ry > 2.0f || rz > 2.0f) return std::nullopt;
            static constexpr float kD50[3] = {0.96422f, 1.0f, 0.82521f};
            static constexpr float kXyzToSrgb[3][3] = {
                { 3.133856f, -1.616867f, -0.490615f},
                {-0.978768f,  1.916142f,  0.033454f},
                { 0.071945f, -0.228991f,  1.405243f},
            };
            const float xyz[3] = {rx * kD50[0], ry * kD50[1], rz * kD50[2]};
            for (int i = 0; i < 3; ++i) {
                const float lin = std::clamp(kXyzToSrgb[i][0] * xyz[0] + kXyzToSrgb[i][1] * xyz[1] + kXyzToSrgb[i][2] * xyz[2], 0.0f, 1.0f);
                rgb[i] = lin <= 0.0031308f ? (lin * 12.92f) : (1.055f * std::pow(lin, 1.0f / 2.4f) - 0.055f);
            }
            at = 14;
        } else {
            return std::nullopt;
        }
        const float density = std::clamp(float(rd32(d, len, at, ok)) / 100.0f, 0.0f, 1.0f);
        if (!ok || at + 5 > len) return std::nullopt;
        Adjustment a = Adjustment::make(ADJ_PHOTO_FILTER);
        a.color[0] = rgb[0]; a.color[1] = rgb[1]; a.color[2] = rgb[2];
        a.v[0] = density;
        a.flag = (d[at + 4] != 0);
        return a;
    }
    if (kEq("mixr")) {
        if (docMode == ColorMode::Cmyk) {
            for (size_t r = 0; 4 + r * 10 + 8 <= len; ++r) {
                bool cok = true;
                if (rdi16(d, len, 4 + r * 10 + 6, cok) != 0) return std::nullopt;
            }
        }
        if (rd16(d, len, 0, ok) != 1 || !ok) return std::nullopt;
        const bool mono = (rd16(d, len, 2, ok) != 0);
        if (!ok) return std::nullopt;
        auto readRow = [&](size_t r, float dst[4]) -> bool {
            bool rok = true;
            const size_t at = 4 + r * 10;
            dst[0] = std::clamp(float(rdi16(d, len, at + 0, rok)), -200.0f, 200.0f) / 100.0f;
            dst[1] = std::clamp(float(rdi16(d, len, at + 2, rok)), -200.0f, 200.0f) / 100.0f;
            dst[2] = std::clamp(float(rdi16(d, len, at + 4, rok)), -200.0f, 200.0f) / 100.0f;
            dst[3] = std::clamp(float(rdi16(d, len, at + 8, rok)), -200.0f, 200.0f) / 100.0f;
            return rok;
        };
        Adjustment a = Adjustment::make(ADJ_CHANNEL_MIXER);
        a.flag = mono;
        if (!readRow(0, a.mixer[0])) return std::nullopt;
        if (mono) {
            if (!readRow(1, a.mixer[1])) std::memset(a.mixer[1], 0, sizeof(a.mixer[1]));
            if (!readRow(2, a.mixer[2])) std::memset(a.mixer[2], 0, sizeof(a.mixer[2]));
        } else {
            if (!readRow(1, a.mixer[1]) || !readRow(2, a.mixer[2])) return std::nullopt;
        }
        return a;
    }
    return std::nullopt;
}

// after PhotoCraft (crates/io/src/adjust_map.rs write & encode.rs)
std::vector<std::pair<std::array<uint8_t, 4>, std::vector<uint8_t>>> writeAdjustment(const Adjustment& a) {
    auto k4 = [](const char s[4]) { return std::array<uint8_t, 4>{uint8_t(s[0]), uint8_t(s[1]), uint8_t(s[2]), uint8_t(s[3])}; };
    switch (a.kind) {
        case ADJ_INVERT:
            return {{k4("nvrt"), {}}};
        case ADJ_THRESHOLD: {
            std::vector<uint8_t> v;
            putU16(v, (std::max)(q255(a.v[0]), uint16_t(1)));
            putU16(v, 0);
            return {{k4("thrs"), std::move(v)}};
        }
        case ADJ_POSTERIZE: {
            std::vector<uint8_t> v;
            putU16(v, uint16_t(std::clamp(int(std::round(a.v[0])), 2, 255)));
            putU16(v, 0);
            return {{k4("post"), std::move(v)}};
        }
        case ADJ_BRIGHTNESS_CONTRAST: {
            std::vector<uint8_t> v;
            putI16(v, clampI16(a.v[0]));
            putI16(v, clampI16(a.v[1]));
            putU16(v, 127);
            putU8(v, 0);
            Descriptor d = Descriptor::make("null");
            d.with("Vrsn", Value::makeInt(1))
             .with("Brgh", Value::makeInt(int32_t(std::round(a.v[0]))))
             .with("Cntr", Value::makeInt(int32_t(std::round(a.v[1]))))
             .with("means", Value::makeInt(127))
             .with("Lab ", Value::makeBool(false))
             .with("useLegacy", Value::makeBool(a.flag))
             .with("Auto", Value::makeBool(false));
            return {{k4("brit"), std::move(v)}, {k4("CgEd"), VersionedDescriptor::make(std::move(d)).toBytes()}};
        }
        case ADJ_HUE_SATURATION: {
            std::vector<uint8_t> v;
            putU16(v, 2);
            putU8(v, a.flag ? 1 : 0);
            putU8(v, 0);
            float col[3] = {30.0f, 25.0f, 0.0f};
            float mst[3] = {0.0f, 0.0f, 0.0f};
            if (a.flag) {
                const float h = remEuclid(a.v[0], 360.0f);
                col[0] = (h > 180.0f) ? (h - 360.0f) : h;
                col[1] = a.v[1]; col[2] = a.v[2];
            } else {
                mst[0] = a.v[0]; mst[1] = a.v[1]; mst[2] = a.v[2];
            }
            for (float x : col) putI16(v, clampI16(x));
            for (float x : mst) putI16(v, clampI16(x));
            for (int i = 0; i < 6; ++i) {
                for (int k = 0; k < 4; ++k) putU16(v, uint16_t(int(std::round(remEuclid(a.ranges[i].bounds[k], 360.0f))) % 360));
                putI16(v, clampI16(a.ranges[i].hue));
                putI16(v, clampI16(a.ranges[i].sat));
                putI16(v, clampI16(a.ranges[i].light));
            }
            return {{k4("hue2"), std::move(v)}};
        }
        case ADJ_EXPOSURE: {
            std::vector<uint8_t> v;
            putU16(v, 1);
            for (int i = 0; i < 3; ++i) {
                uint32_t bits = 0; std::memcpy(&bits, &a.v[i], 4);
                putU32(v, bits);
            }
            putU8(v, 1);
            return {{k4("expA"), std::move(v)}};
        }
        case ADJ_LEVELS: {
            std::vector<uint8_t> v;
            putU16(v, 2);
            auto putCh = [&](const LevelsCh& c) {
                putU16(v, q255(c.inBlack));
                putU16(v, q255(c.inWhite));
                putU16(v, q255(c.outBlack));
                putU16(v, q255(c.outWhite));
                putU16(v, uint16_t(std::clamp(int(std::round(c.gamma * 100.0f)), 1, 999)));
            };
            for (int i = 0; i < 4; ++i) putCh(a.levels[i]);
            LevelsCh ident;
            for (int i = 4; i < 29; ++i) putCh(ident);
            return {{k4("levl"), std::move(v)}};
        }
        case ADJ_CURVES: {
            std::vector<uint8_t> v;
            putU8(v, 0); // point curve
            putU16(v, 1);
            putU32(v, 0b1111u);
            for (int c = 0; c < 4; ++c) {
                std::vector<std::pair<float, float>> pts;
                for (size_t i = 0; i + 1 < a.curve[c].size(); i += 2) pts.push_back({a.curve[c][i], a.curve[c][i + 1]});
                if (pts.size() < 2) pts = {{0.0f, 0.0f}, {1.0f, 1.0f}};
                const size_t cnt = (std::min)(pts.size(), size_t(19));
                putU16(v, uint16_t(cnt));
                for (size_t i = 0; i < cnt; ++i) {
                    putU16(v, q255(pts[i].second));
                    putU16(v, q255(pts[i].first));
                }
            }
            return {{k4("curv"), std::move(v)}};
        }
        case ADJ_SELECTIVE_COLOR: {
            std::vector<uint8_t> v;
            putU16(v, 1);
            putU16(v, a.flag ? 0 : 1);
            v.insert(v.end(), 8, 0);
            for (int r = 0; r < 9; ++r)
                for (int k = 0; k < 4; ++k) putI16(v, clampI16(std::clamp(a.selective[r][k], -100.0f, 100.0f)));
            return {{k4("selc"), std::move(v)}};
        }
        case ADJ_COLOR_LOOKUP: {
            LutFile lf;
            if (a.lut && a.lutSize >= 2 && a.lut->size() == size_t(a.lutSize) * a.lutSize * a.lutSize * 3) {
                lf.size = a.lutSize;
                lf.data = *a.lut;
            } else {
                lf = lutIdentity(2);
            }
            const std::string cubeText = writeCube(lf);
            std::vector<uint8_t> cubeBytes(cubeText.begin(), cubeText.end());
            std::string nm = a.lutName;
            Descriptor d = Descriptor::make("null");
            d.with("lookupType", Value::makeEnum("colorLookupType", "3DLUT"))
             .with("NM  ", Value::makeText(UnicodeString::fromUtf8Nul(nm)))
             .with("Dthr", Value::makeBool(a.flag2))
             .with("profile", Value::makeRawData({}))
             .with("LUTFormat", Value::makeEnum("LUTFormatType", "LUTFormatCUBE"))
             .with("dataOrder", Value::makeEnum("colorLookupOrder", "rgbOrder"))
             .with("tableOrder", Value::makeEnum("colorLookupOrder", "bgrOrder"))
             .with("LUT3DFileData", Value::makeRawData(std::move(cubeBytes)))
             .with("LUT3DFileName", Value::makeText(UnicodeString::fromUtf8Nul(nm)));
            std::vector<uint8_t> v;
            putU16(v, 1);
            VersionedDescriptor::make(std::move(d)).write(v);
            return {{k4("clrL"), std::move(v)}};
        }
        case ADJ_GRADIENT_MAP: {
            auto stops = a.stops;
            if (stops.empty()) stops = {{0, 0, 0, 0}, {1, 1, 1, 1}};
            else if (stops.size() == 1) stops = {{0, stops[0][1], stops[0][2], stops[0][3]}, {1, stops[0][1], stops[0][2], stops[0][3]}};
            std::vector<uint8_t> v;
            putU16(v, 1);
            putU8(v, a.flag ? 1 : 0);
            putU8(v, a.flag2 ? 1 : 0);
            UnicodeString::fromUtf8Nul("Custom").write(v);
            const size_t cnt = (std::min)(stops.size(), size_t(65535));
            putU16(v, uint16_t(cnt));
            for (size_t i = 0; i < cnt; ++i) {
                putU32(v, uint32_t(std::round(std::clamp(stops[i][0], 0.0f, 1.0f) * 4096.0f)));
                putU32(v, 50);
                putU16(v, 0); // RGB
                for (int c = 0; c < 3; ++c) putU16(v, uint16_t(std::round(std::clamp(stops[i][c + 1], 0.0f, 1.0f) * 65535.0f)));
                putU16(v, 0);
                putU16(v, 0);
            }
            putU16(v, 2);
            for (uint32_t t : {0u, 4096u}) { putU32(v, t); putU32(v, 50); putU16(v, 255); }
            putU16(v, 2);    // expansion count
            putU16(v, 0);    // smoothness
            putU16(v, 32);   // length
            putU16(v, 0);    // mode
            putU32(v, 0);    // seed
            putU16(v, 0);    // show transparency
            putU16(v, 0);    // vector color
            putU32(v, 2048); // roughness
            putU16(v, 3);    // color model
            for (uint16_t x : {0, 0, 0, 0, 0x8000, 0x8000, 0x8000, 0x8000}) putU16(v, x);
            putU16(v, 0);
            while (v.size() % 4 != 0) v.push_back(0); // #8070 pad to 4
            return {{k4("grdm"), std::move(v)}};
        }
        case ADJ_VIBRANCE: {
            Descriptor d = Descriptor::make("null");
            d.with("vibrance", Value::makeInt(clampI16(std::clamp(a.v[0], -100.0f, 100.0f))))
             .with("Strt", Value::makeInt(clampI16(std::clamp(a.v[1], -100.0f, 100.0f))));
            return {{k4("vibA"), VersionedDescriptor::make(std::move(d)).toBytes()}};
        }
        case ADJ_COLOR_BALANCE: {
            std::vector<uint8_t> v;
            for (int t = 0; t < 3; ++t)
                for (int c = 0; c < 3; ++c) putI16(v, clampI16(std::clamp(a.balance[t][c], -100.0f, 100.0f)));
            putU8(v, a.flag ? 1 : 0);
            putU8(v, 0);
            return {{k4("blnc"), std::move(v)}};
        }
        case ADJ_BLACK_WHITE: {
            static const char* kBwKeys[6] = {"Rd  ", "Yllw", "Grn ", "Cyn ", "Bl  ", "Mgnt"};
            Descriptor d = Descriptor::make("null");
            for (int i = 0; i < 6; ++i) d.with(kBwKeys[i], Value::makeInt(clampI16(std::clamp(a.bw[i], -200.0f, 300.0f))));
            d.with("useTint", Value::makeBool(a.flag))
             .with("tintColor", Value::makeDesc(colorToDesc(a.tint)))
             .with("bwPresetKind", Value::makeInt(1))
             .with("blackAndWhitePresetFileName", Value::makeText(UnicodeString::fromUtf8Nul("")));
            return {{k4("blwh"), VersionedDescriptor::make(std::move(d)).toBytes()}};
        }
        case ADJ_PHOTO_FILTER: {
            std::vector<uint8_t> v;
            putU16(v, 2);
            putU16(v, 0);
            for (int c = 0; c < 3; ++c) putU16(v, uint16_t(std::round(std::clamp(a.color[c], 0.0f, 1.0f) * 65535.0f)));
            putU16(v, 0);
            putU32(v, uint32_t(std::round(std::clamp(a.v[0], 0.0f, 1.0f) * 100.0f)));
            putU8(v, a.flag ? 1 : 0);
            v.insert(v.end(), 3, 0); // #1455 pad to 4
            return {{k4("phfl"), std::move(v)}};
        }
        case ADJ_CHANNEL_MIXER: {
            std::vector<uint8_t> v;
            putU16(v, 1);
            putU16(v, a.flag ? 1 : 0);
            auto putRow = [&](const float row[4]) {
                for (int c = 0; c < 3; ++c) putI16(v, clampI16(std::clamp(row[c] * 100.0f, -200.0f, 200.0f)));
                putI16(v, 0);
                putI16(v, clampI16(std::clamp(row[3] * 100.0f, -200.0f, 200.0f)));
            };
            putRow(a.mixer[0]);
            putRow(a.mixer[1]);
            putRow(a.mixer[2]);
            putRow(a.mixer[0]);
            return {{k4("mixr"), std::move(v)}};
        }
        default:
            return {};
    }
}

// ---- Fill layers (after PhotoCraft crates/io/src/blocks.rs parse_fill / write_fill) ----

std::optional<Fill> parseFillBlock(const std::array<uint8_t, 4>& key, const uint8_t* data, size_t len) {
    Descriptor d;
    if (!parsePrefixDesc(data, len, d)) return std::nullopt;
    if (key == std::array<uint8_t, 4>{'S','o','C','o'}) {
        const Descriptor* cd = dDesc(d, "Clr ");
        if (!cd) return std::nullopt;
        auto rgb = colorFromDesc(*cd);
        if (!rgb) return std::nullopt;
        Fill f;
        f.kind = FILL_SOLID;
        f.colour[0] = (*rgb)[0]; f.colour[1] = (*rgb)[1]; f.colour[2] = (*rgb)[2];
        return f;
    }
    if (key == std::array<uint8_t, 4>{'G','d','F','l'}) {
        FxGradient g = parseFxGradient(d);
        Fill f;
        f.kind = FILL_GRADIENT;
        f.style = g.style;
        f.angle = g.angle;
        f.scale = std::clamp(g.scale, 0.1f, 10.0f);
        f.reverse = g.reverse;
        if (g.stops.size() >= 8) {
            f.colour[0] = g.stops[1]; f.colour[1] = g.stops[2]; f.colour[2] = g.stops[3];
            const size_t last = g.stops.size() - 4;
            f.colour2[0] = g.stops[last + 1]; f.colour2[1] = g.stops[last + 2]; f.colour2[2] = g.stops[last + 3];
        }
        return f;
    }
    if (key == std::array<uint8_t, 4>{'P','t','F','l'}) {
        // after PhotoCraft (crates/io/src/blocks.rs parse_fill / pattern_ref / pattern_placement)
        Fill f;
        f.kind = FILL_PATTERN;
        if (const Descriptor* ptrn = dDesc(d, "Ptrn")) {
            f.pattern = dText(*ptrn, "Nm  ").value_or("");
        }
        f.scale = std::clamp(float(dNum(d.get("Scl ")).value_or(100.0) / 100.0), 0.05f, 10.0f);
        f.angle = float(dNum(d.get("Angl")).value_or(0.0));
        f.link = dBool(d, "Algn", true);
        if (const Descriptor* ph = dDesc(d, "phase")) {
            f.phase[0] = float(dNum(ph->get("Hrzn")).value_or(0.0));
            f.phase[1] = float(dNum(ph->get("Vrtc")).value_or(0.0));
        }
        return f;
    }
    return std::nullopt;
}

std::pair<std::array<uint8_t, 4>, std::vector<uint8_t>> writeFillBlock(const Fill& fill) {
    if (fill.kind == FILL_GRADIENT) {
        std::vector<float> stops = {0.0f, fill.colour[0], fill.colour[1], fill.colour[2],
                                    1.0f, fill.colour2[0], fill.colour2[1], fill.colour2[2]};
        Descriptor d = Descriptor::make("null");
        d.with("Angl", unitF("#Ang", fill.angle))
         .with("Type", gradientStyleValue(fill.style))
         .with("Scl ", unitF("#Prc", fill.scale * 100.0f))
         .with("Grad", Value::makeDesc(writeGradientDesc(stops, {})));
        if (fill.reverse) d.with("Rvrs", Value::makeBool(true));
        return {{'G','d','F','l'}, VersionedDescriptor::make(std::move(d)).toBytes()};
    }
    if (fill.kind == FILL_PATTERN) {
        // after PhotoCraft (crates/io/src/blocks.rs fill_to_desc / with_pattern_placement)
        Descriptor ptrn = Descriptor::make("Ptrn");
        ptrn.with("Nm  ", Value::makeText(UnicodeString::fromUtf8Nul(fill.pattern)));
        Descriptor ph = Descriptor::make("Pnt ");
        ph.with("Hrzn", Value::makeDouble(double(fill.phase[0])))
          .with("Vrtc", Value::makeDouble(double(fill.phase[1])));
        Descriptor d = Descriptor::make("null");
        d.with("Scl ", unitF("#Prc", fill.scale * 100.0f))
         .with("Ptrn", Value::makeDesc(std::move(ptrn)))
         .with("Algn", Value::makeBool(fill.link))
         .with("phase", Value::makeDesc(std::move(ph)));
        if (fill.angle != 0.0f) d.with("Angl", unitF("#Ang", fill.angle));
        return {{'P','t','F','l'}, VersionedDescriptor::make(std::move(d)).toBytes()};
    }
    Descriptor d = Descriptor::make("null");
    d.with("Clr ", Value::makeDesc(colorToDesc(fill.colour)));
    return {{'S','o','C','o'}, VersionedDescriptor::make(std::move(d)).toBytes()};
}

// ---- Paths & Vector Masks (after PhotoCraft crates/psd/src/path.rs, crates/io/src/vector_map.rs) ----

double pathFixedToF64(int32_t v) { return double(v) / 16777216.0; }

int32_t pathF64ToFixed(double v) {
    const double scaled = std::round(v * 16777216.0);
    const double clamped = std::clamp(scaled, double((std::numeric_limits<int32_t>::min)()), double((std::numeric_limits<int32_t>::max)()));
    return int32_t(clamped);
}

Error PathData::fromBytes(const uint8_t* data, size_t len, PathData& out) {
    const size_t count = len / 26;
    if (count > 4000000) return Error::make(ErrorKind::LimitExceeded, "path records exceed limit");
    out.records.clear();
    out.records.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        const uint8_t* c = data + i * 26;
        PathRecord rec;
        rec.selector = uint16_t((uint16_t(c[0]) << 8) | uint16_t(c[1]));
        std::memcpy(rec.data.data(), c + 2, 24);
        out.records.push_back(rec);
    }
    return Error::none();
}

std::vector<uint8_t> PathData::toBytes() const {
    std::vector<uint8_t> out;
    out.reserve(records.size() * 26);
    for (const auto& r : records) {
        putU16(out, r.selector);
        putBytes(out, r.data.data(), 24);
    }
    return out;
}

bool PathData::initialFill() const {
    for (const auto& r : records) {
        if (r.selector == 8) {
            return ((uint16_t(r.data[0]) << 8) | uint16_t(r.data[1])) != 0;
        }
    }
    return false;
}

std::vector<PsdSubpath> PathData::subpaths() const {
    std::vector<PsdSubpath> out;
    size_t remaining = 0;
    auto u16At = [](const PathRecord& r, size_t at) { return uint16_t((uint16_t(r.data[at]) << 8) | uint16_t(r.data[at + 1])); };
    auto i32At = [](const PathRecord& r, size_t at) {
        return static_cast<int32_t>((uint32_t(r.data[at]) << 24) | (uint32_t(r.data[at + 1]) << 16) |
                                    (uint32_t(r.data[at + 2]) << 8) | uint32_t(r.data[at + 3]));
    };
    for (const auto& r : records) {
        if (r.isLength()) {
            remaining = size_t(u16At(r, 0));
            PsdSubpath sp;
            sp.closed = (r.selector == 0);
            sp.operation = static_cast<int16_t>(u16At(r, 2));
            out.push_back(std::move(sp));
        } else if (r.isKnot()) {
            const bool closed = (r.selector <= 2);
            if (remaining == 0 && (out.empty() || out.back().closed != closed)) {
                PsdSubpath sp;
                sp.closed = closed;
                sp.operation = -1;
                out.push_back(std::move(sp));
            }
            if (remaining > 0) --remaining;
            auto pt = [&](size_t idx) -> std::pair<double, double> {
                return {pathFixedToF64(i32At(r, idx * 8 + 4)), pathFixedToF64(i32At(r, idx * 8))};
            };
            if (!out.empty()) {
                PsdKnot k;
                k.linked = (r.selector == 1 || r.selector == 4);
                k.pre = pt(0);
                k.anchor = pt(1);
                k.post = pt(2);
                out.back().knots.push_back(k);
            }
        }
    }
    return out;
}

PathData PathData::fromSubpaths(const std::vector<PsdSubpath>& subs, bool initialFill) {
    PathData pd;
    PathRecord fillRule; fillRule.selector = 6;
    PathRecord initRec; initRec.selector = 8;
    initRec.data[1] = initialFill ? 1 : 0;
    pd.records.push_back(fillRule);
    pd.records.push_back(initRec);
    for (const auto& s : subs) {
        const uint16_t cnt = uint16_t((std::min)(s.knots.size(), size_t(65535)));
        PathRecord lr;
        lr.selector = s.closed ? 0 : 3;
        lr.data[0] = uint8_t(cnt >> 8); lr.data[1] = uint8_t(cnt);
        const uint16_t op = uint16_t(s.operation);
        lr.data[2] = uint8_t(op >> 8); lr.data[3] = uint8_t(op);
        lr.data[4] = 0; lr.data[5] = 1;
        pd.records.push_back(lr);
        for (size_t ki = 0; ki < cnt; ++ki) {
            const auto& k = s.knots[ki];
            PathRecord kr;
            kr.selector = s.closed ? (k.linked ? 1 : 2) : (k.linked ? 4 : 5);
            const std::pair<double, double> pts[3] = {k.pre, k.anchor, k.post};
            for (int i = 0; i < 3; ++i) {
                const uint32_t y = uint32_t(pathF64ToFixed(pts[i].second));
                const uint32_t x = uint32_t(pathF64ToFixed(pts[i].first));
                kr.data[i * 8 + 0] = uint8_t(y >> 24); kr.data[i * 8 + 1] = uint8_t(y >> 16);
                kr.data[i * 8 + 2] = uint8_t(y >> 8);  kr.data[i * 8 + 3] = uint8_t(y);
                kr.data[i * 8 + 4] = uint8_t(x >> 24); kr.data[i * 8 + 5] = uint8_t(x >> 16);
                kr.data[i * 8 + 6] = uint8_t(x >> 8);  kr.data[i * 8 + 7] = uint8_t(x);
            }
            pd.records.push_back(kr);
        }
    }
    return pd;
}

Error VectorMaskBlock::fromBytes(const uint8_t* data, size_t len, VectorMaskBlock& out) {
    if (len < 8) return Error::eof(0, 8 - len);
    bool ok = true;
    out.version = rd32(data, len, 0, ok);
    out.flags = rd32(data, len, 4, ok);
    return PathData::fromBytes(data + 8, len - 8, out.path);
}

std::vector<uint8_t> VectorMaskBlock::toBytes() const {
    auto pb = path.toBytes();
    std::vector<uint8_t> out;
    out.reserve(8 + pb.size());
    putU32(out, version);
    putU32(out, flags);
    putBytes(out, pb.data(), pb.size());
    return out;
}

static int opFromPsd(int16_t v) {
    switch (v) {
        case 0: return PATH_EXCLUDE;
        case 2: return PATH_SUBTRACT;
        case 3: return PATH_INTERSECT;
        case -1: return PATH_JOIN;
        default: return PATH_COMBINE;
    }
}

static int16_t opToPsd(int op) {
    switch (op) {
        case PATH_SUBTRACT: return 2;
        case PATH_INTERSECT: return 3;
        case PATH_EXCLUDE: return 0;
        case PATH_JOIN: return -1;
        default: return 1;
    }
}

// after PhotoCraft (crates/io/src/vector_map.rs path_from_records / path_to_records)
BezierPath pathFromRecords(const PathData& p, uint32_t w, uint32_t h, bool* outInitialFill) {
    if (outInitialFill) *outInitialFill = p.initialFill();
    BezierPath out;
    const double dw = double(w), dh = double(h);
    for (const auto& s : p.subpaths()) {
        Subpath sp;
        sp.closed = s.closed;
        sp.op = opFromPsd(s.operation);
        sp.knots.reserve(s.knots.size());
        for (const auto& k : s.knots) {
            Knot ck;
            ck.ax = float(k.anchor.first * dw); ck.ay = float(k.anchor.second * dh);
            ck.ix = float(k.pre.first * dw);    ck.iy = float(k.pre.second * dh);
            ck.ox = float(k.post.first * dw);   ck.oy = float(k.post.second * dh);
            ck.smooth = k.linked;
            sp.knots.push_back(ck);
        }
        out.push_back(std::move(sp));
    }
    return out;
}

PathData pathToRecords(const BezierPath& p, uint32_t w, uint32_t h, bool initialFill) {
    const double dw = double((std::max)(w, uint32_t(1)));
    const double dh = double((std::max)(h, uint32_t(1)));
    std::vector<PsdSubpath> subs;
    subs.reserve(p.size());
    for (const auto& s : p) {
        PsdSubpath ps;
        ps.closed = s.closed;
        ps.operation = opToPsd(s.op);
        ps.knots.reserve(s.knots.size());
        for (const auto& k : s.knots) {
            PsdKnot pk;
            pk.linked = k.smooth;
            pk.pre = {double(k.ix) / dw, double(k.iy) / dh};
            pk.anchor = {double(k.ax) / dw, double(k.ay) / dh};
            pk.post = {double(k.ox) / dw, double(k.oy) / dh};
            ps.knots.push_back(pk);
        }
        subs.push_back(std::move(ps));
    }
    return PathData::fromSubpaths(subs, initialFill);
}

std::optional<BezierPath> pathFromResource(const uint8_t* data, size_t len, uint32_t w, uint32_t h) {
    PathData pd;
    if (PathData::fromBytes(data, len, pd)) return std::nullopt;
    return pathFromRecords(pd, w, h);
}

// after PhotoCraft (crates/io/src/vector_map.rs path_from_vmsk / vmsk_bytes)
std::optional<BezierPath> pathFromVmsk(const uint8_t* data, size_t len, uint32_t w, uint32_t h, bool& outInverted, uint32_t& outFlags) {
    VectorMaskBlock b;
    if (VectorMaskBlock::fromBytes(data, len, b)) return std::nullopt;
    bool initFill = false;
    BezierPath path = pathFromRecords(b.path, w, h, &initFill);
    outFlags = b.flags;
    if (path.empty()) {
        outInverted = initFill;
    } else {
        outInverted = (path.front().op == PATH_SUBTRACT);
        if (outInverted) {
            for (size_t i = 1; i < path.size(); ++i) {
                if (path[i].op == PATH_COMBINE) path[i].op = PATH_SUBTRACT;
                else if (path[i].op == PATH_SUBTRACT) path[i].op = PATH_COMBINE;
            }
            path.front().op = PATH_COMBINE;
        }
    }
    if ((b.flags & VectorMaskBlock::FLAG_INVERT) != 0) outInverted = !outInverted;
    return path;
}

std::vector<uint8_t> vmskBytes(const BezierPath& path, bool inverted, uint32_t flags, uint32_t w, uint32_t h) {
    BezierPath p = path;
    flags &= ~VectorMaskBlock::FLAG_INVERT;
    bool initFill = inverted;
    if (inverted && !p.empty()) {
        flags |= VectorMaskBlock::FLAG_INVERT;
        initFill = false;
    }
    if (!p.empty() && p.front().op == PATH_SUBTRACT) p.front().op = PATH_COMBINE;
    VectorMaskBlock blk;
    blk.version = 3;
    blk.flags = flags;
    blk.path = pathToRecords(p, w, h, initFill);
    return blk.toBytes();
}

// after PhotoCraft (crates/io/src/vector_map.rs parse_vstk / vstk_bytes)
std::optional<ShapeStrokeInfo> parseVstk(const uint8_t* data, size_t len, float dpi) {
    Descriptor d;
    if (!parsePrefixDesc(data, len, d)) return std::nullopt;
    ShapeStrokeInfo info;
    info.fillEnabled = dBool(d, "fillEnabled", true);
    info.strokeEnabled = dBool(d, "strokeEnabled", false);
    if (!info.strokeEnabled) return info;
    const Value* lw = d.get("strokeStyleLineWidth");
    if (lw) {
        if (lw->kind == Value::UnitFloat && lw->unit == std::array<uint8_t, 4>{'#','P','n','t'}) {
            info.width = float(lw->dbl * double(dpi) / 72.0);
        } else if (lw->kind == Value::UnitFloat && lw->unit == std::array<uint8_t, 4>{'#','M','l','m'}) {
            info.width = float(lw->dbl * double(dpi) / 25.4);
        } else if (auto n = dNum(lw)) {
            info.width = float(*n);
        }
    }
    if (const Descriptor* content = dDesc(d, "strokeStyleContent")) {
        if (const Descriptor* cd = dDesc(*content, "Clr ")) {
            if (auto rgb = colorFromDesc(*cd)) {
                info.color[0] = (*rgb)[0]; info.color[1] = (*rgb)[1]; info.color[2] = (*rgb)[2];
            }
        }
    }
    return info;
}

std::vector<uint8_t> writeVstk(bool fillEnabled, bool strokeEnabled, const float color[3], float width) {
    Descriptor content = Descriptor::make("solidColorLayer");
    content.with("Clr ", Value::makeDesc(colorToDesc(color)));
    Descriptor d = Descriptor::make("strokeStyle");
    d.with("strokeStyleVersion", Value::makeInt(2))
     .with("strokeEnabled", Value::makeBool(strokeEnabled))
     .with("fillEnabled", Value::makeBool(fillEnabled))
     .with("strokeStyleLineWidth", unitF("#Pxl", width))
     .with("strokeStyleLineDashOffset", unitF("#Pnt", 0.0f))
     .with("strokeStyleMiterLimit", Value::makeDouble(100.0))
     .with("strokeStyleLineCapType", Value::makeEnum("strokeStyleLineCapType", "strokeStyleButtCap"))
     .with("strokeStyleLineJoinType", Value::makeEnum("strokeStyleLineJoinType", "strokeStyleMiterJoin"))
     .with("strokeStyleLineAlignment", Value::makeEnum("strokeStyleLineAlignment", "strokeStyleAlignCenter"))
     .with("strokeStyleScaleLock", Value::makeBool(false))
     .with("strokeStyleStrokeAdjust", Value::makeBool(false))
     .with("strokeStyleLineDashSet", Value::makeList({}))
     .with("strokeStyleBlendMode", Value::makeEnum("BlnM", "Nrml"))
     .with("strokeStyleOpacity", unitF("#Prc", 100.0f))
     .with("strokeStyleContent", Value::makeDesc(content))
     .with("strokeStyleResolution", Value::makeDouble(72.0));
    return VersionedDescriptor::make(std::move(d)).toBytes();
}

// ---- Metadata shmd (after PhotoCraft crates/psd/src/metadata.rs) ----

MetadataItem MetadataItem::make(const char k[4], std::vector<uint8_t> d) {
    MetadataItem it;
    std::memcpy(it.key.data(), k, 4);
    if ((d.size() & 1u) != 0) d.push_back(0);
    it.data = std::move(d);
    return it;
}

Error parseShmd(const uint8_t* data, size_t len, std::vector<MetadataItem>& out) {
    out.clear();
    Reader r(data, len);
    uint32_t count = 0;
    if (Error e = r.u32(count)) return e;
    if (Error e = r.checkCount(count, 16)) return e;
    out.reserve((std::min)(size_t(count), size_t(4096)));
    for (uint32_t i = 0; i < count; ++i) {
        MetadataItem it;
        if (Error e = r.arr4(it.signature)) return e;
        if (Error e = r.arr4(it.key)) return e;
        uint8_t cp = 0;
        if (Error e = r.u8(cp)) return e;
        it.copy = (cp != 0);
        const uint8_t* resPtr = nullptr;
        if (Error e = r.bytes(3, resPtr)) return e;
        std::memcpy(it.reserved.data(), resPtr, 3);
        uint32_t dlen = 0;
        if (Error e = r.u32(dlen)) return e;
        const uint8_t* dptr = nullptr;
        size_t dsz = 0;
        if (Error e = r.bytesU64(dlen, dptr, dsz)) return e;
        it.data.assign(dptr, dptr + dsz);
        out.push_back(std::move(it));
    }
    if (!r.empty()) return Error::make(ErrorKind::Invalid, "trailing bytes after metadata items");
    return Error::none();
}

std::vector<uint8_t> writeShmd(const std::vector<MetadataItem>& items) {
    std::vector<uint8_t> out;
    putU32(out, uint32_t(items.size()));
    for (const auto& it : items) {
        putBytes(out, it.signature.data(), 4);
        putBytes(out, it.key.data(), 4);
        putU8(out, it.copy ? 1 : 0);
        putBytes(out, it.reserved.data(), 3);
        putU32(out, uint32_t(it.data.size()));
        putBytes(out, it.data.data(), it.data.size());
    }
    return out;
}

// ---- Artboards & Layer Comps (after PhotoCraft crates/io/src/comps_map.rs) ----

std::optional<PsdArtboard> parseArtboardBlock(const uint8_t* data, size_t len) {
    Descriptor d;
    if (!parsePrefixDesc(data, len, d)) return std::nullopt;
    const Descriptor* r = dDesc(d, "artboardRect");
    if (!r) return std::nullopt;
    auto lf = dNum(r->get("Left")), tp = dNum(r->get("Top ")), rg = dNum(r->get("Rght")), bt = dNum(r->get("Btom"));
    if (!lf || !tp || !rg || !bt) return std::nullopt;
    PsdArtboard out;
    out.rect = {int(std::llround(*lf)), int(std::llround(*tp)), int(std::llround(*rg)), int(std::llround(*bt))};
    const int64_t bg = dInt(d, "artboardBackgroundType").value_or(1);
    if (bg == 2) out.background = ARTBOARD_BLACK;
    else if (bg == 3) out.background = ARTBOARD_TRANSPARENT;
    else if (bg == 4) {
        // Custom colour: map blue-ish to ARTBOARD_BLUE, dark to BLACK, else WHITE
        out.background = ARTBOARD_WHITE;
        if (const Descriptor* cd = dDesc(d, "Clr ")) {
            if (auto rgb = colorFromDesc(*cd)) {
                if ((*rgb)[2] > (*rgb)[0] + 0.15f) out.background = ARTBOARD_BLUE;
                else if ((*rgb)[0] < 0.2f && (*rgb)[1] < 0.2f && (*rgb)[2] < 0.2f) out.background = ARTBOARD_BLACK;
            }
        }
    } else {
        out.background = ARTBOARD_WHITE;
    }
    out.preset = dText(d, "artboardPresetName").value_or("");
    return out;
}

std::vector<uint8_t> writeArtboardBlock(const Artboard& a) {
    Descriptor r = Descriptor::make("classFloatRect");
    r.with("Top ", Value::makeDouble(double(a.rect.y0)))
     .with("Left", Value::makeDouble(double(a.rect.x0)))
     .with("Btom", Value::makeDouble(double(a.rect.y1)))
     .with("Rght", Value::makeDouble(double(a.rect.x1)));
    float col[3] = {1, 1, 1};
    int32_t bgType = 1;
    if (a.background == ARTBOARD_BLACK) { bgType = 2; col[0] = col[1] = col[2] = 0; }
    else if (a.background == ARTBOARD_TRANSPARENT) { bgType = 3; }
    else if (a.background == ARTBOARD_BLUE) { bgType = 4; col[0] = 0.0f; col[1] = 0.482f; col[2] = 0.718f; }
    Descriptor d = Descriptor::make("artboard");
    d.with("artboardRect", Value::makeDesc(r))
     .with("guideIndeces", Value::makeList({}))
     .with("artboardPresetName", Value::makeText(UnicodeString::fromUtf8Nul("")))
     .with("Clr ", Value::makeDesc(colorToDesc(col)))
     .with("artboardBackgroundType", Value::makeInt(bgType));
    auto bytes = VersionedDescriptor::make(std::move(d)).toBytes();
    if ((bytes.size() & 1u) != 0) bytes.push_back(0);
    return bytes;
}

std::optional<std::vector<CmlsSetting>> parseCmls(const uint8_t* data, size_t len) {
    Descriptor d;
    if (!parsePrefixDesc(data, len, d)) return std::nullopt;
    const Value* ls = d.get("layerSettings");
    if (!ls || ls->kind != Value::List) return std::nullopt;
    std::vector<CmlsSetting> out;
    for (const auto& it : ls->list) {
        if (it.kind != Value::DescriptorObj || !it.desc) continue;
        CmlsSetting st;
        if (const Value* cl = it.desc->get("compList"); cl && cl->kind == Value::List) {
            for (const auto& v : cl->list) {
                if (v.kind == Value::Integer) st.comps.push_back(uint32_t(v.i32));
            }
        }
        if (const Value* en = it.desc->get("enab"); en && en->kind == Value::Boolean) st.visible = en->boolean;
        if (const Descriptor* of = dDesc(*it.desc, "Ofst")) {
            auto hx = dInt(*of, "Hrzn"), vy = dInt(*of, "Vrtc");
            if (hx && vy) st.offset = {*hx, *vy};
        }
        out.push_back(std::move(st));
    }
    return out;
}

// after PhotoCraft (crates/io/src/comps_map.rs decode_comps)
void importCompsFromPsd(const PsdFile& file,
                        const std::vector<std::pair<uint32_t, std::pair<bool, const LayerRecord*>>>& recordsByKey,
                        Doc& doc, std::vector<std::string>* warnings) {
    const ImageResource* res = file.resource(ResId::LAYER_COMPS);
    if (!res) return;
    Descriptor d;
    if (!parsePrefixDesc(res->data.data(), res->data.size(), d)) return;

    std::vector<LayerComp> comps;
    if (const Value* list = d.get("list"); list && list->kind == Value::List) {
        for (const auto& it : list->list) {
            if (it.kind != Value::DescriptorObj || !it.desc) continue;
            auto cid = dInt(*it.desc, "compID");
            if (!cid) continue;
            LayerComp c;
            c.id = uint32_t(*cid);
            c.name = dText(*it.desc, "Nm  ").value_or("");
            c.comment = dText(*it.desc, "comment").value_or("");
            const int32_t ci = int32_t(dInt(*it.desc, "capturedInfo").value_or(0));
            c.applyVisibility = (ci & 1) != 0;
            c.applyPosition = (ci & 2) != 0;
            c.applyAppearance = (ci & 4) != 0;
            comps.push_back(std::move(c));
        }
    }
    std::unordered_map<uint32_t, size_t> idToIdx;
    for (size_t i = 0; i < comps.size(); ++i) idToIdx.emplace(comps[i].id, i);

    uint32_t lastApplied = 0;
    if (auto la = dInt(d, "lastAppliedComp")) {
        const uint32_t id = uint32_t(*la);
        if (idToIdx.count(id)) lastApplied = id;
    }

    LayerComp last;
    last.id = 0;
    last.name = "Last Document State";
    last.applyVisibility = true;
    last.applyPosition = true;
    last.applyAppearance = false;

    for (const auto& entry : recordsByKey) {
        const uint32_t key = entry.first;
        const bool isGroup = entry.second.first;
        const LayerRecord* rec = entry.second.second;
        if (!rec) continue;
        const TaggedBlock* shmd = rec->block("shmd");
        if (!shmd) continue;
        std::vector<MetadataItem> items;
        if (parseShmd(shmd->data.data(), shmd->data.size(), items)) continue;
        const MetadataItem* cmlsIt = nullptr;
        for (const auto& it : items) {
            if (it.key == std::array<uint8_t, 4>{'c','m','l','s'}) { cmlsIt = &it; break; }
        }
        if (!cmlsIt) continue;
        auto settings = parseCmls(cmlsIt->data.data(), cmlsIt->data.size());
        if (!settings) continue;

        // Current layer/group position
        bool hasHere = false;
        int hereX = 0, hereY = 0;
        if (!isGroup) {
            for (const auto& l : doc.layers) {
                if (l.uid == key) { hasHere = true; hereX = l.x; hereY = l.y; break; }
            }
        } else {
            for (const auto& ab : doc.artboards) {
                if (uint32_t(ab.groupId) == key) { hasHere = true; hereX = ab.rect.x0; hereY = ab.rect.y0; break; }
            }
        }

        // Photoshop inherited visibility (#8093)
        bool inherited = true;
        for (const auto& s : *settings) {
            const bool resolved = s.visible.value_or(inherited);
            bool hasNonZero = false;
            for (uint32_t cid : s.comps) if (cid != 0) { hasNonZero = true; break; }
            if (hasNonZero) inherited = resolved;

            bool posOk = false;
            int px = 0, py = 0;
            if (hasHere && s.offset.has_value()) {
                const int64_t nx = int64_t(hereX) + s.offset->first;
                const int64_t ny = int64_t(hereY) + s.offset->second;
                if (nx >= (std::numeric_limits<int32_t>::min)() && nx <= (std::numeric_limits<int32_t>::max)() &&
                    ny >= (std::numeric_limits<int32_t>::min)() && ny <= (std::numeric_limits<int32_t>::max)()) {
                    posOk = true;
                    px = int(nx);
                    py = int(ny);
                } else if (warnings) {
                    warnings->push_back("layer comp position offset out of range; position not imported");
                }
            }

            for (uint32_t cid : s.comps) {
                LayerComp* target = nullptr;
                if (cid == 0) target = &last;
                else {
                    auto it = idToIdx.find(cid);
                    if (it != idToIdx.end()) target = &comps[it->second];
                }
                if (!target) continue;
                std::optional<bool> vis = (cid != 0 && target->applyVisibility) ? std::optional<bool>(resolved) : s.visible;
                if (!vis.has_value() && !posOk) continue;
                CompLayerState st;
                st.key = key;
                st.group = isGroup;
                st.visible = vis.has_value() ? (*vis ? 1 : 0) : -1;
                st.hasPosition = posOk;
                st.x = px;
                st.y = py;
                target->states.push_back(std::move(st));
            }
        }
    }

    doc.comps = std::move(comps);
    doc.lastAppliedComp = lastApplied;
    doc.hasLastDocumentState = !last.states.empty();
    if (doc.hasLastDocumentState) doc.lastDocumentState = std::move(last);
}

std::optional<std::vector<uint8_t>> writeCompsResource(const Doc& doc) {
    if (doc.comps.empty()) return std::nullopt;
    std::vector<Value> list;
    for (const auto& c : doc.comps) {
        Descriptor cd = Descriptor::make("Comp");
        cd.with("Nm  ", Value::makeText(UnicodeString::fromUtf8Nul(c.name)));
        if (!c.comment.empty()) cd.with("comment", Value::makeText(UnicodeString::fromUtf8Nul(c.comment)));
        const int32_t ci = (c.applyVisibility ? 1 : 0) | (c.applyPosition ? 2 : 0) | (c.applyAppearance ? 4 : 0);
        cd.with("compID", Value::makeInt(int32_t(c.id)))
          .with("capturedInfo", Value::makeInt(ci));
        list.push_back(Value::makeDesc(cd));
    }
    Descriptor d = Descriptor::make("CompList");
    d.with("list", Value::makeList(std::move(list)));
    if (doc.lastAppliedComp != 0) d.with("lastAppliedComp", Value::makeInt(int32_t(doc.lastAppliedComp)));
    return VersionedDescriptor::make(std::move(d)).toBytes();
}

std::optional<std::vector<uint8_t>> writeCmlsBlock(const Doc& doc, uint32_t key, bool isGroup, int curX, int curY, uint32_t psdLayerId) {
    if (doc.comps.empty()) return std::nullopt;
    auto findState = [&](const LayerComp& c) -> const CompLayerState* {
        for (const auto& s : c.states) if (s.key == key && s.group == isGroup) return &s;
        return nullptr;
    };
    auto makeSetting = [&](uint32_t compId, const CompLayerState* st) {
        Descriptor s = Descriptor::make("null");
        s.name = UnicodeString{{0}};
        if (st) {
            if (st->visible >= 0) s.with("enab", Value::makeBool(st->visible != 0));
            if (st->hasPosition) {
                const int64_t dx = int64_t(st->x) - int64_t(curX);
                const int64_t dy = int64_t(st->y) - int64_t(curY);
                if (dx >= (std::numeric_limits<int32_t>::min)() && dx <= (std::numeric_limits<int32_t>::max)() &&
                    dy >= (std::numeric_limits<int32_t>::min)() && dy <= (std::numeric_limits<int32_t>::max)()) {
                    Descriptor ofst = Descriptor::make("null");
                    ofst.name = UnicodeString{{0}};
                    ofst.with("Hrzn", Value::makeInt(int32_t(dx))).with("Vrtc", Value::makeInt(int32_t(dy)));
                    s.with("Ofst", Value::makeDesc(ofst));
                }
            }
        }
        s.with("compList", Value::makeList({Value::makeInt(int32_t(compId))}));
        return Value::makeDesc(s);
    };
    std::vector<Value> settings;
    for (const auto& c : doc.comps) settings.push_back(makeSetting(c.id, findState(c)));
    settings.push_back(makeSetting(0, doc.hasLastDocumentState ? findState(doc.lastDocumentState) : nullptr));

    Descriptor orig = Descriptor::make("null");
    orig.name = UnicodeString{{0}};
    orig.with("Hrzn", Value::makeDouble(0.0)).with("Vrtc", Value::makeDouble(0.0));
    Descriptor d = Descriptor::make("null");
    d.with("origFXRefPoint", Value::makeDesc(orig))
     .with("LyrI", Value::makeInt(int32_t(psdLayerId)))
     .with("layerSettings", Value::makeList(std::move(settings)));
    return VersionedDescriptor::make(std::move(d)).toBytes();
}

// ---- EngineData & TySh Text (after PhotoCraft crates/text/src/{engine_data,psd}.rs) ----
namespace {

struct EdVal {
    enum Kind { Dict, Array, Str, Int, Real, Bool, Name } kind = Dict;
    std::vector<std::pair<std::string, EdVal>> dict;
    std::vector<EdVal> arr;
    std::string str;
    int64_t i64 = 0;
    double dbl = 0.0;
    bool b = false;

    const EdVal* get(const char* k) const {
        if (kind != Dict) return nullptr;
        for (const auto& kv : dict) if (kv.first == k) return &kv.second;
        return nullptr;
    }
    const EdVal* path(std::initializer_list<const char*> keys) const {
        const EdVal* cur = this;
        for (const char* k : keys) {
            if (!cur) return nullptr;
            cur = cur->get(k);
        }
        return cur;
    }
    std::optional<double> asF64() const {
        if (kind == Int) return double(i64);
        if (kind == Real && std::isfinite(dbl)) return dbl;
        return std::nullopt;
    }
    std::optional<int64_t> asI64() const {
        if (kind == Int) return i64;
        if (kind == Real && std::isfinite(dbl)) return int64_t(dbl);
        return std::nullopt;
    }
    std::optional<bool> asBool() const {
        if (kind == Bool) return b;
        if (kind == Int) return i64 != 0;
        return std::nullopt;
    }
};

struct EdParser {
    const uint8_t* b = nullptr;
    size_t n = 0;
    size_t i = 0;

    void ws() {
        while (i < n && (b[i] == ' ' || b[i] == '\t' || b[i] == '\r' || b[i] == '\n' || b[i] == 0)) ++i;
    }
    std::string readName() {
        if (i < n && b[i] == '/') ++i;
        std::string s;
        while (i < n) {
            const uint8_t c = b[i];
            if (c <= 0x20 || c == '/' || c == '<' || c == '>' || c == '[' || c == ']' || c == '(' || c == ')') break;
            s.push_back(char(c));
            ++i;
        }
        return s;
    }
    bool parseVal(EdVal& out, int depth, bool allowPartial = false) {
        if (depth > 64) return false;
        ws();
        if (i >= n) return false;
        const uint8_t c = b[i];
        if (c == '<' && i + 1 < n && b[i + 1] == '<') {
            i += 2;
            out.kind = EdVal::Dict;
            for (;;) {
                ws();
                if (i >= n) return allowPartial;
                if (i + 1 < n && b[i] == '>' && b[i + 1] == '>') { i += 2; return true; }
                if (b[i] != '/') return allowPartial && !out.dict.empty();
                std::string k = readName();
                EdVal v;
                if (!parseVal(v, depth + 1, allowPartial)) {
                    if (allowPartial && !k.empty() && v.kind == EdVal::Dict && !v.dict.empty())
                        out.dict.emplace_back(std::move(k), std::move(v));
                    return allowPartial && !out.dict.empty();
                }
                out.dict.emplace_back(std::move(k), std::move(v));
            }
        }
        if (c == '[') {
            ++i;
            out.kind = EdVal::Array;
            for (;;) {
                ws();
                if (i >= n) return allowPartial;
                if (b[i] == ']') { ++i; return true; }
                EdVal v;
                if (!parseVal(v, depth + 1, allowPartial)) return allowPartial && !out.arr.empty();
                out.arr.push_back(std::move(v));
            }
        }
        if (c == '(') {
            ++i;
            std::vector<uint8_t> raw;
            int parens = 1;
            while (i < n && parens > 0) {
                const uint8_t ch = b[i++];
                if (ch == '\\' && i < n) {
                    const uint8_t esc = b[i++];
                    switch (esc) {
                        case 'n': raw.push_back('\n'); break;
                        case 'r': raw.push_back('\r'); break;
                        case 't': raw.push_back('\t'); break;
                        case 'b': raw.push_back('\b'); break;
                        case 'f': raw.push_back('\f'); break;
                        case '(': case ')': case '\\': raw.push_back(esc); break;
                        default:
                            if (esc >= '0' && esc <= '7') {
                                int val = esc - '0';
                                for (int k = 0; k < 2 && i < n && b[i] >= '0' && b[i] <= '7'; ++k)
                                    val = val * 8 + (b[i++] - '0');
                                raw.push_back(uint8_t(val & 0xFF));
                            } else raw.push_back(esc);
                            break;
                    }
                } else if (ch == '(') {
                    ++parens;
                    raw.push_back(ch);
                } else if (ch == ')') {
                    --parens;
                    if (parens > 0) raw.push_back(ch);
                } else {
                    raw.push_back(ch);
                }
            }
            if (parens != 0 && !allowPartial) return false;
            out.kind = EdVal::Str;
            if (raw.size() >= 2 && raw[0] == 0xFE && raw[1] == 0xFF) {
                std::vector<uint16_t> units;
                for (size_t k = 2; k + 1 < raw.size(); k += 2) {
                    units.push_back(uint16_t((uint16_t(raw[k]) << 8) | uint16_t(raw[k + 1])));
                }
                out.str = utf16ToUtf8(units, false);
            } else {
                out.str.assign(reinterpret_cast<const char*>(raw.data()), raw.size());
            }
            return true;
        }
        if (c == '/') {
            out.kind = EdVal::Name;
            out.str = readName();
            return true;
        }
        // Token: true, false, nan/inf, or number
        const size_t start = i;
        while (i < n) {
            const uint8_t ch = b[i];
            if (ch <= 0x20 || ch == '/' || ch == '<' || ch == '>' || ch == '[' || ch == ']' || ch == '(' || ch == ')') break;
            ++i;
        }
        const std::string tok(reinterpret_cast<const char*>(b + start), i - start);
        if (tok == "true") { out.kind = EdVal::Bool; out.b = true; return true; }
        if (tok == "false") { out.kind = EdVal::Bool; out.b = false; return true; }
        if (tok.empty()) return false;
        std::string lo = tok;
        for (char& ch : lo) ch = char(std::tolower((unsigned char)ch));
        if (lo == "nan" || lo == "-nan" || lo == "+nan") {
            out.kind = EdVal::Real; out.dbl = std::numeric_limits<double>::quiet_NaN(); return true;
        }
        if (lo == "inf" || lo == "+inf" || lo == "infinity" || lo == "+infinity") {
            out.kind = EdVal::Real; out.dbl = std::numeric_limits<double>::infinity(); return true;
        }
        if (lo == "-inf" || lo == "-infinity") {
            out.kind = EdVal::Real; out.dbl = -std::numeric_limits<double>::infinity(); return true;
        }
        const bool isFloat = (tok.find('.') != std::string::npos || tok.find('e') != std::string::npos || tok.find('E') != std::string::npos);
        char* endp = nullptr;
        if (isFloat) {
            out.kind = EdVal::Real;
            out.dbl = std::strtod(tok.c_str(), &endp);
            return endp != tok.c_str();
        }
        out.kind = EdVal::Int;
        out.i64 = std::strtoll(tok.c_str(), &endp, 10);
        return endp != tok.c_str();
    }
};

static bool edParseTxt2(const uint8_t* data, size_t len, EdVal& out) {
    if (!data || !len) return false;
    std::vector<uint8_t> wrapped;
    wrapped.reserve(len + 4);
    wrapped.push_back('<'); wrapped.push_back('<');
    wrapped.insert(wrapped.end(), data, data + len);
    wrapped.push_back('>'); wrapped.push_back('>');
    EdParser ep{wrapped.data(), wrapped.size(), 0};
    return ep.parseVal(out, 0, true) && out.kind == EdVal::Dict;
}

static std::vector<double> edArrF64(const EdVal* v, size_t cap = 65536) {
    std::vector<double> out;
    if (!v || v->kind != EdVal::Array) return out;
    const size_t n = std::min(v->arr.size(), cap);
    out.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        if (auto d = v->arr[i].asF64()) out.push_back(*d);
    }
    return out;
}

static bool descRect(const Descriptor& td, const char* key, double out[4]) {
    const Descriptor* r = dDesc(td, key);
    if (!r) return false;
    auto num = [&](const char* k) -> std::optional<double> {
        const Value* v = r->get(k);
        if (!v) return std::nullopt;
        if (v->kind == Value::Double && std::isfinite(v->dbl)) return v->dbl;
        if (v->kind == Value::UnitFloat && std::isfinite(v->dbl)) return v->dbl;
        if (v->kind == Value::Integer) return double(v->i32);
        return std::nullopt;
    };
    auto l = num("Left"), t = num("Top "), rg = num("Rght"), b = num("Btom");
    if (!l || !t || !rg || !b) return false;
    if (!(*rg > *l && *b > *t)) return false;
    out[0] = *l; out[1] = *t; out[2] = *rg; out[3] = *b;
    return true;
}

static std::string normalizePsdText(std::string s) {
    if (!s.empty() && s.back() == '\r') s.pop_back();
    for (char& ch : s) if (ch == '\r') ch = '\n';
    return s;
}

// after PhotoCraft (crates/text/src/psd/import.rs object_frame & layer_frame)
static const EdVal* findTxt2Frame(const EdVal& txt2, const Descriptor& td, const std::string& layerText, bool namedFallback) {
    const Value* idxVal = td.get("TextIndex");
    if (!idxVal || idxVal->kind != Value::Integer || idxVal->i32 < 0) return nullptr;
    const size_t index = size_t(idxVal->i32);
    const EdVal* objs = txt2.path({"1", "1"});
    if (!objs || objs->kind != EdVal::Array || index >= objs->arr.size()) return nullptr;
    const EdVal& obj = objs->arr[index];
    if (const EdVal* txtVal = obj.path({"0", "0"}); txtVal && txtVal->kind == EdVal::Str) {
        if (!layerText.empty() && normalizePsdText(txtVal->str) != layerText) return nullptr;
    }
    int64_t frameIdx = -1;
    if (const EdVal* strikes = obj.path({"1", "2"}); strikes && strikes->kind == EdVal::Array && !strikes->arr.empty()) {
        if (const EdVal* parts = strikes->arr[0].get("6"); parts && parts->kind == EdVal::Array) {
            for (const EdVal& part : parts->arr) {
                if (const EdVal* f = part.get("10"); f && f->asI64()) { frameIdx = *f->asI64(); break; }
            }
        }
    }
    if (frameIdx < 0 && namedFallback) {
        if (const EdVal* view = obj.path({"1", "0"}); view && view->kind == EdVal::Array && !view->arr.empty()) {
            if (const EdVal* f = view->arr[0].get("0"); f && f->asI64()) frameIdx = *f->asI64();
        }
    }
    if (frameIdx < 0) return nullptr;
    const EdVal* frames = txt2.path({"0", "8", "0"});
    if (!frames || frames->kind != EdVal::Array || size_t(frameIdx) >= frames->arr.size()) return nullptr;
    return frames->arr[size_t(frameIdx)].get("0");
}

static int64_t txt2FrameKind(const EdVal* frame) {
    if (!frame) return 0;
    if (const EdVal* k = frame->path({"2", "0"}); k && k->asI64()) return *k->asI64();
    return 0;
}

// after PhotoCraft (crates/text/src/psd_path.rs segments / read_shape)
static bool parseTxt2FrameSegments(const EdVal& frame, std::vector<std::array<double, 8>>& segsOut, bool& closedOut, std::string& errOut) {
    static constexpr size_t MAX_SEGS = 4096;
    static constexpr double SAME = 1e-3;
    const EdVal* raw = frame.path({"1", "0"});
    if (!raw || raw->kind != EdVal::Array) { errOut = "the frame has no path"; return false; }
    std::vector<double> v;
    v.reserve(raw->arr.size());
    for (const EdVal& item : raw->arr) {
        auto d = item.asF64();
        if (!d) { errOut = "a path coordinate is not a number"; return false; }
        v.push_back(*d);
    }
    if (v.empty() || (v.size() % 8) != 0) { errOut = "its path does not hold whole curve segments"; return false; }
    if (v.size() / 8 > MAX_SEGS) { errOut = "its path has too many segments"; return false; }
    double fm[6] = {1, 0, 0, 1, 0, 0};
    if (const EdVal* mVal = frame.path({"2", "2"})) {
        auto mv = edArrF64(mVal, 16);
        if (mv.size() != 6) { errOut = "its frame matrix is not six numbers"; return false; }
        const double det = mv[0] * mv[3] - mv[1] * mv[2];
        if (!std::isfinite(det) || std::fabs(det) <= 1e-12) { errOut = "its frame matrix is degenerate"; return false; }
        for (int k = 0; k < 6; ++k) fm[k] = mv[k];
    }
    auto xform = [&](double x, double y, double& ox, double& oy) {
        ox = fm[0] * x + fm[2] * y + fm[4];
        oy = fm[1] * x + fm[3] * y + fm[5];
    };
    const size_t nseg = v.size() / 8;
    segsOut.clear(); segsOut.reserve(nseg);
    double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
    for (size_t s = 0; s < nseg; ++s) {
        std::array<double, 8> seg{};
        for (int p = 0; p < 4; ++p) {
            xform(v[s * 8 + p * 2], v[s * 8 + p * 2 + 1], seg[p * 2], seg[p * 2 + 1]);
            if (!std::isfinite(seg[p * 2]) || !std::isfinite(seg[p * 2 + 1])) { errOut = "its path is out of range"; return false; }
            x0 = std::min(x0, seg[p * 2]); x1 = std::max(x1, seg[p * 2]);
            y0 = std::min(y0, seg[p * 2 + 1]); y1 = std::max(y1, seg[p * 2 + 1]);
        }
        if (s > 0) {
            const auto& prev = segsOut.back();
            if (std::hypot(prev[6] - seg[0], prev[7] - seg[1]) > SAME) { errOut = "its path has more than one piece"; return false; }
        }
        segsOut.push_back(seg);
    }
    if (x1 - x0 <= SAME && y1 - y0 <= SAME) { errOut = "its path has no length"; return false; }
    closedOut = std::hypot(segsOut.back()[6] - segsOut.front()[0], segsOut.back()[7] - segsOut.front()[1]) <= SAME;
    return true;
}

static bool txt2FrameBounds(const EdVal& frame, double out[4]) {
    std::vector<std::array<double, 8>> segs;
    bool closed = false; std::string dummy;
    if (!parseTxt2FrameSegments(frame, segs, closed, dummy) || segs.empty()) return false;
    double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
    for (const auto& s : segs) {
        for (int p = 0; p < 4; ++p) {
            x0 = std::min(x0, s[p * 2]); x1 = std::max(x1, s[p * 2]);
            y0 = std::min(y0, s[p * 2 + 1]); y1 = std::max(y1, s[p * 2 + 1]);
        }
    }
    if (!(x1 > x0 && y1 > y0)) return false;
    out[0] = x0; out[1] = y0; out[2] = x1; out[3] = y1;
    return true;
}

static bool txt2ReadPathShape(const EdVal& frame, BezierPath& outPath, float& outStart, bool& outFlip, std::string& errOut) {
    std::vector<std::array<double, 8>> segs;
    bool closed = false;
    if (!parseTxt2FrameSegments(frame, segs, closed, errOut)) return false;
    Subpath sp;
    sp.closed = closed;
    sp.op = PATH_COMBINE;
    for (size_t i = 0; i < segs.size(); ++i) {
        const auto& s = segs[i];
        const double ix = (i > 0) ? segs[i - 1][4] : (closed ? segs.back()[4] : s[0]);
        const double iy = (i > 0) ? segs[i - 1][5] : (closed ? segs.back()[5] : s[1]);
        Knot k;
        k.ax = float(s[0]); k.ay = float(s[1]);
        k.ix = float(ix); k.iy = float(iy);
        k.ox = float(s[2]); k.oy = float(s[3]);
        const double dax = ix - s[0], day = iy - s[1], dbx = s[2] - s[0], dby = s[3] - s[1];
        const double la = std::hypot(dax, day), lb = std::hypot(dbx, dby);
        k.smooth = (la > 1e-3 && lb > 1e-3 && std::fabs(dax * dby - day * dbx) <= 1e-3 * la * lb && dax * dbx + day * dby < 0.0);
        sp.knots.push_back(k);
    }
    if (!closed) {
        const auto& last = segs.back();
        Knot k; k.ax = float(last[6]); k.ay = float(last[7]);
        k.ix = float(last[4]); k.iy = float(last[5]);
        k.ox = k.ax; k.oy = k.ay; k.smooth = false;
        sp.knots.push_back(k);
    } else if (!sp.knots.empty()) {
        std::rotate(sp.knots.rbegin(), sp.knots.rbegin() + 1, sp.knots.rend());
    }
    outPath = {std::move(sp)};
    outFlip = false;
    if (const EdVal* fl = frame.path({"2", "11", "0"}); fl && fl->asBool()) outFlip = *fl->asBool();
    outStart = 0.0f;
    if (const EdVal* rng = frame.path({"2", "6"})) {
        auto rv = edArrF64(rng, 4);
        if (!rv.empty() && rv[0] >= 0.0 && rv[0] <= double(segs.size())) {
            double acc = 0.0;
            for (size_t i = 0; i < segs.size(); ++i) {
                const auto& s = segs[i];
                const double tMax = std::clamp(rv[0] - double(i), 0.0, 1.0);
                if (tMax <= 0.0) break;
                double px = s[0], py = s[1];
                const int steps = 16;
                for (int k = 1; k <= steps; ++k) {
                    const double t = tMax * double(k) / steps, u = 1.0 - t;
                    const double nx = u*u*u*s[0] + 3*u*u*t*s[2] + 3*u*t*t*s[4] + t*t*t*s[6];
                    const double ny = u*u*u*s[1] + 3*u*u*t*s[3] + 3*u*t*t*s[5] + t*t*t*s[7];
                    acc += std::hypot(nx - px, ny - py);
                    px = nx; py = ny;
                }
                if (tMax < 1.0) break;
            }
            outStart = float(acc);
        }
    }
    return true;
}

static const EdVal* edLookup(const EdVal* primary, const std::vector<const EdVal*>& fallbacks, const char* key) {
    if (primary) {
        if (const EdVal* v = primary->get(key)) return v;
    }
    for (const EdVal* b : fallbacks) {
        if (b) {
            if (const EdVal* v = b->get(key)) return v;
        }
    }
    return nullptr;
}

static const EdVal* findNamedSheet(const EdVal* set, const EdVal* sheet) {
    if (!set || set->kind != EdVal::Array || !sheet) return nullptr;
    if (const EdVal* par = sheet->get("Parent"); par && par->asI64()) {
        const int64_t idx = *par->asI64();
        if (idx >= 0 && size_t(idx) < set->arr.size()) return &set->arr[size_t(idx)];
    }
    if (const EdVal* nm = sheet->get("Name"); nm && nm->kind == EdVal::Str) {
        for (const EdVal& item : set->arr) {
            if (const EdVal* in = item.get("Name"); in && in->kind == EdVal::Str && in->str == nm->str) return &item;
        }
    }
    return nullptr;
}

static void mulAffine(const double a[6], const double b[6], double out[6]) {
    out[0] = a[0] * b[0] + a[2] * b[1];
    out[1] = a[1] * b[0] + a[3] * b[1];
    out[2] = a[0] * b[2] + a[2] * b[3];
    out[3] = a[1] * b[2] + a[3] * b[3];
    out[4] = a[0] * b[4] + a[2] * b[5] + a[4];
    out[5] = a[1] * b[4] + a[3] * b[5] + a[5];
}

static void applyAffineToText(const double m[6], Text& outText) {
    outText.x = float(m[4]);
    outText.y = float(m[5]);
    const double sx = std::hypot(m[0], m[1]);
    const double sy = std::hypot(m[2], m[3]);
    outText.scaleX = (sx > 1e-6) ? float(sx) : 1.0f;
    outText.scaleY = (sy > 1e-6) ? float(sy) : 1.0f;
    outText.rotation = float(std::atan2(m[1], m[0]) * (180.0 / 3.14159265358979323846));
}

static std::string escapeEdUtf16(const std::string& utf8) {
    auto units = utf8ToUtf16(utf8);
    std::string out = "(";
    auto pushByte = [&](uint8_t c) {
        if (c == '(' || c == ')' || c == '\\') out.push_back('\\');
        out.push_back(char(c));
    };
    pushByte(0xFE);
    pushByte(0xFF);
    for (uint16_t u : units) {
        pushByte(uint8_t(u >> 8));
        pushByte(uint8_t(u));
    }
    out.push_back(')');
    return out;
}

} // namespace

// after PhotoCraft (crates/text/src/psd.rs parse_tysh, import.rs text_layer_from_tysh / apply_txt2_path / apply_txt2_frame)
bool parseTyshText(const uint8_t* data, size_t len, float dpi,
                   const uint8_t* txt2Data, size_t txt2Len,
                   Text& outText, Fill& outFill, std::string* warningOut) {
    if (warningOut) warningOut->clear();
    if (len < 56) return false;
    bool ok = true;
    double m[6] = {};
    for (int i = 0; i < 6; ++i) {
        m[i] = rdf64(data, len, 2 + size_t(i) * 8, ok);
        if (!ok || !std::isfinite(m[i]) || std::fabs(m[i]) > double((std::numeric_limits<int32_t>::max)())) return false;
    }
    VersionedDescriptor vd;
    size_t used = 0;
    if (VersionedDescriptor::parsePrefix(data + 52, len - 52, vd, used)) return false;
    const Descriptor& td = vd.descriptor;

    outText = Text{};
    outFill = Fill{};
    outFill.kind = FILL_SOLID;
    outFill.colour[0] = outFill.colour[1] = outFill.colour[2] = 0.0f;

    outText.str = normalizePsdText(dText(td, "Txt ").value_or(""));
    outText.vertical = (dEnum(td, "Ornt") == std::string("Vrtc"));
    auto anta = dEnum(td, "AntA");
    if (anta == "Anno" || anta == "antiAliasNone") outText.antiAlias = TextAntiAlias::None;
    else if (anta == "antiAliasSharp" || anta == "AnSh") outText.antiAlias = TextAntiAlias::Sharp;
    else if (anta == "AnCr" || anta == "antiAliasCrisp") outText.antiAlias = TextAntiAlias::Crisp;
    else if (anta == "AnSt" || anta == "antiAliasStrong") outText.antiAlias = TextAntiAlias::Strong;
    else outText.antiAlias = TextAntiAlias::Smooth;

    applyAffineToText(m, outText);

    // Optional warp descriptor + trailing 4 x f32 bounds (after PhotoCraft psd.rs parse_tysh)
    const size_t afterText = 52 + used;
    double trailBounds[4] = {0, 0, 0, 0};
    bool hasTrailBounds = false;
    if (afterText + 6 <= len) {
        size_t wused = 0;
        VersionedDescriptor wvd;
        if (afterText + 2 < len && !VersionedDescriptor::parsePrefix(data + afterText + 2, len - (afterText + 2), wvd, wused)) {
            const Descriptor& wd = wvd.descriptor;
            const std::string ws = dEnum(wd, "warpStyle").value_or("warpNone");
            if (ws != "warpNone") {
                outText.warpStyle = ws;
                outText.warpBend = std::clamp(dF(wd, "warpValue", 0.0f), -100.0f, 100.0f);
                outText.warpHDistort = std::clamp(dF(wd, "warpPerspective", 0.0f), -100.0f, 100.0f);
                outText.warpVDistort = std::clamp(dF(wd, "warpPerspectiveOther", 0.0f), -100.0f, 100.0f);
                outText.warpHorizontal = (dEnum(wd, "warpRotate") != std::string("Vrtc"));
            }
            const size_t tailOff = afterText + 2 + wused;
            if (tailOff + 16 <= len) {
                for (int k = 0; k < 4; ++k) {
                    const size_t o = tailOff + size_t(k) * 4;
                    const uint32_t bits = (uint32_t(data[o]) << 24) | (uint32_t(data[o + 1]) << 16) |
                                          (uint32_t(data[o + 2]) << 8) | uint32_t(data[o + 3]);
                    float fv = 0.0f; memcpy(&fv, &bits, 4);
                    trailBounds[k] = double(fv);
                }
                if (std::isfinite(trailBounds[0]) && std::isfinite(trailBounds[1]) &&
                    std::isfinite(trailBounds[2]) && std::isfinite(trailBounds[3]) &&
                    trailBounds[2] > trailBounds[0] && trailBounds[3] > trailBounds[1]) {
                    hasTrailBounds = true;
                }
            }
        }
    }

    // Parse optional global Txt2 block
    EdVal txt2Root;
    const bool haveTxt2 = (txt2Data && txt2Len > 0 && edParseTxt2(txt2Data, txt2Len, txt2Root));

    // Parse EngineData (allowing partial / truncated EngineData recovery)
    EdVal root;
    bool haveEd = false;
    if (const Value* edRaw = td.get("EngineData"); edRaw && edRaw->kind == Value::RawData && !edRaw->bytes.empty()) {
        EdParser ep{edRaw->bytes.data(), edRaw->bytes.size(), 0};
        haveEd = ep.parseVal(root, 0, true) && root.kind == EdVal::Dict;
    }

    bool isBox = false;
    bool declaredBox = false;
    bool hasPointBaseZero = false;
    double boxRect[4] = {0, 0, 0, 0};

    if (haveEd) {
        if (outText.str.empty()) {
            if (const EdVal* et = root.path({"EngineDict", "Editor", "Text"}); et && et->kind == EdVal::Str) {
                outText.str = normalizePsdText(et->str);
            }
        }
        if (!dEnum(td, "Ornt").has_value()) {
            if (const EdVal* wd = root.path({"EngineDict", "Rendered", "Shapes", "WritingDirection"}); wd && wd->asI64() == 2) {
                outText.vertical = true;
            }
        }
        if (!anta.has_value()) {
            if (const EdVal* ea = root.path({"EngineDict", "AntiAlias"}); ea && ea->asI64()) {
                const int64_t a = *ea->asI64();
                if (a == 0) outText.antiAlias = TextAntiAlias::None;
                else if (a == 1) outText.antiAlias = TextAntiAlias::Crisp;
                else if (a == 2) outText.antiAlias = TextAntiAlias::Strong;
                else if (a == 4) outText.antiAlias = TextAntiAlias::Sharp;
                else outText.antiAlias = TextAntiAlias::Smooth;
            }
        }

        // Shape detection (after PhotoCraft import.rs + partial EngineData fallback)
        if (const EdVal* ch = root.path({"EngineDict", "Rendered", "Shapes", "Children"}); ch && ch->kind == EdVal::Array && !ch->arr.empty()) {
            const EdVal& sh = ch->arr[0];
            std::optional<int64_t> st = sh.get("ShapeType") ? sh.get("ShapeType")->asI64() : std::nullopt;
            if (!st) {
                if (const EdVal* st2 = sh.path({"Cookie", "Photoshop", "ShapeType"})) st = st2->asI64();
            }
            if (!st) {
                if (const EdVal* st3 = sh.path({"Cookie", "Photoshop", "Base", "ShapeType"})) st = st3->asI64();
            }
            if (st && *st == 1) declaredBox = true;

            if (const EdVal* bb = sh.path({"Cookie", "Photoshop", "BoxBounds"})) {
                auto bv = edArrF64(bb, 8);
                if (bv.size() >= 4 && bv[2] > bv[0] && bv[3] > bv[1]) {
                    isBox = true;
                    declaredBox = true;
                    for (int k = 0; k < 4; ++k) boxRect[k] = bv[k];
                }
            }
            if (!isBox) {
                if (const EdVal* pb = sh.path({"Cookie", "Photoshop", "PointBase"})) {
                    auto pv = edArrF64(pb, 4);
                    if (pv.size() == 2 && pv[0] == 0.0 && pv[1] == 0.0) hasPointBaseZero = true;
                }
            }
        }

        // StyleSheet & ParagraphSheet cascade (after PhotoCraft crates/text/src/psd/import.rs #3795)
        const EdVal* res = root.get("ResourceDict");
        if (!res) res = root.get("DocumentResources");
        const EdVal* styleSet = res ? res->get("StyleSheetSet") : nullptr;
        const EdVal* paraSet = res ? res->get("ParagraphSheetSet") : nullptr;
        auto sheetAt = [](const EdVal* set, const EdVal* resDict, const char* idxKey) -> const EdVal* {
            if (!set || set->kind != EdVal::Array || set->arr.empty()) return nullptr;
            if (resDict) {
                if (const EdVal* iv = resDict->get(idxKey); iv && iv->asI64()) {
                    const int64_t i = *iv->asI64();
                    if (i >= 0 && size_t(i) < set->arr.size()) return &set->arr[size_t(i)];
                }
            }
            return &set->arr[0];
        };
        const EdVal* normalStyle = sheetAt(styleSet, res, "TheNormalStyleSheet");
        const EdVal* normalPara = sheetAt(paraSet, res, "TheNormalParagraphSheet");

        // Paragraph sheet (RunArray[0] -> DefaultRunData -> ParagraphSheetSet -> TheNormalParagraphSheet)
        const EdVal* paraSheet = nullptr;
        if (const EdVal* pra = root.path({"EngineDict", "ParagraphRun", "RunArray"}); pra && pra->kind == EdVal::Array && !pra->arr.empty())
            paraSheet = pra->arr[0].get("ParagraphSheet");
        if (!paraSheet) paraSheet = root.path({"EngineDict", "ParagraphRun", "DefaultRunData", "ParagraphSheet"});
        const EdVal* paraParent = findNamedSheet(paraSet, paraSheet);
        std::vector<const EdVal*> paraFallbacks;
        if (paraParent) paraFallbacks.push_back(paraParent->get("Properties"));
        if (normalPara) paraFallbacks.push_back(normalPara->get("Properties"));
        const EdVal* paraProps = paraSheet ? paraSheet->get("Properties") : nullptr;

        if (const EdVal* jv = edLookup(paraProps, paraFallbacks, "Justification"); jv && jv->asI64()) {
            const int64_t j = *jv->asI64();
            if (j == 2) outText.align = 1;
            else if (j == 1) outText.align = 2;
            else if (j >= 3 && j <= 6) outText.align = int(j);
            else outText.align = 0;
        }

        // Character style sheet (RunArray[0] -> DefaultRunData -> StyleSheetSet -> para DefaultStyleSheet -> TheNormalStyleSheet)
        const EdVal* charSheet = nullptr;
        if (const EdVal* sra = root.path({"EngineDict", "StyleRun", "RunArray"}); sra && sra->kind == EdVal::Array && !sra->arr.empty())
            charSheet = sra->arr[0].get("StyleSheet");
        if (!charSheet) charSheet = root.path({"EngineDict", "StyleRun", "DefaultRunData", "StyleSheet"});
        const EdVal* charParent = findNamedSheet(styleSet, charSheet);
        const EdVal* paraDefaultChar = nullptr;
        for (const EdVal* cand : {paraSheet, paraParent}) {
            if (!cand || !styleSet || styleSet->kind != EdVal::Array) continue;
            if (const EdVal* ds = cand->get("DefaultStyleSheet"); ds && ds->asI64()) {
                const int64_t idx = *ds->asI64();
                if (idx >= 0 && size_t(idx) < styleSet->arr.size()) { paraDefaultChar = &styleSet->arr[size_t(idx)]; break; }
            }
        }
        std::vector<const EdVal*> charFallbacks;
        if (charParent) charFallbacks.push_back(charParent->get("StyleSheetData"));
        if (paraDefaultChar) charFallbacks.push_back(paraDefaultChar->get("StyleSheetData"));
        if (normalStyle) charFallbacks.push_back(normalStyle->get("StyleSheetData"));
        const EdVal* sd = charSheet ? charSheet->get("StyleSheetData") : nullptr;

        (void)dpi;
        if (const EdVal* fs = edLookup(sd, charFallbacks, "FontSize"); fs && fs->asF64()) {
            const double v = *fs->asF64();
            if (v > 0.0 && v <= 1e6) outText.size = std::clamp(float(v), 1.0f, 2000.0f);
        }
        if (const EdVal* tr = edLookup(sd, charFallbacks, "Tracking"); tr && tr->asF64()) {
            const double v = *tr->asF64();
            if (std::fabs(v) <= 1e6) outText.tracking = float(v);
        }
        const EdVal* autoLead = edLookup(sd, charFallbacks, "AutoLeading");
        if (const EdVal* ld = edLookup(sd, charFallbacks, "Leading"); ld && ld->asF64() && *ld->asF64() > 0.0 && *ld->asF64() <= 1e6 &&
            !(autoLead && autoLead->asBool() == true)) {
            outText.leading = std::clamp(float(*ld->asF64()) / (std::max)(outText.size, 1.0f), 0.2f, 10.0f);
        }
        if (const EdVal* fc = edLookup(sd, charFallbacks, "FillColor")) {
            if (const EdVal* vals = fc->get("Values"); vals && vals->kind == EdVal::Array) {
                auto cv = edArrF64(vals, 8);
                if (cv.size() == vals->arr.size()) {
                    if (cv.size() == 4) {
                        outFill.colour[0] = std::clamp(float(cv[1]), 0.0f, 1.0f);
                        outFill.colour[1] = std::clamp(float(cv[2]), 0.0f, 1.0f);
                        outFill.colour[2] = std::clamp(float(cv[3]), 0.0f, 1.0f);
                    } else if (cv.size() == 2) {
                        const float g = std::clamp(float(cv[1]), 0.0f, 1.0f);
                        outFill.colour[0] = outFill.colour[1] = outFill.colour[2] = g;
                    } else if (cv.size() == 5) {
                        const float c = std::clamp(float(cv[1]), 0.0f, 1.0f);
                        const float mg = std::clamp(float(cv[2]), 0.0f, 1.0f);
                        const float y = std::clamp(float(cv[3]), 0.0f, 1.0f);
                        const float k = std::clamp(float(cv[4]), 0.0f, 1.0f);
                        outFill.colour[0] = (1.0f - c) * (1.0f - k);
                        outFill.colour[1] = (1.0f - mg) * (1.0f - k);
                        outFill.colour[2] = (1.0f - y) * (1.0f - k);
                    }
                }
            }
        }
    }

    // Txt2 frame lookup (for area/box fallback, type-on-path, and frame matrix #1317 / #7962)
    const EdVal* txt2FrameNamed = haveTxt2 ? findTxt2Frame(txt2Root, td, outText.str, true) : nullptr;
    const EdVal* txt2FrameStrict = haveTxt2 ? findTxt2Frame(txt2Root, td, outText.str, false) : nullptr;
    const int64_t fKind = txt2FrameKind(txt2FrameNamed);

    // Area (paragraph) type fallback when EngineData is partial or missing BoxBounds:
    if (!isBox && (declaredBox || fKind == 1)) {
        double fb[4] = {0, 0, 0, 0};
        bool found = false;
        if (txt2FrameNamed && txt2FrameBounds(*txt2FrameNamed, fb)) found = true;
        else if (descRect(td, "bounds", fb)) found = true;
        else if (descRect(td, "boundingBox", fb)) found = true;
        else if (hasTrailBounds) { for (int k = 0; k < 4; ++k) fb[k] = trailBounds[k]; found = true; }
        if (found) {
            isBox = true;
            for (int k = 0; k < 4; ++k) boxRect[k] = fb[k];
        }
    }

    // Type on a path from Txt2 frame (/2 /0 == 2, after PhotoCraft psd_path.rs & psd_import.rs:568-574)
    bool gotPath = false;
    if (txt2FrameNamed && fKind == 2) {
        BezierPath p; float startArc = 0.0f; bool flip = false; std::string pathErr;
        if (txt2ReadPathShape(*txt2FrameNamed, p, startArc, flip, pathErr)) {
            outText.path = std::move(p);
            outText.pathText = true;
            outText.pathStart = startArc;
            outText.pathFlip = flip;
            outText.boxWidth = 0.0f;
            outText.boxHeight = 0.0f;
            gotPath = true;
        } else {
            if (!isBox) {
                double fb[4] = {0, 0, 0, 0};
                if (descRect(td, "bounds", fb) || descRect(td, "boundingBox", fb)) {
                    isBox = true;
                    for (int k = 0; k < 4; ++k) boxRect[k] = fb[k];
                }
            }
            if (warningOut) {
                *warningOut = std::string("its type path could not be read (") + pathErr +
                              "); it opens as " + (isBox ? "paragraph" : "point") + " text";
            }
        }
    }

    // Apply Txt2 frame transform (#1317, after PhotoCraft import.rs apply_txt2_frame)
    double curM[6] = {m[0], m[1], m[2], m[3], m[4], m[5]};
    if (!gotPath && txt2FrameStrict) {
        double fm[6] = {1, 0, 0, 1, 0, 0};
        if (const EdVal* mvVal = txt2FrameStrict->path({"2", "2"})) {
            auto mv = edArrF64(mvVal, 8);
            if (mv.size() == 6) for (int k = 0; k < 6; ++k) fm[k] = mv[k];
        }
        double at[6] = {1, 0, 0, 1, 0, 0};
        if (!isBox) {
            auto pv = edArrF64(txt2FrameStrict->get("0"), 4);
            if (pv.size() == 2) { at[4] = pv[0]; at[5] = pv[1]; }
        }
        double toText[6] = {};
        mulAffine(fm, at, toText);
        const bool isIdent = std::fabs(toText[0] - 1.0) < 1e-12 && std::fabs(toText[1]) < 1e-12 &&
                             std::fabs(toText[2]) < 1e-12 && std::fabs(toText[3] - 1.0) < 1e-12 &&
                             std::fabs(toText[4]) < 1e-12 && std::fabs(toText[5]) < 1e-12;
        const double det = toText[0] * toText[3] - toText[1] * toText[2];
        double tb[4] = {};
        if (!isIdent && std::fabs(det) > 1e-9 && descRect(td, "bounds", tb)) {
            const double ox = isBox ? boxRect[0] : 0.0;
            const double oy = isBox ? boxRect[1] : 0.0;
            const double tx = toText[0] * ox + toText[2] * oy + toText[4];
            const double ty = toText[1] * ox + toText[3] * oy + toText[5];
            auto inside = [&](double px, double py) {
                return px >= tb[0] - 1.0 && px <= tb[2] + 1.0 && py >= tb[1] - 1.0 && py <= tb[3] + 1.0;
            };
            if (!inside(ox, oy) && inside(tx, ty)) {
                double combined[6] = {};
                mulAffine(m, toText, combined);
                if (std::all_of(combined, combined + 6, [](double v) { return std::isfinite(v); })) {
                    for (int k = 0; k < 6; ++k) curM[k] = combined[k];
                }
            }
        }
    }

    // Legacy point-text origin fallback (#1469, after PhotoCraft import.rs legacy_point_origin)
    if (!gotPath && !isBox && hasPointBaseZero) {
        double bb[4] = {};
        if (descRect(td, "boundingBox", bb)) {
            const double shiftedX = curM[0] * bb[0] + curM[2] * bb[1] + curM[4];
            const double shiftedY = curM[1] * bb[0] + curM[3] * bb[1] + curM[5];
            const double origDist = std::max(std::fabs(curM[4]), std::fabs(curM[5]));
            const double shiftDist = std::max(std::fabs(shiftedX), std::fabs(shiftedY));
            if (std::max(std::fabs(bb[0]), std::fabs(bb[1])) > 1024.0 && origDist > 4096.0 && shiftDist < origDist &&
                std::isfinite(shiftedX) && std::isfinite(shiftedY)) {
                curM[4] = shiftedX;
                curM[5] = shiftedY;
            }
        }
    }

    applyAffineToText(curM, outText);
    if (!gotPath && isBox) {
        outText.x = float(curM[0] * boxRect[0] + curM[2] * boxRect[1] + curM[4]);
        outText.y = float(curM[1] * boxRect[0] + curM[3] * boxRect[1] + curM[5]);
        outText.boxWidth = float(boxRect[2] - boxRect[0]);
        outText.boxHeight = float(boxRect[3] - boxRect[1]);
    }
    return true;
}

bool parseTyshText(const uint8_t* data, size_t len, float dpi, Text& outText, Fill& outFill) {
    return parseTyshText(data, len, dpi, nullptr, 0, outText, outFill, nullptr);
}

// after PhotoCraft (crates/text/src/psd.rs write_tysh & build.rs)
std::vector<uint8_t> writeTyshBlock(const Text& text, const Fill& fill, float dpi) {
    (void)dpi;
    std::string psText = text.str;
    for (char& ch : psText) if (ch == '\n') ch = '\r';
    std::string edText = psText + "\r";
    const size_t u16Len = utf8ToUtf16(edText).size();

    const int psJust = (text.align == 1) ? 2 : (text.align == 2 ? 1 : (text.align >= 3 && text.align <= 6 ? text.align : 0));
    bool isBox = (text.boxWidth > 0.0f && text.boxHeight > 0.0f && std::isfinite(text.boxWidth) && std::isfinite(text.boxHeight));
    float bx0 = 0.0f, by0 = 0.0f, bx1 = text.boxWidth, by1 = text.boxHeight;
    if (!isBox && text.areaText && !text.path.empty()) {
        double ax0 = 1e300, ay0 = 1e300, ax1 = -1e300, ay1 = -1e300;
        bool finiteOk = true;
        for (const Subpath& sp : text.path) {
            for (const Knot& k : sp.knots) {
                const float pts[6] = {k.ax, k.ay, k.ix, k.iy, k.ox, k.oy};
                for (float v : pts) if (!std::isfinite(v)) finiteOk = false;
                if (!finiteOk) break;
                ax0 = std::min(ax0, double(k.ax)); ax1 = std::max(ax1, double(k.ax));
                ay0 = std::min(ay0, double(k.ay)); ay1 = std::max(ay1, double(k.ay));
            }
            if (!finiteOk) break;
        }
        if (finiteOk && ax1 > ax0 && ay1 > ay0) {
            isBox = true;
            bx0 = float(ax0); by0 = float(ay0); bx1 = float(ax1); by1 = float(ay1);
        }
    }
    char numBuf[512];
    std::string ed;
    ed += "<< /EngineDict << /Editor << /Text " + escapeEdUtf16(edText) + " >> ";
    ed += "/ParagraphRun << /DefaultRunData << /ParagraphSheet << /DefaultStyleSheet 0 /Properties << >> >> >> ";
    std::snprintf(numBuf, sizeof(numBuf), "/RunArray [ << /ParagraphSheet << /DefaultStyleSheet 0 /Properties << /Justification %d >> >> >> ] /RunLengthArray [ %zu ] >> ",
                  psJust, u16Len);
    ed += numBuf;
    ed += "/StyleRun << /DefaultRunData << /StyleSheet << /StyleSheetData << >> >> >> /RunArray [ << /StyleSheet << /StyleSheetData << /Font 0 ";
    std::snprintf(numBuf, sizeof(numBuf), "/FontSize %.4f /AutoLeading false /Leading %.4f /Tracking %d /FillFlag true /FillColor << /Type 1 /Values [ 1.0 %.5f %.5f %.5f ] >> ",
                  text.size, text.size * text.leading, int(std::round(text.tracking)),
                  std::clamp(fill.colour[0], 0.0f, 1.0f), std::clamp(fill.colour[1], 0.0f, 1.0f), std::clamp(fill.colour[2], 0.0f, 1.0f));
    ed += numBuf;
    ed += ">> >> >> ] ";
    std::snprintf(numBuf, sizeof(numBuf), "/RunLengthArray [ %zu ] >> ", u16Len);
    ed += numBuf;
    if (isBox) {
        std::snprintf(numBuf, sizeof(numBuf), "/Rendered << /Shapes << /WritingDirection %d /Children [ << /ShapeType 1 /Cookie << /Photoshop << /ShapeType 1 /BoxBounds [ %.4f %.4f %.4f %.4f ] >> >> >> ] >> >> ",
                      text.vertical ? 2 : 0, bx0, by0, bx1, by1);
    } else {
        std::snprintf(numBuf, sizeof(numBuf), "/Rendered << /Shapes << /WritingDirection %d /Children [ << /ShapeType 0 /Cookie << /Photoshop << /ShapeType 0 /PointBase [ 0.0 0.0 ] >> >> >> ] >> >> ",
                      text.vertical ? 2 : 0);
    }
    ed += numBuf;
    ed += ">> /ResourceDict << /FontSet [ << /Name " + escapeEdUtf16("ArialMT") + " /Script 0 /FontType 1 /Synthetic 0 >> ] >> >>";

    Descriptor td = Descriptor::make("TxLr");
    td.with("Txt ", Value::makeText(UnicodeString::fromUtf8Nul(psText)))
      .with("textGridding", Value::makeEnum("textGridding", "None"))
      .with("Ornt", Value::makeEnum("Ornt", text.vertical ? "Vrtc" : "Hrzn"))
      .with("AntA", Value::makeEnum("Annt", text.antiAlias == TextAntiAlias::None ? "Anno" : "AnSm"))
      .with("EngineData", Value::makeRawData(std::vector<uint8_t>(ed.begin(), ed.end())));
    if (isBox) {
        Descriptor bdesc = Descriptor::make("Rctn");
        bdesc.with("Left", Value::makeUnitFloat("#Pxl", bx0))
             .with("Top ", Value::makeUnitFloat("#Pxl", by0))
             .with("Rght", Value::makeUnitFloat("#Pxl", bx1))
             .with("Btom", Value::makeUnitFloat("#Pxl", by1));
        td.with("bounds", Value::makeDesc(bdesc));
    }

    Descriptor wd = Descriptor::make("warp");
    wd.with("warpStyle", Value::makeEnum("warpStyle", text.warpStyle.empty() ? "warpNone" : text.warpStyle))
      .with("warpValue", Value::makeDouble(double(text.warpBend)))
      .with("warpPerspective", Value::makeDouble(double(text.warpHDistort)))
      .with("warpPerspectiveOther", Value::makeDouble(double(text.warpVDistort)))
      .with("warpRotate", Value::makeEnum("Ornt", text.warpHorizontal ? "Hrzn" : "Vrtc"));

    const double rad = double(text.rotation) * (3.14159265358979323846 / 180.0);
    const double ca = std::cos(rad), sa = std::sin(rad);
    const double sx = (text.scaleX > 0.0f) ? double(text.scaleX) : 1.0;
    const double sy = (text.scaleY > 0.0f) ? double(text.scaleY) : 1.0;
    const double m[6] = {ca * sx, sa * sx, -sa * sy, ca * sy, double(text.x), double(text.y)};

    std::vector<uint8_t> out;
    putU16(out, 1);
    for (double v : m) putF64(out, v);
    putU16(out, 50);
    VersionedDescriptor::make(std::move(td)).write(out);
    putU16(out, 1);
    VersionedDescriptor::make(std::move(wd)).write(out);
    for (int i = 0; i < 4; ++i) putU32(out, 0); // bounds
    return out;
}

// ---- Slices resource 1050 (after PhotoCraft crates/psd/src/slices.rs, crates/io/src/slices_map.rs) ----

bool parseSlicesResource(const uint8_t* data, size_t len, std::vector<SliceRecord>& out) {
    out.clear();
    Reader r(data, len);
    uint32_t ver = 0;
    if (r.u32(ver)) return false;
    if (ver == 6) {
        int32_t dummy = 0;
        for (int i = 0; i < 4; ++i) if (r.i32(dummy)) return false;
        UnicodeString grpName;
        if (grpName.read(r)) return false;
        uint32_t count = 0;
        if (r.u32(count) || r.checkCount(count, 40)) return false;
        for (uint32_t i = 0; i < count; ++i) {
            SliceRecord sr;
            if (r.u32(sr.id) || r.u32(sr.groupId) || r.u32(sr.origin)) return false;
            if (sr.origin == 1) {
                uint32_t lid = 0;
                if (r.u32(lid)) return false;
                sr.layerId = lid;
            }
            UnicodeString nm;
            if (nm.read(r)) return false;
            sr.name = nm.toStringLossy();
            if (r.u32(sr.kind)) return false;
            int32_t x0 = 0, y0 = 0, x1 = 0, y1 = 0;
            if (r.i32(x0) || r.i32(y0) || r.i32(x1) || r.i32(y1)) return false;
            sr.rect = {x0, y0, x1, y1};
            UnicodeString skip;
            for (int k = 0; k < 4; ++k) if (skip.read(r)) return false; // url, target, message, alt
            uint8_t isHtml = 0;
            if (r.u8(isHtml)) return false;
            if (skip.read(r)) return false; // cell text
            uint32_t hAlign = 0, vAlign = 0;
            if (r.u32(hAlign) || r.u32(vAlign)) return false;
            if (r.skip(4)) return false; // ARGB color
            out.push_back(std::move(sr));
        }
        return true;
    }
    if (ver == 7 || ver == 8) {
        Descriptor d;
        if (!parsePrefixDesc(data + 4, len - 4, d)) return false;
        const Value* list = d.get("slices");
        if (!list || list->kind != Value::List) return true;
        for (const auto& it : list->list) {
            if (it.kind != Value::DescriptorObj || !it.desc) continue;
            SliceRecord sr;
            sr.id = uint32_t(dInt(*it.desc, "sliceID").value_or(0));
            sr.groupId = uint32_t(dInt(*it.desc, "groupID").value_or(0));
            auto orig = dEnum(*it.desc, "origin").value_or("user");
            sr.origin = (orig == "autoGenerated") ? 0 : ((orig == "layerGenerated" || orig == "layer") ? 1 : 2);
            sr.name = dText(*it.desc, "Nm  ").value_or("");
            if (const Descriptor* b = dDesc(*it.desc, "bounds")) {
                sr.rect.y0 = int(dInt(*b, "Top ").value_or(0));
                sr.rect.x0 = int(dInt(*b, "Left").value_or(0));
                sr.rect.y1 = int(dInt(*b, "Btom").value_or(0));
                sr.rect.x1 = int(dInt(*b, "Rght").value_or(0));
            }
            out.push_back(std::move(sr));
        }
        return true;
    }
    return false;
}

std::vector<uint8_t> writeSlicesResource(const Doc& doc) {
    std::vector<uint8_t> out;
    putU32(out, 6); // version 6
    putI32(out, 0); putI32(out, 0); putI32(out, doc.h); putI32(out, doc.w);
    UnicodeString::fromUtf8("Untitled").write(out);
    putU32(out, uint32_t(doc.slices.size()));
    for (const auto& s : doc.slices) {
        putU32(out, uint32_t(s.id));
        putU32(out, 0); // groupId
        putU32(out, 2); // user-drawn origin
        UnicodeString::fromUtf8(s.name).write(out);
        putU32(out, 1); // image
        putI32(out, s.rect.x0); putI32(out, s.rect.y0); putI32(out, s.rect.x1); putI32(out, s.rect.y1);
        for (int k = 0; k < 4; ++k) UnicodeString::fromUtf8("").write(out);
        putU8(out, 0);
        UnicodeString::fromUtf8("").write(out);
        putU32(out, 0); putU32(out, 0);
        putU32(out, 0);
    }
    return out;
}

} // namespace Psd
