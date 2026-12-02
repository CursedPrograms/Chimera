// Chimera - Layer Style contours beyond the presets: Photoshop's .shc contour files, the user contour library of the
// Contour Editor (New...) and Layer > Layer Style > Scale Effects. After PhotoCraft (crates/psd/src/shc.rs,
// crates/engine/src/cmd/contour_lib_cmds.rs, crates/engine/src/cmd/image_cmds.rs scale_effects; MIT OR Apache-2.0).
#pragma once
#include "layerfx.h"
#include <cstdint>
#include <string>
#include <vector>

namespace Contours {
constexpr size_t SHC_MAX_CONTOURS = 4096, SHC_MAX_POINTS = 256, SHC_MAX_NAME_UNITS = 1024;
constexpr size_t MAX_USER_CONTOURS = 1000, MAX_NAME = 255;
// .shc ("8BFS", version 1): big-endian; points as 0..255 levels, corners where not continuous
bool parseShc(const std::vector<uint8_t>& data, std::vector<FxContour>& out, std::string& err);
bool writeShc(const std::vector<FxContour>& list, std::vector<uint8_t>& out, std::string& err);
// the user library: names are unique and never a standard contour's (a name alone picks a standard one)
std::string uniqueName(const std::vector<FxContour>& lib, const std::string& base);
std::string add(std::vector<FxContour>& lib, FxContour c, const std::string& name);   // the stored name; "" when full
std::string saveLibrary(const std::vector<FxContour>& lib);
std::vector<FxContour> loadLibrary(const std::string& text);
// the editor's curve: Linear as its two points; an edited standard contour is "Custom"
FxContour editable(const FxContour& c);
bool isStandardName(const std::string& name);
// Layer > Layer Style > Scale Effects (1..1000 %), and Image Size's Scale Styles: sizes and distances times k, pattern
// scales kept within 1..1000 %
void scaleEffects(std::vector<LayerEffect>& fx, float k);
}
