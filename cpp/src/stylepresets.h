// Chimera - Window > Styles: layer style presets. After PhotoCraft (crates/engine/src/presets/styles.rs and
// presets.rs, MIT OR Apache-2.0). A style is a list of layer effects plus, optionally, the blending options it was saved
// with (blend mode, fill opacity, opacity). Applying one replaces the layer's effects (Photoshop; Shift-click adds).
#pragma once
#include "doc.h"
#include "layerfx.h"
#include <string>
#include <vector>

struct StylePreset {
    std::string name;
    std::vector<LayerEffect> effects;
    // the blending options saved with the style ("Include Layer Blending Options"); has* false = not saved
    bool hasBlend = false; int blend = 0;
    bool hasFill = false; float fillOpacity = 1;
    bool hasOpacity = false; float opacity = 1;
};
struct StyleGroup { std::string name; std::vector<StylePreset> items; };

namespace Styles {
std::vector<StyleGroup> builtin();                                    // Basics, Text Effects, Buttons (PhotoCraft's own designs)
bool find(const std::vector<StyleGroup>& g, const std::string& name, int& gi, int& ii, const std::string& group = "");
std::string uniqueName(const std::vector<StyleGroup>& g, const std::string& base);       // "Style", "Style 2", ...
std::string uniqueGroupName(const std::vector<StyleGroup>& g, const std::string& base);  // "Group", "Group 1", ...
int groupIndex(std::vector<StyleGroup>& g, const std::string& group);                    // created when missing
// Writes a preset onto one layer: replaces its effects, or appends to them when add (Shift-click)
void applyToLayer(Layer& l, const StylePreset& s, bool add);
// New Style: from the layer's effects and blending (includeEffects / includeBlending)
StylePreset fromLayer(const Layer& l, const std::string& name, bool includeEffects, bool includeBlending);
// Group edits: rename / delete / move a preset, rename / delete a group. false when the name is missing or taken.
bool rename(std::vector<StyleGroup>& g, int gi, int ii, const std::string& to);
bool move(std::vector<StyleGroup>& g, int gi, int ii, const std::string& toGroup, int index = -1);
bool renameGroup(std::vector<StyleGroup>& g, int gi, const std::string& to);
// The presets file (one line each: "group <name>", "style <name> [blend=] [fill=] [opacity=]", then its "fx1 ..." lines)
std::string save(const std::vector<StyleGroup>& g);
bool load(const std::string& text, std::vector<StyleGroup>& out);
// The Styles panel's swatch: the style on a light rounded square, size x size RGBA8 (transparent round the square)
std::vector<uint8_t> thumbnail(const StylePreset& s, int size, const GlobalLight& light);
}
