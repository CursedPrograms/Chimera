// Chimera - creative 3D LUT files for Color Lookup: .cube (Adobe / Resolve), .3dl (Autodesk Lustre / Flame) and .look
// (SpeedGrade XML), plus a few generated (CC0) looks. Ported from PhotoCraft (github.com/storytold/photocraft,
// crates/cms/src/lutfile.rs, MIT OR Apache-2.0).
//
// Every table is normalised to LutFile: size^3 RGB triplets in 0..1, red varying fastest ((b * size + g) * size + r) * 3.
#pragma once
#include <string>
#include <vector>

struct LutFile {
    std::string title;
    int size = 0;
    std::vector<float> data;                     // size^3 x 3, red fastest
    float domainMin[3] = {0, 0, 0}, domainMax[3] = {1, 1, 1};   // the input range it expects (.cube DOMAIN_MIN/MAX)
    bool domainIsDefault() const;
};

constexpr int LUT_MAX_SIZE = 129;               // 64^3 is Photoshop's practical maximum; headroom kept

// Parses a LUT by its file name's extension (.3dl, .look; else sniffed: XML is .look, anything else .cube).
// false and err on a bad file.
bool parseLut(const std::string& fileName, const std::string& bytes, LutFile& out, std::string& err);
bool parseCube(const std::string& text, LutFile& out, std::string& err);
bool parse3dl(const std::string& text, LutFile& out, std::string& err);
bool parseLook(const std::string& text, LutFile& out, std::string& err);
std::string writeCube(const LutFile& l);
LutFile lutIdentity(int size);
// trilinear lookup of rgb (0..1) in a table (red fastest)
void lutSample(const LutFile& l, const float rgb[3], float out[3]);
// the 3D lookup Color Lookup renders with (PhotoCraft adjust/color.rs lut3d_sample): trilinear or tetrahedral
void lut3dSample(const std::vector<float>& lut, int n, const float c[3], bool tetrahedral, float out[3]);

// the generated looks shipped with PhotoCraft (procedural, CC0): id and label
int builtinLutCount();
const char* builtinLutId(int i);
const char* builtinLutLabel(int i);
bool builtinLut(const std::string& id, LutFile& out);   // 33^3
