// Chimera - Artboards parity self-tests, ported from PhotoCraft:
// crates/engine/src/cmd/artboard_cmds/tests.rs
// crates/ui-egui/src/artboard_options_bar_tests.rs
// crates/ui-egui/src/artboard_first_board_tests.rs
// crates/ui-egui/src/artboard_add_mode_tests.rs
#include "doc.h"
#include "menu_file.h"
#include "menu_layer.h"
#include "psd.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;

static bool sameRect(const Rect& a, const Rect& b) {
    return a.x0 == b.x0 && a.y0 == b.y0 && a.x1 == b.x1 && a.y1 == b.y1;
}

static void fillSquare(Layer& l, int x0, int y0, int x1, int y1, uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    for (int y = std::max(0, y0); y < std::min(l.img.h, y1); ++y) {
        for (int x = std::max(0, x0); x < std::min(l.img.w, x1); ++x) {
            uint8_t* p = l.img.at(x, y);
            p[0] = r; p[1] = g; p[2] = b; p[3] = a;
        }
    }
}

static bool pixelClose(const Doc& d, int x, int y, uint8_t r, uint8_t g, uint8_t b, int tol = 4) {
    if (x < 0 || y < 0 || x >= d.w || y >= d.h) return false;
    Image out(d.w, d.h);
    composite(d, out, {0, 0, d.w, d.h}, false);
    const uint8_t* p = out.at(x, y);
    return std::abs((int)p[0] - r) <= tol && std::abs((int)p[1] - g) <= tol && std::abs((int)p[2] - b) <= tol && p[3] > 240;
}

// 1. after artboard_cmds/tests.rs: from_layers_and_group_then_compose_clips,
//    artboard_from_layers_takes_a_custom_size, from_layers_defaults_are_the_selected_layers_size
static bool testArtboardFromLayersAndGroup() {
    Doc d = newDoc(100, 80, false);
    fillSquare(d.layers[0], 10, 10, 30, 40, 255, 0, 0);
    std::string defName; int defW = 0, defH = 0;
    artboardFromLayersDefaults(d, {0}, defName, defW, defH);
    if (defName != "Artboard 1" || defW != 20 || defH != 30) return false;

    // Negative sizes must be refused and leave the doc untouched
    if (artboardFromLayers(d, {0}, "Bad", -5, 20) >= 0) return false;
    if (!d.artboards.empty()) return false;

    // Custom width from layers' top-left (height 0 keeps bounds = 30)
    const int b0 = artboardFromLayers(d, {0}, "Board", 60, 0, ARTBOARD_WHITE);
    if (b0 != 0 || !sameRect(d.artboards[0].rect, {10, 10, 70, 40})) return false;
    if (d.artboards[0].name != "Board") return false;
    // White background shows inside board around red square; red square shows at (15, 15)
    if (!pixelClose(d, 15, 15, 255, 0, 0) || !pixelClose(d, 55, 25, 255, 255, 255)) return false;

    // Refuses a layer that is already inside an artboard
    const int redIdx = (int)d.layers.size() - 1;
    if (artboardOfLayer(d, redIdx) != 0) return false;
    if (artboardFromLayers(d, {redIdx}, "Dup") >= 0) return false;

    // Artboard from Group: plain top-level group becomes an artboard sized to its contents
    Layer blue = emptyLayer(d, "Blue");
    fillSquare(blue, 0, 60, 8, 70, 0, 0, 255);
    d.layers.push_back(std::move(blue));
    const int blueIdx = (int)d.layers.size() - 1;
    groupLayers(d, {blueIdx});
    const int plainGid = d.layers[blueIdx].groupId;
    const int b1 = artboardFromGroup(d, plainGid, ARTBOARD_WHITE);
    if (b1 != 1 || !sameRect(d.artboards[1].rect, {0, 60, 8, 70})) return false;
    // Already an artboard -> refused
    if (artboardFromGroup(d, plainGid) >= 0) return false;
    return true;
}

// 2. after artboard_first_board_tests.rs: the_tools_first_drag_moves_the_background_into_the_board
static bool testFirstDragTakesBackground() {
    Doc d = newDoc(800, 600, true); // layer 0 is white "Background"
    Layer red = emptyLayer(d, "Red");
    fillSquare(red, 100, 100, 300, 250, 255, 0, 0);
    d.layers.push_back(std::move(red));
    const int b = newArtboardEx(d, {400, 300, 600, 500}, ARTBOARD_WHITE, "", "", nullptr, true);
    if (b != 0) return false;
    // Red stays top-level (groupId 0); Background became "Layer 0" inside Artboard 1
    bool redRoot = false, layer0InBoard = false;
    for (int i = 0; i < (int)d.layers.size(); ++i) {
        if (d.layers[i].name == "Red" && d.layers[i].groupId == 0) redRoot = true;
        if (d.layers[i].name == "Layer 0" && artboardOfLayer(d, i) == 0) layer0InBoard = true;
    }
    return redRoot && layer0InBoard && d.w == 800 && d.h == 600;
}

// 3. after artboard_options_bar_tests.rs & artboard_cmds/tests.rs:
//    custom RGB background, multi-board background edit, presets list & preset clearing on hand resize
static bool testCustomBackgroundAndPresets() {
    if (findArtboardPreset("iPhone 8/7/6") < 0 || findArtboardPreset("iPhone 14") < 0) return false;
    Doc d = newDoc(800, 600, false);
    const float teal[3] = {0.2f, 0.6f, 0.8f};
    const int a = newArtboardEx(d, {10, 10, 110, 110}, ARTBOARD_CUSTOM, "A", "", teal, false);
    const int b = newArtboardEx(d, {200, 10, 300, 110}, ARTBOARD_WHITE, "B", "iPhone 14", nullptr, false);
    if (a != 0 || b != 1) return false;
    if (!pixelClose(d, 50, 50, 51, 153, 204, 3)) return false;
    if (d.artboards[1].preset != "iPhone 14") return false;

    // setArtboardPreset resizes keeping top-left and updates preset name
    if (!setArtboardPreset(d, 0, "iPhone 8/7/6")) return false;
    if (d.artboards[0].preset != "iPhone 8/7/6") return false;
    if (!sameRect(d.artboards[0].rect, {10, 10, 760, 1344})) return false;
    // Hand resize clears preset
    if (!setArtboardRect(d, 0, {10, 10, 210, 110}, false)) return false;
    if (!d.artboards[0].preset.empty()) return false;

    // Multi-board background update
    const float green[3] = {0.0f, 1.0f, 0.0f};
    if (!setArtboardBackgrounds(d, {0, 1}, ARTBOARD_CUSTOM, green)) return false;
    if (d.artboards[0].background != ARTBOARD_CUSTOM || d.artboards[1].background != ARTBOARD_CUSTOM) return false;
    return pixelClose(d, 50, 50, 0, 255, 0, 3) && pixelClose(d, 250, 50, 0, 255, 0, 3);
}

// 4. after artboard_options_bar_tests.rs: an_align_entry_moves_two_selected_boards_in_one_step
//    + lone board aligns to canvas + distribute artboards
static bool testAlignAndDistributeArtboards() {
    Doc d = newDoc(600, 400, false);
    const int a = newArtboardEx(d, {40, 10, 140, 110}, ARTBOARD_WHITE, "A");
    const int b = newArtboardEx(d, {300, 200, 380, 300}, ARTBOARD_WHITE, "B");
    if (a != 0 || b != 1) return false;
    // Left Edges (3): B moves to x=40, A stays at x=40
    if (alignArtboards(d, {0, 1}, 3) != 1) return false;
    if (!sameRect(d.artboards[0].rect, {40, 10, 140, 110}) || !sameRect(d.artboards[1].rect, {40, 200, 120, 300})) return false;
    // Top Edges (0): B moves to y=10
    if (alignArtboards(d, {0, 1}, 0) != 1) return false;
    if (!sameRect(d.artboards[1].rect, {40, 10, 120, 110})) return false;
    // Lone board aligns to canvas right edge (5) -> x1 = d.w
    if (alignArtboards(d, {0}, 5) != 1) return false;
    if (d.artboards[0].rect.x1 != d.w) return false;

    // Distribute 3 boards horizontally with equal gaps
    Doc d2 = newDoc(600, 200, false);
    newArtboardEx(d2, {0, 10, 100, 110}, ARTBOARD_WHITE, "B1");
    newArtboardEx(d2, {120, 10, 220, 110}, ARTBOARD_WHITE, "B2");
    newArtboardEx(d2, {400, 10, 500, 110}, ARTBOARD_WHITE, "B3");
    if (distributeArtboards(d2, {0, 1, 2}, false) != 1) return false;
    // Total span 500, widths 300 -> 2 gaps of 100 -> B2 at [200..300]
    return sameRect(d2.artboards[1].rect, {200, 10, 300, 110});
}

// 5. after artboard_cmds/tests.rs: auto-nesting, clipping groups, Euclidean middle rounding, preventAutoNest
static bool testAutoNestAndClippingGroups() {
    Doc d = newDoc(300, 100, false);
    const int a = newArtboardEx(d, {10, 10, 50, 50}, ARTBOARD_WHITE, "A");
    const int b = newArtboardEx(d, {200, 20, 240, 60}, ARTBOARD_WHITE, "B");
    if (a != 0 || b != 1) return false;
    Layer red = emptyLayer(d, "Red");
    fillSquare(red, 10, 10, 30, 30, 255, 0, 0);
    red.groupId = d.artboards[a].groupId;
    d.layers.push_back(std::move(red));
    const int redIdx = (int)d.layers.size() - 1;

    // Clipped green layer above red
    Layer green = emptyLayer(d, "Green");
    fillSquare(green, 10, 10, 50, 50, 0, 255, 0);
    green.groupId = d.artboards[a].groupId;
    green.clip = true;
    d.layers.push_back(std::move(green));
    const int greenIdx = (int)d.layers.size() - 1;

    // Clipped layer dragged alone stays with its base on board A
    moveLayerContents(d, d.layers[greenIdx], 190, 10);
    auto n0 = autoNestLayersToArtboards(d, {greenIdx});
    if (!n0.empty() || artboardOfLayer(d, greenIdx) != a) return false;
    moveLayerContents(d, d.layers[greenIdx], -190, -10);

    // Prevent Auto-Nesting on clipped layer keeps whole clipping group on A
    d.layers[greenIdx].preventAutoNest = true;
    moveLayerContents(d, d.layers[redIdx], 190, 10);
    auto n1 = autoNestLayersToArtboards(d, {redIdx});
    if (!n1.empty() || artboardOfLayer(d, redIdx) != a) return false;

    // Unlock and auto-nest -> base AND clipped layer move to B together
    d.layers[greenIdx].preventAutoNest = false;
    auto n2 = autoNestLayersToArtboards(d, {redIdx});
    if (n2.size() != 2 || artboardOfLayer(d, redIdx) != b || artboardOfLayer(d, greenIdx) != b) return false;

    // Drag onto pasteboard -> leaves board B to top-level (groupId 0)
    moveLayerContents(d, d.layers[redIdx], -100, 0);
    auto n3 = autoNestLayersToArtboards(d, {redIdx});
    if (n3.size() != 2 || artboardOfLayer(d, redIdx) != -1 || artboardOfLayer(d, greenIdx) != -1) return false;

    // Euclidean middle check: boards L [20..30] and R [30..40]; layer [29..31] has middle 30 -> joins R
    Doc d2 = newDoc(80, 40, false);
    const int L = newArtboardEx(d2, {20, 0, 30, 20}, ARTBOARD_WHITE, "L");
    const int R = newArtboardEx(d2, {30, 0, 40, 20}, ARTBOARD_WHITE, "R");
    Layer straddle = emptyLayer(d2, "S");
    fillSquare(straddle, 29, 5, 31, 10, 255, 0, 0);
    d2.layers.push_back(std::move(straddle));
    const int sIdx = (int)d2.layers.size() - 1;
    auto n4 = autoNestLayersToArtboards(d2, {sIdx});
    return n4.size() == 1 && artboardOfLayer(d2, sIdx) == R && L != R;
}

// 6. after artboard_cmds/tests.rs: moving_a_layer_to_another_artboard_keeps_its_place_on_the_board
static bool testKeepRelativePositionOnReorder() {
    Doc d = newDoc(300, 100, false);
    const int a = newArtboardEx(d, {10, 10, 50, 50}, ARTBOARD_WHITE, "A");
    const int b = newArtboardEx(d, {200, 20, 240, 60}, ARTBOARD_WHITE, "B");
    Layer red = emptyLayer(d, "Red");
    fillSquare(red, 10, 10, 30, 30, 255, 0, 0);
    red.groupId = d.artboards[a].groupId;
    d.layers.push_back(std::move(red));
    const int idx = (int)d.layers.size() - 1;

    // Move A -> B with keepRelativePosition=true shifts by (+190, +10) -> [200..220, 20..40]
    if (!reparentLayerKeepRelative(d, idx, d.artboards[b].groupId, true)) return false;
    if (artboardOfLayer(d, idx) != b) return false;
    if (!sameRect(MenuLayer::layerContentBounds(d, d.layers[idx]), {200, 20, 220, 40})) return false;
    if (!pixelClose(d, 205, 25, 255, 0, 0)) return false;

    // Locked layer keeps its canvas position when moved back to A
    d.layers[idx].locked = true;
    if (!reparentLayerKeepRelative(d, idx, d.artboards[a].groupId, true)) return false;
    if (!sameRect(MenuLayer::layerContentBounds(d, d.layers[idx]), {200, 20, 220, 40})) return false;
    return true;
}

// 7. Rearrange (grid/row/col), reorder, duplicate, delete, clearSelectedArtboardGuides, shrinkwrap
static bool testRearrangeGuidesAndShrinkwrap() {
    Doc d = newDoc(400, 300, false);
    newArtboardEx(d, {50, 40, 150, 140}, ARTBOARD_WHITE, "A");
    newArtboardEx(d, {220, 90, 320, 190}, ARTBOARD_WHITE, "B");
    newArtboardEx(d, {10, 180, 110, 280}, ARTBOARD_WHITE, "C");
    // Rearrange into 2-column Grid by Row with 20px spacing
    if (!rearrangeArtboards(d, AB_LAYOUT_GRID_ROW, 2, 20)) return false;
    if (!sameRect(d.artboards[0].rect, {0, 0, 100, 100})) return false;
    if (!sameRect(d.artboards[1].rect, {120, 0, 220, 100})) return false;
    if (!sameRect(d.artboards[2].rect, {0, 120, 100, 220})) return false;

    // Reorder artboard 0 to 2
    if (!moveArtboardOrder(d, 0, 2)) return false;
    if (d.artboards[2].name != "A") return false;

    // Duplicate inPlace vs beside
    const int cp = duplicateArtboard(d, 2, false);
    if (cp < 0 || d.artboards.size() != 4) return false;
    if (!deleteArtboard(d, cp, false) || d.artboards.size() != 3) return false;

    // Guides: only guides strictly inside board 0 ([120..220, 0..100] = B) are cleared
    d.guides = {{true, 150.0f}, {true, 50.0f}, {false, 40.0f}, {false, 180.0f}};
    if (clearSelectedArtboardGuides(d, 0) != 2) return false;
    if (d.guides.size() != 2) return false;

    // Shrinkwrap tightly to union of all 3 boards: [0..220, 0..220]
    if (!shrinkwrapCanvasToArtboards(d)) return false;
    return d.w == 220 && d.h == 220;
}

// 8. after artboard_cmds/tests.rs: export_to_files_and_pdf,
//    artboard_export_moves_paths_notes_slices_and_marks_with_the_board
static bool testExportToFilesPsdAndPdf() {
    Doc d = newDoc(260, 160, false);
    Layer red = emptyLayer(d, "Red");
    fillSquare(red, 200, 100, 210, 110, 255, 0, 0);
    d.layers.push_back(std::move(red));
    const int b0 = artboardFromLayers(d, {(int)d.layers.size() - 1}, "Red Board", 40, 30, ARTBOARD_WHITE);
    const int b1 = newArtboardEx(d, {20, 10, 50, 25}, ARTBOARD_TRANSPARENT, "Empty/One");
    if (b0 != 0 || b1 != 1) return false;
    // Add paths, notes, slices, counts, guides on Red Board (origin 200, 100)
    Slice sl; sl.rect = {210, 110, 230, 125}; sl.name = "S1";
    d.slices.push_back(sl);
    d.notes.push_back({220.0f, 115.0f, "N1"});
    d.counts.push_back({225.0f, 120.0f, "1"});
    d.guides.push_back({true, 215.0f});
    d.guides.push_back({true, 5.0f});

    Doc one;
    if (!makeArtboardDocument(d, b0, one)) return false;
    if (one.w != 40 || one.h != 30) return false;
    if (!sameRect(one.slices[0].rect, {10, 10, 30, 25})) return false;
    if (std::fabs(one.notes[0].x - 20.0f) > 0.01f || std::fabs(one.counts[0].y - 20.0f) > 0.01f) return false;
    if (one.guides.size() != 1 || std::fabs(one.guides[0].pos - 15.0f) > 0.01f) return false;

    const fs::path dir = fs::temp_directory_path() / "chimera-artboards-export-test";
    std::error_code ec;
    fs::remove_all(dir, ec);
    MenuFile::ArtboardExportOpts opts;
    opts.dir = dir.u8string();
    opts.prefix = "site";
    opts.format = "png";
    std::vector<std::string> files; std::string err;
    if (!MenuFile::exportArtboardsToFiles(d, opts, files, err) || files.size() != 2) { fs::remove_all(dir, ec); return false; }
    // Top of Layers panel first: b1 ("Empty/One") is 0000, b0 ("Red Board") is 0001
    if (files[0].find("site_0000_Empty_One.png") == std::string::npos) { fs::remove_all(dir, ec); return false; }
    if (files[1].find("site_0001_Red Board.png") == std::string::npos) { fs::remove_all(dir, ec); return false; }

    // PSD export of single selected artboard (b0)
    MenuFile::ArtboardExportOpts psdOpts;
    psdOpts.dir = dir.u8string(); psdOpts.prefix = ""; psdOpts.format = "psd"; psdOpts.indices = {b0};
    std::vector<std::string> psdFiles;
    if (!MenuFile::exportArtboardsToFiles(d, psdOpts, psdFiles, err) || psdFiles.size() != 1) { fs::remove_all(dir, ec); return false; }
    Doc imported;
    if (!openDoc(psdFiles[0], imported, err) || imported.w != 40 || imported.h != 30) { fs::remove_all(dir, ec); return false; }

    // PDF export
    const std::string pdfPath = (dir / "boards.pdf").u8string();
    int pages = 0;
    if (!MenuFile::exportArtboardsToPdf(d, pdfPath, 85, pages, err) || pages != 2) { fs::remove_all(dir, ec); return false; }
    std::ifstream ifs(pdfPath, std::ios::binary);
    std::string pdf((std::istreambuf_iterator<char>(ifs)), {});
    fs::remove_all(dir, ec);
    return pdf.rfind("%PDF-1.4", 0) == 0 && pdf.find("%%EOF") != std::string::npos && pdf.find("/DCTDecode") != std::string::npos;
}

// 9. Project round-trip of ABX1 section (after FIN1): preset, customColor, preventAutoNest
static bool testArtboardProjectRoundTripAbx1() {
    Doc d = newDoc(200, 150, false);
    d.fileInfo.title = "Artboard Deck";
    const float coral[3] = {0.9f, 0.4f, 0.3f};
    const int b = newArtboardEx(d, {10, 10, 110, 110}, ARTBOARD_CUSTOM, "Card 1", "Instagram Post", coral, false);
    if (b != 0) return false;
    d.layers[0].preventAutoNest = true;
    d.groups[0].preventAutoNest = true;
    const fs::path p = fs::temp_directory_path() / "chimera-abx1-roundtrip.chimera";
    std::string err;
    Doc back;
    const bool ok = saveProject(d, p.u8string(), err) && openDoc(p.u8string(), back, err);
    std::error_code ec; fs::remove(p, ec);
    if (!ok || back.artboards.size() != 1) return false;
    const Artboard& a = back.artboards[0];
    return back.fileInfo.title == "Artboard Deck" &&
           a.background == ARTBOARD_CUSTOM &&
           a.preset == "Instagram Post" &&
           std::fabs(a.customColor[0] - 0.9f) < 1e-4f &&
           std::fabs(a.customColor[1] - 0.4f) < 1e-4f &&
           std::fabs(a.customColor[2] - 0.3f) < 1e-4f &&
           back.layers[0].preventAutoNest &&
           back.groups[0].preventAutoNest;
}

} // namespace

int runArtboardSelfTests(int& totalOut) {
    struct Test { const char* name; bool (*run)(); };
    static const Test tests[] = {
        {"Artboards: From Layers (custom size & defaults) and From Group", testArtboardFromLayersAndGroup},
        {"Artboards: First drag moves Background into board as Layer 0", testFirstDragTakesBackground},
        {"Artboards: Custom RGB background, multi-board recolor & presets", testCustomBackgroundAndPresets},
        {"Artboards: Align (multi & lone-to-canvas) and Distribute", testAlignAndDistributeArtboards},
        {"Artboards: Move auto-nest, clipping groups, Euclidean center & lock", testAutoNestAndClippingGroups},
        {"Artboards: Keep Relative Position when reparenting between boards", testKeepRelativePositionOnReorder},
        {"Artboards: Rearrange grid, reorder, duplicate/delete, guides & shrinkwrap", testRearrangeGuidesAndShrinkwrap},
        {"Artboards: Export to Files (PNG/PSD), marks shift & multi-page PDF", testExportToFilesPsdAndPdf},
        {"Artboards: Project round-trip of ABX1 (preset, customColor, preventAutoNest)", testArtboardProjectRoundTripAbx1},
    };
    int failed = 0;
    for (const Test& t : tests) {
        ++totalOut;
        const bool ok = t.run();
        fprintf(stderr, "selftest: %s: %s\n", ok ? "PASS" : "FAIL", t.name);
        if (!ok) ++failed;
    }
    return failed;
}
