// Chimera - ICC Abstract & DeviceLink Color Lookup self-tests.
// Ported from PhotoCraft (crates/cms/src/profile.rs, math.rs, lutfile.rs).
#include "icc_lut.h"
#include "adjust.h"
#include "doc.h"
#include "lutfile.h"
#include "menu_edit.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>

namespace {

static void putBe32(std::string& s, uint32_t v) {
    s.push_back((char)(v >> 24)); s.push_back((char)((v >> 16) & 0xFF));
    s.push_back((char)((v >> 8) & 0xFF)); s.push_back((char)(v & 0xFF));
}

// 1. after PhotoCraft (crates/cms/src/math.rs lab_roundtrip & bradford_maps_white)
static bool testIccLabAndSrgbD50Math() {
    const std::array<double, 3> samples[3] = {
        {0.2, 0.3, 0.1}, {0.9642, 1.0, 0.8249}, {0.001, 0.002, 0.0005}
    };
    for (const auto& xyz : samples) {
        const auto back = IccLut::labToXyzD50(IccLut::xyzToLabD50(xyz));
        for (int i = 0; i < 3; ++i)
            if (std::fabs(back[i] - xyz[i]) > 1e-10) return false;
    }
    const auto wLab = IccLut::xyzToLabD50({0.9642, 1.0, 0.8249});
    if (std::fabs(wLab[0] - 100.0) > 1e-9 || std::fabs(wLab[1]) > 1e-9 || std::fabs(wLab[2]) > 1e-9) return false;

    // sRGB white (1,1,1) maps to D50 XYZ and roundtrips cleanly
    const float white[3] = {1.0f, 1.0f, 1.0f};
    float xyz[3], back[3];
    IccLut::srgbToXyzD50(white, xyz);
    if (std::fabs(xyz[0] - 0.9642f) > 0.001f || std::fabs(xyz[1] - 1.0f) > 0.001f || std::fabs(xyz[2] - 0.8249f) > 0.001f) return false;
    IccLut::xyzD50ToSrgb(xyz, back);
    for (int i = 0; i < 3; ++i) if (std::fabs(back[i] - 1.0f) > 0.002f) return false;

    const float mid[3] = {0.25f, 0.5f, 0.75f};
    IccLut::srgbToXyzD50(mid, xyz);
    IccLut::xyzD50ToSrgb(xyz, back);
    for (int i = 0; i < 3; ++i) if (std::fabs(back[i] - mid[i]) > 0.002f) return false;
    return true;
}

// 2. Abstract ICC profile (v2 mft1 8-bit and mft2 16-bit Lab PCS) + v4 mAB Abstract profile
static bool testAbstractProfilesMft1Mft2AndMab() {
    // Identity mft2 Lab Abstract keeps mid-gray and color nearly exact
    const std::string idBytes = IccLut::buildAbstractLabIcc("Identity Lab", 9, true, 1.0, 0.0, 0.0, 0.0);
    LutFile idLut; std::string err;
    if (!IccLut::loadIccAsLut(idBytes, IccLut::LOOKUP_ABSTRACT, idLut, err, 17)) return false;
    if (idLut.title != "Identity Lab" || idLut.size != 17) return false;
    const float probe[3] = {0.5f, 0.5f, 0.5f};
    float out[3];
    lutSample(idLut, probe, out);
    for (int i = 0; i < 3; ++i) if (std::fabs(out[i] - 0.5f) > 0.025f) return false;

    // Warm mft1 8-bit Lab Abstract (+b yellow shift lowers blue, raises red/green)
    const std::string warm8 = IccLut::buildAbstractLabIcc("Warm 8bit", 9, false, 1.0, 0.0, 12.0, 25.0);
    LutFile warmLut8;
    if (!IccLut::loadIccAsLut(warm8, IccLut::LOOKUP_ABSTRACT, warmLut8, err, 17)) return false;
    lutSample(warmLut8, probe, out);
    if (!(out[0] > out[2] + 0.10f)) return false;

    // ICC v4 mAB Abstract profile (curv + 16-bit CLUT)
    const std::string mabBytes = IccLut::buildMabAbstractLabIcc("Warm V4 mAB", 9, 1.05, 10.0, 20.0);
    LutFile mabLut;
    if (!IccLut::loadIccAsLut(mabBytes, IccLut::LOOKUP_ABSTRACT, mabLut, err, 17)) return false;
    if (mabLut.title != "Warm V4 mAB") return false;
    lutSample(mabLut, probe, out);
    if (!(out[0] > out[2] + 0.08f)) return false;
    return true;
}

// 3. DeviceLink ICC profile (RGB->RGB mft1 & mft2): channel swap + gamma + Color Lookup rendering
static bool testDeviceLinkRgbAndColorLookupLayer() {
    // DeviceLink that swaps R and B directly
    const std::string linkSwap = IccLut::buildDeviceLinkRgbIcc("Swap RB Link", 9, true, true, 1.0, 1.0, 1.0);
    LutFile lut; std::string err;
    if (!IccLut::loadIccAsLut(linkSwap, IccLut::LOOKUP_DEVICE_LINK, lut, err, 17)) return false;
    if (lut.title != "Swap RB Link") return false;
    const float pureRed[3] = {1.0f, 0.0f, 0.0f};
    float out[3];
    lutSample(lut, pureRed, out);
    if (out[0] > 0.02f || out[1] > 0.02f || out[2] < 0.98f) return false;

    // Apply via Color Lookup adjustment layer on a real document
    Doc d = newDoc(4, 4, false);
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x) {
            uint8_t* p = d.layers[0].img.at(x, y);
            p[0] = 255; p[1] = 0; p[2] = 0; p[3] = 255;
        }
    addAdjustmentLayer(d, ADJ_COLOR_LOOKUP);
    d.cur().adj.lutName = lut.title;
    d.cur().adj.lutSize = lut.size;
    d.cur().adj.lut = std::make_shared<const std::vector<float>>(lut.data);
    d.cur().adj.flag = true;
    Image comp; composite(d, comp, {0, 0, 4, 4}, false);
    const uint8_t* px = comp.at(2, 2);
    if (px[0] > 5 || px[1] > 5 || px[2] < 250) return false;
    return true;
}

// 4. Mode enforcement + parseLut auto-detection (ICC alongside .cube/.3dl)
static bool testIccModeEnforcementAndParseLut() {
    const std::string abst = IccLut::buildAbstractLabIcc("Abst", 5, true, 1.0, 0.0, 0.0, 0.0);
    const std::string link = IccLut::buildDeviceLinkRgbIcc("Link", 5, false, false, 1.0, 1.0, 1.0);
    LutFile out; std::string err;

    // DeviceLink mode rejects Abstract; Abstract mode rejects RGB DeviceLink
    if (IccLut::loadIccAsLut(abst, IccLut::LOOKUP_DEVICE_LINK, out, err, 9)) return false;
    if (IccLut::loadIccAsLut(link, IccLut::LOOKUP_ABSTRACT, out, err, 9)) return false;

    // parseLut detects .icc/.icm and raw 'acsp' bytes, while .cube still works
    if (!parseLut("look.icc", abst, out, err) || out.title != "Abst") return false;
    if (!parseLut("unknown.bin", link, out, err) || out.title != "Link") return false;
    const std::string cube = "TITLE \"Tiny\"\nLUT_3D_SIZE 2\n0 0 0\n1 0 0\n0 1 0\n1 1 0\n0 0 1\n1 0 1\n0 1 1\n1 1 1\n";
    if (!parseLut("tiny.cube", cube, out, err) || out.size != 2 || out.title != "Tiny") return false;

    // 4-channel CMYK->CMYK DeviceLink is rejected gracefully (never crashes)
    std::string badLink = link;
    memcpy(&badLink[16], "CMYK", 4);
    memcpy(&badLink[20], "CMYK", 4);
    if (IccLut::loadIccAsLut(badLink, IccLut::LOOKUP_DEVICE_LINK, out, err, 9)) return false;
    return true;
}

// 5. after PhotoCraft (crates/cms/src/profile.rs hostile input tests #4976):
// Truncated profiles, bad signature, u32::MAX tag offsets / curve lengths / mAB offsets never crash or overflow.
static bool testIccHostileInputsAndBounds() {
    IccLut::Profile prof; std::string err;
    if (IccLut::parseProfile("", prof, err)) return false;
    std::string badSig(140, '\0');
    if (IccLut::parseProfile(badSig, prof, err)) return false;

    // Valid header + tag pointing at u32::MAX - 8
    std::string hostile(160, '\0');
    memcpy(&hostile[12], "abst", 4);
    memcpy(&hostile[16], "Lab ", 4);
    memcpy(&hostile[20], "Lab ", 4);
    memcpy(&hostile[36], "acsp", 4);
    hostile[131] = 1; // 1 tag
    memcpy(&hostile[132], "A2B0", 4);
    hostile[136] = (char)0xFF; hostile[137] = (char)0xFF; hostile[138] = (char)0xFF; hostile[139] = (char)0xF8;
    hostile[143] = 32;
    if (IccLut::parseProfile(hostile, prof, err)) return false;

    // Hostile mAB tag with B-curves offset at u32::MAX - 8
    std::string mab = IccLut::buildMabAbstractLabIcc("Test", 3, 1.0, 0.0, 0.0);
    const size_t pos = mab.find("mAB ");
    if (pos == std::string::npos) return false;
    std::string badMab = mab;
    badMab[pos + 12] = (char)0xFF; badMab[pos + 13] = (char)0xFF; badMab[pos + 14] = (char)0xFF; badMab[pos + 15] = (char)0xF8;
    if (IccLut::parseProfile(badMab, prof, err)) return false;

    // Hostile mluc tag with huge record size does not crash
    std::string mluc = "mluc";
    putBe32(mluc, 0);
    putBe32(mluc, 2);
    putBe32(mluc, 0xFFFFFFFFu);
    mluc.append("deUS", 4); putBe32(mluc, 4); putBe32(mluc, 40);
    mluc.append("enUS", 4); putBe32(mluc, 4); putBe32(mluc, 44);
    mluc.append("\0D\0E\0E\0N", 8);
    // Replace desc tag data in a valid profile with mluc
    std::string withMluc(132 + 12, '\0');
    memcpy(&withMluc[12], "abst", 4); memcpy(&withMluc[16], "Lab ", 4);
    memcpy(&withMluc[20], "Lab ", 4); memcpy(&withMluc[36], "acsp", 4);
    withMluc[131] = 1;
    memcpy(&withMluc[132], "desc", 4);
    const uint32_t off = (uint32_t)withMluc.size();
    withMluc[136] = (char)(off >> 24); withMluc[137] = (char)((off >> 16) & 0xFF);
    withMluc[138] = (char)((off >> 8) & 0xFF); withMluc[139] = (char)(off & 0xFF);
    const uint32_t sz = (uint32_t)mluc.size();
    withMluc[140] = (char)(sz >> 24); withMluc[141] = (char)((sz >> 16) & 0xFF);
    withMluc[142] = (char)((sz >> 8) & 0xFF); withMluc[143] = (char)(sz & 0xFF);
    withMluc.append(mluc);
    if (!IccLut::parseProfile(withMluc, prof, err)) return false;
    if (prof.description != "DE") return false;
    return true;
}

// 6. Built-in RGB profiles, D50 white neutralization, and sRGB<->P3/Adobe/ProPhoto/Linear transforms
// after PhotoCraft (crates/cms/src/builtin.rs & transform.rs)
static bool testBuiltinRgbProfilesAndTransforms() {
    const double d50[3] = {0.9642, 1.0, 0.8249};
    for (int b = 0; b < IccLut::BUILTIN_COUNT; ++b) {
        if (IccLut::builtinProfileFromId(IccLut::builtinProfileId(b)) != b) return false;
        const IccLut::Profile p = IccLut::makeBuiltinProfile(b);
        if (!p.hasMatrix || !p.hasTrc || p.colorSpace != IccLut::CS_RGB) return false;
        for (int r = 0; r < 3; ++r) {
            const double sum = p.matrix[r][0] + p.matrix[r][1] + p.matrix[r][2];
            if (std::fabs(sum - d50[r]) > 1e-4) return false;
        }
    }

    const IccLut::Profile srgb = IccLut::makeBuiltinProfile(IccLut::BUILTIN_SRGB);
    const IccLut::Profile p3 = IccLut::makeBuiltinProfile(IccLut::BUILTIN_DISPLAY_P3);
    const IccLut::Profile adobe = IccLut::makeBuiltinProfile(IccLut::BUILTIN_ADOBE_RGB);
    const IccLut::Profile prophoto = IccLut::makeBuiltinProfile(IccLut::BUILTIN_PROPHOTO);
    const IccLut::Profile lin = IccLut::makeBuiltinProfile(IccLut::BUILTIN_LINEAR_SRGB);

    std::string err;
    IccLut::ColorTransform s2p3, p32s, s2ad, ad2s, s2pp, pp2s, s2lin;
    if (!IccLut::buildTransform(srgb, p3, IccLut::INTENT_RELATIVE, true, s2p3, err)) return false;
    if (!IccLut::buildTransform(p3, srgb, IccLut::INTENT_RELATIVE, true, p32s, err)) return false;
    if (!IccLut::buildTransform(srgb, adobe, IccLut::INTENT_RELATIVE, true, s2ad, err)) return false;
    if (!IccLut::buildTransform(adobe, srgb, IccLut::INTENT_RELATIVE, true, ad2s, err)) return false;
    if (!IccLut::buildTransform(srgb, prophoto, IccLut::INTENT_RELATIVE, true, s2pp, err)) return false;
    if (!IccLut::buildTransform(prophoto, srgb, IccLut::INTENT_RELATIVE, true, pp2s, err)) return false;
    if (!IccLut::buildTransform(srgb, lin, IccLut::INTENT_RELATIVE, true, s2lin, err)) return false;

    // Pure sRGB red (1,0,0) in wider Display P3 has lower R and non-zero G (~0.917, 0.200, 0.139)
    const float red[3] = {1.0f, 0.0f, 0.0f};
    float redP3[3], redBack[3];
    s2p3.evalRgb(red, redP3);
    if (!(redP3[0] > 0.88f && redP3[0] < 0.95f && redP3[1] > 0.15f && redP3[1] < 0.25f)) return false;
    p32s.evalRgb(redP3, redBack);
    if (std::fabs(redBack[0] - 1.0f) > 0.01f || redBack[1] > 0.01f || redBack[2] > 0.01f) return false;

    // Neutral gray stays neutral across sRGB -> Adobe RGB -> sRGB & sRGB -> ProPhoto -> sRGB
    const float mid[3] = {0.5f, 0.5f, 0.5f};
    float tmp[3], back[3];
    s2ad.evalRgb(mid, tmp);
    if (std::fabs(tmp[0] - tmp[1]) > 0.005f || std::fabs(tmp[1] - tmp[2]) > 0.005f) return false;
    ad2s.evalRgb(tmp, back);
    if (std::fabs(back[0] - 0.5f) > 0.01f) return false;

    s2pp.evalRgb(mid, tmp);
    if (std::fabs(tmp[0] - tmp[1]) > 0.005f || std::fabs(tmp[1] - tmp[2]) > 0.005f) return false;
    pp2s.evalRgb(tmp, back);
    if (std::fabs(back[0] - 0.5f) > 0.01f) return false;

    // Linear sRGB: 0.5 sRGB encodes ~0.214 linear light
    s2lin.evalRgb(mid, tmp);
    if (std::fabs(tmp[0] - 0.214f) > 0.01f) return false;

    // RGBA8 fast shaper path round-trip preserves white, black, alpha, and midtones
    uint8_t px[16] = {
        255, 255, 255, 255,
          0,   0,   0, 255,
        220,  60,  40, 180,
         80, 180, 120, 255
    };
    uint8_t orig[16];
    memcpy(orig, px, sizeof px);
    IccLut::convertRgba8(s2p3, px, 4, 1, false);
    if (px[0] != 255 || px[1] != 255 || px[2] != 255 || px[3] != 255) return false;
    if (px[4] != 0 || px[5] != 0 || px[6] != 0 || px[7] != 255) return false;
    if (px[11] != 180) return false;
    IccLut::convertRgba8(p32s, px, 4, 1, false);
    for (int i = 0; i < 16; ++i) {
        if (std::abs((int)px[i] - (int)orig[i]) > 2) return false;
    }
    return true;
}

// 7. Assign Profile, Convert to Profile (built-in + external ICC), and .chimera ICC1 persistence
// after PhotoCraft (crates/engine/src/cmd/color_cmds.rs)
static bool testAssignConvertDocProfileAndIcc1Persistence() {
    Doc d = newDoc(16, 16, false);
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 16; ++x) {
            uint8_t* p = d.layers[0].img.at(x, y);
            p[0] = 240; p[1] = 20; p[2] = 20; p[3] = 255;
        }
    Fill sf; sf.kind = FILL_SOLID; sf.colour[0] = 0.9f; sf.colour[1] = 0.1f; sf.colour[2] = 0.1f;
    addFillLayer(d, sf);

    std::string err;
    // Assign Profile changes metadata without altering pixel values
    if (!MenuEdit::assignDocProfile(d, "display-p3", {}, err)) return false;
    if (d.iccProfileId != "display-p3" || d.layers[0].img.at(4, 4)[0] != 240) return false;
    if (!MenuEdit::assignDocProfile(d, "none", {}, err) || d.iccProfileId != "none") return false;
    if (!MenuEdit::assignDocProfile(d, "srgb", {}, err) || d.iccProfileId != "srgb") return false;

    // Convert sRGB -> Display P3 shifts saturated red pixel & fill layer color
    if (!MenuEdit::convertDocProfile(d, "display-p3", {}, IccLut::INTENT_RELATIVE, true, false, false, err)) return false;
    if (d.iccProfileId != "display-p3") return false;
    const uint8_t* convPx = d.layers[0].img.at(4, 4);
    if (!(convPx[0] < 235 && convPx[1] > 40)) return false;
    if (!(d.layers[1].fill.colour[0] < 0.88f && d.layers[1].fill.colour[1] > 0.15f)) return false;

    // External RGB matrix/TRC ICC profile (gamma 2.2 Adobe-like primaries) parses & converts cleanly
    const std::string extIccStr = IccLut::buildRgbMatrixIcc(
        "Custom Wide Gamma 2.2",
        {{{0.680, 0.320}, {0.210, 0.710}, {0.150, 0.060}}},
        {0.95047, 1.0, 1.08883}, 2.2);
    const std::vector<uint8_t> extBytes(extIccStr.begin(), extIccStr.end());
    if (!MenuEdit::convertDocProfile(d, "custom", extBytes, IccLut::INTENT_RELATIVE, true, false, false, err)) return false;
    if (d.iccProfileId != "custom" || d.iccProfileName != "Custom Wide Gamma 2.2" || d.iccProfileBytes.size() != extBytes.size()) return false;

    // Reject non-RGB (Lab Abstract) profile for document assignment
    const std::string labIccStr = IccLut::buildAbstractLabIcc("Lab Only", 3, false, 1.0, 0.0, 0.0, 0.0);
    const std::vector<uint8_t> labBytes(labIccStr.begin(), labIccStr.end());
    if (MenuEdit::assignDocProfile(d, "custom", labBytes, err)) return false;

    // .chimera ICC1 round-trip preserves custom ICC profile name, id, and raw bytes
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "chimera_icc1_test";
    std::error_code ec;
    fs::create_directories(dir, ec);
    const std::string proj = (dir / "profiled.chimera").string();
    if (!saveProject(d, proj, err)) return false;
    Doc loaded;
    if (!openDoc(proj, loaded, err)) return false;
    if (loaded.iccProfileId != "custom" || loaded.iccProfileName != "Custom Wide Gamma 2.2" || loaded.iccProfileBytes != extBytes) {
        return false;
    }
    return true;
}

} // namespace

int runIccLutSelfTests(int& totalOut) {
    struct Test { const char* name; bool (*run)(); };
    const Test tests[] = {
        {"ICC Lab<->D50 XYZ and sRGB<->D50 Bradford matrix math", testIccLabAndSrgbD50Math},
        {"ICC Abstract profiles (v2 mft1/mft2 and v4 mAB) bake to Color Lookup LUT", testAbstractProfilesMft1Mft2AndMab},
        {"ICC DeviceLink RGB->RGB profile bakes and renders Color Lookup layer", testDeviceLinkRgbAndColorLookupLayer},
        {"ICC lookup mode enforcement and parseLut auto-detection alongside .cube/.3dl", testIccModeEnforcementAndParseLut},
        {"ICC hostile offsets, mAB bounds, and mluc huge record size (#4976)", testIccHostileInputsAndBounds},
        {"ICC built-in RGB profiles (sRGB/P3/Adobe/ProPhoto/Linear/ACEScg/Rec2020) & transforms", testBuiltinRgbProfilesAndTransforms},
        {"Edit: Assign Profile, Convert to Profile (built-in + external ICC) & .chimera ICC1 round-trip", testAssignConvertDocProfileAndIcc1Persistence},
    };
    int failed = 0;
    for (const Test& t : tests) {
        const bool ok = t.run();
        fprintf(stderr, "selftest: %s: %s\n", ok ? "PASS" : "FAIL", t.name);
        if (!ok) ++failed;
        ++totalOut;
    }
    return failed;
}
