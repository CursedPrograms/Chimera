// Chimera - ICC Abstract & DeviceLink profile loader for Color Lookup.
// Ported from PhotoCraft (crates/cms/src/profile.rs, curve.rs, clut.rs, pipeline.rs, math.rs, builtin.rs).
#pragma once
#include "lutfile.h"
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace IccLut {

// Profile class signatures (ICC.1:2010 §7.2.5)
enum ProfileClass {
    CLASS_INPUT = 0,     // 'scnr'
    CLASS_DISPLAY,       // 'mntr'
    CLASS_OUTPUT,        // 'prtr'
    CLASS_DEVICE_LINK,   // 'link'
    CLASS_COLOR_SPACE,   // 'spac'
    CLASS_ABSTRACT,      // 'abst'
    CLASS_NAMED_COLOR,   // 'nmcl'
    CLASS_UNKNOWN
};

// Colour space signatures (ICC.1:2010 §7.2.6)
enum ColorSpace {
    CS_XYZ = 0,  // 'XYZ '
    CS_LAB,      // 'Lab '
    CS_RGB,      // 'RGB '
    CS_GRAY,     // 'GRAY'
    CS_CMYK,     // 'CMYK'
    CS_OTHER
};

// What kind of ICC profile the Color Lookup picker is asking for
enum LookupMode {
    LOOKUP_ANY = 0,         // Abstract, DeviceLink, or RGB profile
    LOOKUP_ABSTRACT,        // Abstract ('abst') or Lab->Lab DeviceLink
    LOOKUP_DEVICE_LINK      // DeviceLink ('link') RGB->RGB or Lab->Lab
};

struct Curve {
    enum Kind { IDENTITY = 0, GAMMA, PARAMETRIC, TABLE } kind = IDENTITY;
    double gamma = 1.0;
    uint16_t paraType = 0;
    std::array<double, 7> params{};
    std::vector<float> table;

    double eval64(double x) const;
    float eval(float x) const;
    double evalInverse64(double y) const;
    float evalInverse(float y) const;
};

struct Clut {
    size_t inputs = 0;
    size_t outputs = 0;
    std::vector<size_t> grid;
    std::vector<size_t> strides;
    std::vector<float> data;

    void eval(const float* in, float* out) const;
};

struct Stage {
    enum Kind {
        CURVES = 0, INV_CURVES, MATRIX, CLUT,
        LAB_TO_XYZ, XYZ_TO_LAB,
        DECODE_LAB_V4, ENCODE_LAB_V4,
        DECODE_LAB_V2, ENCODE_LAB_V2,
        DECODE_XYZ, ENCODE_XYZ,
        CLAMP01
    } kind = CLAMP01;
    std::vector<Curve> curves;
    size_t rows = 0, cols = 0;
    std::vector<double> m;
    std::vector<double> offset;
    Clut clut;
};

enum LutEncoding { LUT_MFT1 = 0, LUT_MFT2, LUT_MAB };

struct ProfileLut {
    LutEncoding encoding = LUT_MFT1;
    size_t inputs = 0;
    size_t outputs = 0;
    std::vector<Stage> stages;
};

struct Profile {
    uint8_t versionMajor = 0;
    uint8_t versionMinor = 0;
    ProfileClass cls = CLASS_UNKNOWN;
    ColorSpace colorSpace = CS_OTHER;
    ColorSpace pcsSpace = CS_XYZ;      // Header bytes 20..24 (output device space for DeviceLink)
    int renderingIntent = 0;
    std::string description;
    std::array<double, 3> whitePoint{0.9642, 1.0, 0.8249};
    bool hasMatrix = false;
    std::array<std::array<double, 3>, 3> matrix{};
    bool hasTrc = false;
    std::array<Curve, 3> trc;
    bool hasA2B[3] = {false, false, false};
    ProfileLut a2b[3];
    bool hasB2A[3] = {false, false, false};
    ProfileLut b2a[3];
};

// Returns true when bytes look like an ICC profile (size >= 132 and 'acsp' at bytes 36..40).
bool isIccBytes(const uint8_t* bytes, size_t len);
bool isIccBytes(const std::string& bytes);

// Parses raw ICC profile bytes with PhotoCraft's overflow and table-budget checks (#4976).
bool parseProfile(const uint8_t* bytes, size_t len, Profile& out, std::string& err);
bool parseProfile(const std::string& bytes, Profile& out, std::string& err);

// Evaluates a parsed ICC profile into a Color Lookup 3D LutFile (gridSize^3, red-fastest, 0..1).
bool profileToLutFile(const Profile& p, LookupMode mode, LutFile& out, std::string& err, int gridSize = 33);

// Convenience: parse raw ICC bytes and bake into a Color Lookup LutFile.
bool loadIccAsLut(const std::string& bytes, LookupMode mode, LutFile& out, std::string& err, int gridSize = 33);

// Helpers for CIE Lab <-> D50 XYZ and sRGB <-> D50 XYZ (after PhotoCraft crates/cms/src/math.rs & builtin.rs).
std::array<double, 3> xyzToLabD50(const std::array<double, 3>& xyz);
std::array<double, 3> labToXyzD50(const std::array<double, 3>& lab);
void srgbToXyzD50(const float srgb[3], float xyz[3]);
void xyzD50ToSrgb(const float xyz[3], float srgb[3]);

// Synthetic ICC profile builders (v2 mft1/mft2 and v4 mAB) for tests and tools.
std::string buildAbstractLabIcc(const std::string& desc, int grid, bool use16Bit,
                                double lScale, double lShift, double aShift, double bShift);
std::string buildDeviceLinkRgbIcc(const std::string& desc, int grid, bool use16Bit,
                                  bool swapRB, double gammaR = 1.0, double gammaG = 1.0, double gammaB = 1.0);
std::string buildMabAbstractLabIcc(const std::string& desc, int grid, double lGain, double aShift, double bShift);
std::string buildRgbMatrixIcc(const std::string& desc, const std::array<std::array<double, 2>, 3>& prim,
                              const std::array<double, 3>& whiteXyz, double gamma);

// ---- Built-in RGB profiles & Profile-to-Profile conversion (after PhotoCraft crates/cms/src/builtin.rs, transform.rs) ----
enum BuiltinProfile {
    BUILTIN_SRGB = 0,
    BUILTIN_DISPLAY_P3,
    BUILTIN_ADOBE_RGB,
    BUILTIN_PROPHOTO,
    BUILTIN_LINEAR_SRGB,
    BUILTIN_ACES_CG,
    BUILTIN_REC2020,
    BUILTIN_COUNT
};

enum Intent {
    INTENT_PERCEPTUAL = 0,
    INTENT_RELATIVE   = 1,
    INTENT_SATURATION = 2,
    INTENT_ABSOLUTE   = 3
};

const char* builtinProfileId(int builtin);
const char* builtinProfileName(int builtin);
int builtinProfileFromId(const std::string& spec);   // returns -1 if not a built-in RGB profile
Profile makeBuiltinProfile(int builtin);

struct ColorTransform {
    bool fastMatrixTrc = false;
    bool identity = false;
    int intent = INTENT_RELATIVE;
    bool bpc = true;
    // Fast matrix/TRC path (after PhotoCraft Core::Shaper + Post):
    // 256-entry 8-bit input TRC LUTs + fused 3x3 matrix+offset + 4096-entry x^(1/4) output inverse-TRC LUTs
    std::array<std::array<float, 256>, 3> inLut8{};
    std::array<double, 9> mat{};
    std::array<double, 3> off{};
    std::array<std::vector<float>, 3> outInvLut;
    // General fallback stages (LUT-based ICC profiles)
    std::vector<Stage> stages;

    void evalRgb(const float inRgb[3], float outRgb[3]) const;
};

// Build an RGB->RGB colour transform between src and dst profiles (supporting matrix/TRC & LUT profiles, BPC, intents).
bool buildTransform(const Profile& src, const Profile& dst, int intent, bool bpc, ColorTransform& out, std::string& err);

// Convert an RGBA8 buffer in place using a built ColorTransform (preserves alpha; optional ordered Bayer dither).
void convertRgba8(const ColorTransform& xform, uint8_t* rgba, int w, int h, bool dither = false);

// Resolve a document's active profile (built-in id, embedded ICC bytes, or fallback sRGB).
bool resolveProfile(const std::string& id, const std::vector<uint8_t>& bytes, Profile& out, std::string& err);

} // namespace IccLut
