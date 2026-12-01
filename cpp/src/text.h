// Chimera - text layers, after PhotoCraft (crates/text: point text, horizontal or vertical): the words kept as their
// settings, so they can be changed after, drawn with stb_truetype from the fonts on this PC. The layer's Fill colours
// them (a colour or a gradient), as a shape layer's.
#pragma once
#include "shape.h"
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// after PhotoCraft (crates/doc/src/text.rs FontFeature, CharStyle): per-run settings stay editable
// including OpenType feature toggles and numeral styles.
enum class TextCaps : uint8_t { Normal = 0, Small = 1, All = 2 };
struct FontFeature {
    std::string tag;
    uint32_t value = 1;
    bool operator==(const FontFeature& o) const { return tag == o.tag && value == o.value; }
};
enum class NumeralsStyle : uint8_t {
    Default = 0, Lining, Oldstyle, Proportional, Tabular,
    ProportionalLining, TabularLining, ProportionalOldstyle, TabularOldstyle
};
struct TextStyle {
    std::string font;
    float size = 48, tracking = 0, leading = 1.2f;
    float baselineShift = 0, horizontalScale = 1, verticalScale = 1;
    float kern = 0;
    bool kerningOff = false;
    TextCaps caps = TextCaps::Normal;
    bool bold = false, italic = false, underline = false, strikethrough = false;
    bool ligatures = true, discretionaryLigatures = false;
    std::vector<FontFeature> features;
    bool operator==(const TextStyle& o) const {
        return font == o.font && size == o.size && tracking == o.tracking && leading == o.leading &&
            baselineShift == o.baselineShift && horizontalScale == o.horizontalScale && verticalScale == o.verticalScale &&
            kern == o.kern && kerningOff == o.kerningOff && caps == o.caps &&
            bold == o.bold && italic == o.italic && underline == o.underline && strikethrough == o.strikethrough &&
            ligatures == o.ligatures && discretionaryLigatures == o.discretionaryLigatures && features == o.features;
    }
};
struct TextRun { size_t bytes = 0; TextStyle style; };
// after PhotoCraft (crates/doc/src/text.rs TextDirection, ParagraphStyle): base bidi direction per paragraph.
enum class TextDirection : uint8_t { Auto = 0, Ltr = 1, Rtl = 2 };
struct ParagraphStyle {
    int align = 0;
    float firstIndent = 0, startIndent = 0, endIndent = 0, spaceBefore = 0, spaceAfter = 0, autoLeading = 1.2f;
    TextDirection direction = TextDirection::Auto;
    bool operator==(const ParagraphStyle& o) const {
        return align == o.align && firstIndent == o.firstIndent && startIndent == o.startIndent &&
            endIndent == o.endIndent && spaceBefore == o.spaceBefore && spaceAfter == o.spaceAfter &&
            autoLeading == o.autoLeading && direction == o.direction;
    }
    bool operator!=(const ParagraphStyle& o) const { return !(*this == o); }
};
struct ParagraphRun { size_t bytes = 0; ParagraphStyle style; };

// after PhotoCraft (crates/doc/src/text.rs AntiAlias): text rasterization anti-aliasing mode.
enum class TextAntiAlias : uint8_t { None = 0, Sharp = 1, Crisp = 2, Strong = 3, Smooth = 4 };
struct Text {
    std::string str;                 // UTF-8, lines split by '\n'
    std::string font;                // a .ttf / .otf / .ttc path ("" the default: Segoe UI)
    float size = 48;                 // pixels (the em)
    float x = 0, y = 0;              // where it starts on the canvas: the first line's top left (centred / right: its anchor)
    int align = 0;                   // 0 left, 1 centre, 2 right (vertical: top, middle, bottom)
    bool vertical = false;           // letters top to bottom, lines right to left (PhotoCraft's vertical type)
    float tracking = 0;              // extra space between letters, 1/1000 em (Photoshop's units)
    float leading = 1.2f;            // line spacing, times the size
    float boxWidth = 0, boxHeight = 0; // paragraph frame in pixels; zero width means point text
    float scaleX = 1, scaleY = 1, rotation = 0; // text transform, rotation in degrees
    BezierPath path;                  // optional path the type follows, in canvas coordinates
    float pathStart = 0, pathEnd = -1; // path placement interval; a negative end follows the text length
    bool pathText = false, pathFlip = false;
    bool areaText = false, areaEvenOdd = false; // area type: wraps inside closed subpaths of path (local text space)
    // Runs cover UTF-8 bytes; empty lists inherit the legacy layer-wide settings above.
    std::vector<TextRun> runs;
    std::vector<ParagraphRun> paragraphs;
    // after PhotoCraft (crates/doc/src/text.rs TextWarp): Warp Text. The PSD warpStyle ("warpNone", "warpArc"...),
    // the bend and the two distortions in percent (-100..100), and the axis the bend runs along. A style Chimera
    // doesn't know (from elsewhere) is kept but not drawn. Path text follows its path instead.
    std::string warpStyle = "warpNone";
    float warpBend = 0, warpHDistort = 0, warpVDistort = 0;
    bool warpHorizontal = true;
    TextAntiAlias antiAlias = TextAntiAlias::Smooth;
    bool warped() const { return warpStyle != "warpNone"; }
    float box[4] = {0, 0, 0, 0};     // where it was last drawn (canvas), for clicking on it (not saved)
    bool active() const { return !str.empty() || !font.empty(); }
    std::string save() const;
    bool load(const std::string& blob);
    std::vector<TextRun> normalizedRuns() const;
    // after PhotoCraft (crates/doc/src/lib.rs TextLayer::char_runs): resolve the run active at
    // each Unicode character index, including multi-byte UTF-8 characters.
    std::vector<TextStyle> characterStyles() const;
    std::vector<ParagraphRun> normalizedParagraphs() const;
    // after PhotoCraft (crates/engine/src/cmd/type_cmds.rs replace_text): replace a UTF-8 byte range and keep run styles.
    bool replaceText(size_t startByte, size_t endByte, const std::string& inserted);
    // after PhotoCraft (crates/doc/src/lib.rs TextLayer::sync_summary).
    void syncSummary();
};

// the fonts on this PC (Windows' Fonts folder, the user's own): their files and names, sorted by name
struct FontFile { std::string path, name; };
const std::vector<FontFile>& systemFonts();
std::string defaultFont();
// after PhotoCraft (crates/text/src/fonts.rs FaceInfo, crates/ui-egui/src/tools/type_tool/fonts.rs):
// system font faces grouped by OpenType typographic family with their styles sorted lightest first.
struct FontFaceInfo {
    std::string path, family, style;
    int weight = 400;
    bool italic = false;
    int ttcIndex = 0;
};
struct FontFamilyInfo {
    std::string family;
    std::vector<FontFaceInfo> faces;
};
const std::vector<FontFamilyInfo>& systemFontFamilies();
std::string fontFamilyOf(const std::string& path);
std::string fontStyleOf(const std::string& path);
std::vector<std::string> fontStylesForFamily(const std::string& family);
std::string fontPathForFamilyStyle(const std::string& family, const std::string& style);
bool fontHasOpenTypeFeature(const std::string& path, const std::string& tag);
// after PhotoCraft (crates/engine/src/cmd/type_extra_cmds.rs feature_on, set_feature, numerals_style_of, apply_numerals)
bool textFeatureOn(const TextStyle& st, const std::string& tag);
void textSetFeature(TextStyle& st, const std::string& tag, bool on);
bool textFeatureOnAt(const Text& t, size_t ci, const std::string& tag);
std::optional<NumeralsStyle> textNumeralsStyleOf(const TextStyle& st);
std::optional<NumeralsStyle> textNumeralsStyleAt(const Text& t, size_t ci);
void textApplyNumerals(TextStyle& st, NumeralsStyle style);
bool textSetOpenTypeFeature(Text& t, size_t start, size_t end, const std::string& tag, bool on);
bool textSetOpenTypeNumerals(Text& t, size_t start, size_t end, NumeralsStyle style);

// coverage (0..1) of the text over a w x h canvas; box: where it is (x0, y0, x1, y1), for picking and outlines
bool textCoverage(const Text& t, int w, int h, std::vector<float>& cov, float box[4], float dpi = 72.0f);
struct TextLineInfo {
    size_t startByte = 0, endByte = 0, paragraph = 0;
    float x0 = 0, x1 = 0, baseline = 0, ascent = 0, descent = 0;
};
// after PhotoCraft (crates/text/src/layout.rs ClusterInfo): one visual cluster on a laid-out line.
struct TextClusterInfo {
    size_t startByte = 0, endByte = 0, line = 0;
    float x = 0, advance = 0;
    bool rtl = false;
};
struct TextLayoutInfo {
    std::vector<TextLineInfo> lines;
    std::vector<TextClusterInfo> clusters;
    std::vector<std::pair<float, float>> glyphPos;
    // after PhotoCraft (crates/text/src/layout.rs TextLayout::hit_test_line, caret, overflows)
    size_t hitTestLine(float x, float y) const;
    void caret(size_t offset, float& outX, float& outTop, float& outBottom) const;
    bool overflows(const std::string& text) const;
};
bool textLayout(const Text& t, TextLayoutInfo& out, float dpi = 72.0f);

// after PhotoCraft (crates/text/src/area.rs): closed path flattened into edges for area type line fitting.
struct AreaShape {
    static constexpr size_t MAX_KNOTS = 4096;
    static constexpr size_t MAX_EDGES = MAX_KNOTS * 17;
    static constexpr size_t MAX_COMPONENTS = 4096;

    struct Edge { float x0, y0, x1, y1, lo, hi; };
    struct Component { int op; size_t start, end; float maxH; };

    std::vector<Edge> edges;
    std::vector<Component> comps;
    bool evenOdd = false;
    float bounds[4] = {0, 0, 0, 0};

    static std::optional<AreaShape> create(const BezierPath& path, bool vertical, bool evenOdd = false, bool inverted = false);
    std::vector<std::pair<float, float>> spans(float y0, float y1, float minWidth) const;
    bool nextRow(float from, float ascent, float descent, float minWidth, float& outBaseline, std::vector<std::pair<float, float>>& outSpans) const;
    bool contains(float x, float y) const;
    bool containsPoint(float x, float y, bool vertical) const { return vertical ? contains(y, -x) : contains(x, y); }
    static bool pathBounds(const BezierPath& path, float out[4]);
    static std::vector<std::pair<float, float>> unionAll(std::vector<std::pair<float, float>> base, std::vector<std::pair<float, float>>& more);
};

// after PhotoCraft (crates/engine/src/cmd/type_area_cmds.rs fill_path and type_extra_cmds.rs detach_from_path)
bool typeFillPath(Text& t, const BezierPath& source, bool evenOdd = false);
bool typeDetachFromPath(Text& t);
float textAdvance(const Text& t);     // the first line's advance in pixels, for path placement markers
// after PhotoCraft (crates/text/src/layout/navigate.rs word_boundary): returns a character index.
size_t textWordBoundary(const std::string& text, size_t index, bool forward);
// after PhotoCraft (crates/ui-egui/src/tools/type_tool/pointer.rs click_selection): the
// contiguous Unicode alphanumeric selection under a double-click caret.
std::pair<size_t,size_t> textWordSelection(const std::string& text, size_t caret);
// after PhotoCraft (crates/ui-egui/src/tools/type_tool/keys.rs smart_quotes).
std::string textSmartQuotes(const std::string& text);
uint32_t textSmartQuoteCharacter(uint32_t previous,uint32_t character);
// after PhotoCraft (crates/ui-egui/src/tools/type_tool/editing.rs insert_typed): map only new input using its left context.
std::string textSmartQuotesTyped(const std::string& prefix,const std::string& typed);
struct TextUnit { float scale; const char* label; };
// after PhotoCraft (crates/ui-egui/src/tools/type_tool/defaults.rs type_unit).
TextUnit textUnit(int units, float dpi);
// after PhotoCraft (crates/ui-egui/src/tools/type_tool.rs note_recent_font/sync_recent_fonts).
void noteRecentFont(std::vector<std::string>& recent, const std::string& font, size_t cap);
void trimRecentFonts(std::vector<std::string>& recent, size_t cap);
// after PhotoCraft (crates/engine/src/cmd/type_cmds.rs type.edit kernPair): adjust the pair before a caret.
bool textAdjustKerningPair(Text& text, size_t caret, float by);
bool textSetKerning(Text& text, size_t start, size_t end, bool kerningOff, float kern);
// after PhotoCraft (crates/ui-egui/src/tools/type_tool/panel.rs SIZE_PRESETS, TRACKING_PRESETS, preset_label)
const std::vector<float>& typeSizePresets();
const std::vector<std::vector<float>>& typeTrackingPresets();
std::string typePresetLabel(float value, const char* unit);
// after PhotoCraft (crates/ui-egui/src/tools/type_tool/layout.rs offset_at, type_path_placement.rs effective_range,
// type_transform.rs frame/MOVE_REACH_PT, ctrl_period_cancel_tests.rs): path caret hit-test, range safeguards & transform frame.
size_t typePathOffsetAt(const Text& t, float docX, float docY, float dpi = 72.0f);
bool typePathEffectiveRange(const Text& t, float pathLength, bool closed, float& outStart, float& outEnd);
bool typePathFlipRemap(float start, float end, float pathLength, bool closed, float& outStart, float& outEnd);
float typePathMovedOpenRange(float start, float end, float delta, float align, float length, float& outEnd);
bool typeTransformFrameQuad(const Text& t, float outQuad[8], float dpi = 72.0f);
bool typeMoveWithinReach(const Text& t, float docX, float docY, float zoom, float dpi = 72.0f);
bool typeCancelShortcut(bool isEscape, bool isPeriod, bool command, bool shift, bool alt, bool imeComposing);
// after PhotoCraft (crates/ui-egui/src/tools/type_tool/pointer.rs resize_box, box_handle_at, mask_escape_tests.rs)
void typeResizeBox(float x0, float y0, float w0, float h0, int handle, float px, float py, bool alt, float outRect[4]);
int typeBoxHandleHit(const Text& t, float cx, float cy, float zoom, bool overflows = false);
int typeEscapeAction(bool isMask, bool maskEmpty, bool useEscToCommit, bool imeComposing);

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/ime_edit.rs, ime.rs): IME preedit / composition
// state in Unicode character indices, validated against the live text before mutating or underlining.
struct TypeImeState {
    size_t caret = 0, anchor = 0;
    bool hasPreedit = false;
    size_t preeditStart = 0, preeditLen = 0;
    std::string preeditText;
    int layer = -1;
    void clearPreedit() { hasPreedit = false; preeditStart = 0; preeditLen = 0; preeditText.clear(); }
};
struct TypeImeOffsets {
    size_t cursorByte = 0, anchorByte = 0;
    bool hasPreedit = false;
    size_t preeditStartByte = 0, preeditEndByte = 0;
};
bool typeImeOffsets(const std::string& text, const TypeImeState& ed, TypeImeOffsets& out);
bool typeImePreeditIsCurrent(const std::string& text, const TypeImeState& ed, const TypeImeOffsets& off);
bool typeImeReconcilePreedit(const std::string& text, TypeImeState& ed);
bool typeImeUpdate(Text& text, TypeImeState& ed, const std::string& incoming, bool commit);
bool typeImeDeleteChars(Text& text, TypeImeState& ed, size_t beforeChars, size_t afterChars);
bool typeImeDeleteBytes(Text& text, TypeImeState& ed, size_t beforeBytes, size_t afterBytes);
