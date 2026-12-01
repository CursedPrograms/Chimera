// Crop tool self-tests ported from PhotoCraft (crates/ui-egui/src/tools/crop_ui/tests.rs, ...).
#include "crop.h"
#include "doc.h"
#include "ops.h"

#include <cmath>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

static bool nearVal(double a, double b, double eps = 1e-9) {
    return std::fabs(a - b) <= eps;
}
static bool nearRect(const std::array<double, 4>& a, const std::array<double, 4>& b, double eps = 1e-9) {
    return nearVal(a[0], b[0], eps) && nearVal(a[1], b[1], eps) && nearVal(a[2], b[2], eps) && nearVal(a[3], b[3], eps);
}
static bool nearPt(const std::array<double, 2>& a, const std::array<double, 2>& b, double eps = 1e-9) {
    return nearVal(a[0], b[0], eps) && nearVal(a[1], b[1], eps);
}

static void simDrag(Crop::State& st, int docId, const std::vector<std::array<double, 2>>& pts,
                    Crop::Modifiers mods, std::optional<double> presetRatio = std::nullopt, double zoom = 1.0) {
    Crop::beginDragClassic(st, docId, pts.front(), zoom);
    for (size_t i = 1; i < pts.size(); ++i) {
        Crop::updateDragClassic(st, pts[i], mods, presetRatio);
    }
    Crop::updateDragClassic(st, pts.back(), mods, presetRatio);
    Crop::releaseDragClassic(st);
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui/tests.rs fitting_a_ratio_keeps_the_centre_angle_and_area)
static bool testCropFitRatioKeepsCentreAngleArea() {
    Crop::State st;
    st.hasRect = true;
    st.rect = {20.0, 10.0, 180.0, 90.0};
    st.angle = 25.0;
    const char* keys[] = {"1:1", "16:9", "9:16", "", "0:0"};
    for (const char* key : keys) {
        const auto before = st.rect;
        const auto parsed = Crop::cropRatioParse(key, 200.0, 100.0);
        std::optional<double> r;
        if (parsed && parsed->first > 0.0 && parsed->second > 0.0) r = parsed->first / parsed->second;
        Crop::fitFrame(st, r, false);
        const auto after = st.rect;
        if (!nearPt(Crop::center(after), Crop::center(before))) return false;
        if (st.angle != 25.0) return false;
        if (!(after[0] >= before[0] && after[1] >= before[1] && after[2] <= before[2] && after[3] <= before[3])) return false;
        if (r) {
            if (std::fabs((after[2] - after[0]) / (after[3] - after[1]) - *r) >= 1e-10) return false;
        } else {
            if (after != before) return false;
        }
    }
    const double bad[] = {0.0, -1.0, std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity()};
    for (double ratio : bad) {
        if (Crop::fittedRatio({0.0, 0.0, 200.0, 100.0}, ratio).has_value()) return false;
    }
    const double mx = (std::numeric_limits<double>::max)();
    if (Crop::fittedRatio({-mx, 0.0, mx, 100.0}, 1.0).has_value()) return false;
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui/tests.rs entering_crop_with_a_saved_ratio_fits_the_selection_or_canvas)
static bool testCropSavedRatioFitsSelectionOrCanvas() {
    Crop::State st;
    Crop::ensureDefaultFrame(st, true, 0, 1, 200, 100, false, {0, 0, 0, 0}, 1.0, false);
    if (!st.hasRect || !nearRect(st.rect, {50.0, 0.0, 150.0, 100.0}) || !st.defaultFrame) return false;
    Crop::cancel(st);
    Crop::ensureDefaultFrame(st, true, 0, 1, 200, 100, true, {20, 10, 100, 50}, 1.0, false);
    if (!st.hasRect || !nearRect(st.rect, {40.0, 10.0, 80.0, 50.0}) || !st.defaultFrame) return false;
    // Leaving the tool drops the untouched ratio-fitted frame (#6750).
    Crop::ensureDefaultFrame(st, false, 0, 1, 200, 100, true, {20, 10, 100, 50}, 1.0, false);
    return !st.hasRect && !st.defaultFrame;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui/tests.rs picking_the_tool_frames_the_canvas_or_the_selection)
static bool testCropPickingToolFramesCanvasOrSelection() {
    Crop::State st;
    Crop::ensureDefaultFrame(st, true, 0, 1, 200, 100, false, {0, 0, 0, 0}, std::nullopt, false);
    if (!st.hasRect || st.rect != std::array<double, 4>{0.0, 0.0, 200.0, 100.0} || !st.defaultFrame) return false;
    // A drag inside the untouched default frame draws a new one instead of moving it.
    simDrag(st, 1, {{50.0, 20.0}, {80.0, 40.0}, {120.0, 70.0}}, {});
    if (!st.hasRect || !nearRect(st.rect, {50.0, 20.0, 120.0, 70.0}) || st.defaultFrame) return false;
    // Now it's a real frame: a drag inside moves it.
    simDrag(st, 1, {{60.0, 30.0}, {70.0, 30.0}}, {});
    if (!st.hasRect || !nearRect(st.rect, {60.0, 20.0, 130.0, 70.0})) return false;
    // Cancelling frames the selection's bounds when there is one.
    Crop::cancel(st);
    Crop::ensureDefaultFrame(st, true, 0, 1, 200, 100, true, {10, 10, 40, 30}, std::nullopt, false);
    if (!st.hasRect || !nearRect(st.rect, {10.0, 10.0, 40.0, 30.0}) || !st.frameFromSelection) return false;
    // Leaving the tool drops the untouched frame.
    Crop::ensureDefaultFrame(st, false, 0, 1, 200, 100, true, {10, 10, 40, 30}, std::nullopt, false);
    return !st.hasRect;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui/tests.rs reset_frames_the_canvas_again_and_can_be_undone,
// reset_holds_the_frame_to_the_ratio_preset, reset_under_an_output_size_leaves_nothing_to_reset)
static bool testCropResetAndBoxUndo() {
    Crop::State st;
    Crop::ensureDefaultFrame(st, true, 0, 1, 200, 100, false, {0, 0, 0, 0}, std::nullopt, false);
    if (Crop::modified(st, true)) return false;
    if (Crop::resetFrame(st, true, 0, 1, 200, 100, false, {0, 0, 0, 0}, std::nullopt, false)) return false;
    if (!st.undo.empty()) return false;

    simDrag(st, 1, {{50.0, 20.0}, {80.0, 40.0}, {120.0, 70.0}}, {});
    if (!Crop::modified(st, true)) return false;
    if (!Crop::resetFrame(st, true, 0, 1, 200, 100, false, {0, 0, 0, 0}, std::nullopt, false)) return false;
    if (!nearRect(st.rect, {0.0, 0.0, 200.0, 100.0}) || Crop::modified(st, true) || !st.defaultFrame) return false;
    if (Crop::showsBeyondCanvas(st, true)) return false;

    if (!Crop::stepHistory(st, false)) return false;
    if (!nearRect(st.rect, {50.0, 20.0, 120.0, 70.0}) || !Crop::showsBeyondCanvas(st, true)) return false;
    if (!Crop::stepHistory(st, true)) return false;
    if (!nearRect(st.rect, {0.0, 0.0, 200.0, 100.0})) return false;

    // Turned default frame is modified: Reset makes it upright.
    st.angle = 0.3;
    if (!Crop::modified(st, true)) return false;
    Crop::resetFrame(st, true, 0, 1, 200, 100, false, {0, 0, 0, 0}, std::nullopt, false);
    if (st.angle != 0.0 || Crop::modified(st, true)) return false;

    // Ratio preset held on Reset.
    simDrag(st, 1, {{50.0, 20.0}, {120.0, 70.0}}, {});
    Crop::resetFrame(st, true, 0, 1, 200, 100, false, {0, 0, 0, 0}, 1.0, false);
    if (!nearRect(st.rect, {50.0, 0.0, 150.0, 100.0}) || Crop::modified(st, true) || !st.defaultFrame) return false;

    // Output size keeps reset frame pending, but Reset itself has nothing left to do until edited.
    simDrag(st, 1, {{50.0, 20.0}, {120.0, 70.0}}, {});
    Crop::resetFrame(st, true, 0, 1, 200, 100, false, {0, 0, 0, 0}, 1.0, true);
    if (!nearRect(st.rect, {50.0, 0.0, 150.0, 100.0})) return false;
    if (!Crop::pending(st, true, 1) || Crop::modified(st, true)) return false;
    simDrag(st, 1, {{60.0, 10.0}, {90.0, 40.0}}, {});
    return Crop::modified(st, true);
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui/tests.rs hit_test_finds_handles_inside_and_outside,
// hit_testing_a_turned_frame_uses_its_own_axes)
static bool testCropHitTestingUprightAndTurned() {
    const std::array<double, 4> r = {10.0, 10.0, 110.0, 60.0};
    if (Crop::hit(r, {10.0, 10.0}, 4.0) != Crop::Hit{Crop::HitKind::Handle, -1, -1}) return false;
    if (Crop::hit(r, {112.0, 61.0}, 4.0) != Crop::Hit{Crop::HitKind::Handle, 1, 1}) return false;
    if (Crop::hit(r, {60.0, 8.0}, 4.0) != Crop::Hit{Crop::HitKind::Handle, 0, -1}) return false;
    if (Crop::hit(r, {108.0, 30.0}, 4.0) != Crop::Hit{Crop::HitKind::Handle, 1, 0}) return false;
    if (Crop::hit(r, {60.0, 30.0}, 4.0) != Crop::Hit{Crop::HitKind::Inside, 0, 0}) return false;
    if (Crop::hit(r, {150.0, 30.0}, 4.0) != Crop::Hit{Crop::HitKind::Outside, 0, 0}) return false;
    // A tiny frame keeps a movable middle.
    if (Crop::hit({0.0, 0.0, 4.0, 4.0}, {2.0, 2.0}, 8.0) != Crop::Hit{Crop::HitKind::Inside, 0, 0}) return false;

    const std::array<double, 4> tr = {40.0, 30.0, 100.0, 70.0};
    if (Crop::hitTurned(tr, 90.0, {70.0, 75.0}, 2.0) != Crop::Hit{Crop::HitKind::Inside, 0, 0}) return false;
    if (Crop::hit(tr, {70.0, 75.0}, 2.0) != Crop::Hit{Crop::HitKind::Outside, 0, 0}) return false;
    if (Crop::hitTurned(tr, 90.0, {45.0, 50.0}, 2.0) != Crop::Hit{Crop::HitKind::Outside, 0, 0}) return false;
    if (Crop::hitTurned(tr, 90.0, {90.0, 20.0}, 2.0) != Crop::Hit{Crop::HitKind::Handle, -1, -1}) return false;
    if (Crop::hitTurned(tr, 90.0, {70.0, 80.0}, 2.0) != Crop::Hit{Crop::HitKind::Handle, 1, 0}) return false;

    const auto c = Crop::corners(tr, 90.0);
    const std::array<std::array<double, 2>, 4> want = {{{90.0, 20.0}, {90.0, 80.0}, {50.0, 80.0}, {50.0, 20.0}}};
    for (int i = 0; i < 4; ++i) if (!nearPt(c[i], want[i])) return false;
    const auto b = Crop::turnedBounds(tr, 90.0);
    if (!nearVal(b[0], 50.0) || !nearVal(b[3], 80.0)) return false;

    if (Crop::resizeIcon(1, 0, 0.0, false) != Crop::CursorKind::ResizeHorizontal) return false;
    if (Crop::resizeIcon(1, 0, 90.0, false) != Crop::CursorKind::ResizeVertical) return false;
    if (Crop::resizeIcon(1, 0, 45.0, false) != Crop::CursorKind::ResizeNwSe) return false;
    if (Crop::resizeIcon(-1, -1, 90.0, false) != Crop::CursorKind::ResizeNeSw) return false;
    if (Crop::normalizedAngle(540.0) != 180.0) return false;
    if (Crop::normalizedAngle(-190.0) != 170.0) return false;
    if (Crop::normalizedAngle(std::numeric_limits<double>::quiet_NaN()) != 0.0) return false;
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui/tests.rs dragging_outside_turns_the_frame_about_its_centre)
static bool testCropOutsideRotationAndSnap() {
    Crop::State st;
    st.hasRect = true;
    st.rect = {40.0, 30.0, 100.0, 70.0};
    simDrag(st, 1, {{150.0, 50.0}, {140.0, 70.0}, {70.0, 95.0}}, {});
    if (!nearVal(st.angle, 90.0) || st.rect != std::array<double, 4>{40.0, 30.0, 100.0, 70.0}) return false;
    simDrag(st, 1, {{70.0, 120.0}, {-10.0, 50.0}, {70.0, -20.0}}, {});
    if (!nearVal(st.angle, -90.0)) return false;
    st.angle = 0.0;
    const double rad = 22.0 * 3.14159265358979323846 / 180.0;
    simDrag(st, 1, {{150.0, 50.0}, {70.0 + 80.0 * std::cos(rad), 50.0 + 80.0 * std::sin(rad)}}, {true, false, false});
    if (st.angle != 15.0) return false;

    // Click outside untouched default frame keeps defaultFrame; drag outside turns it into real frame.
    Crop::State st2;
    Crop::ensureDefaultFrame(st2, true, 0, 1, 200, 100, false, {0, 0, 0, 0}, std::nullopt, false);
    simDrag(st2, 1, {{250.0, 50.0}}, {});
    if (!st2.defaultFrame) return false;
    simDrag(st2, 1, {{250.0, 50.0}, {250.0, 80.0}}, {});
    return !st2.defaultFrame && st2.angle > 0.0;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui/tests.rs resizing_a_turned_frame_moves_along_its_axes_and_keeps_the_opposite_edge)
static bool testCropTurnedResizeAndMove() {
    const std::array<double, 4> r = {40.0, 30.0, 100.0, 70.0};
    const auto n = Crop::resizedTurned(r, 90.0, 1, 0, {0.0, 10.0}, std::nullopt, false);
    if (!nearVal(n[2] - n[0], 70.0) || !nearVal(n[3] - n[1], 40.0)) return false;
    const auto oldC = Crop::corners(r, 90.0), newC = Crop::corners(n, 90.0);
    if (!nearPt(oldC[0], newC[0]) || !nearPt(oldC[3], newC[3])) return false;
    const auto same = Crop::resizedTurned(r, 90.0, 1, 0, {25.0, 0.0}, std::nullopt, false);
    if (!nearRect(same, r)) return false;
    if (Crop::resizedTurned(r, 0.0, 1, 1, {5.0, 6.0}, std::nullopt, false) != Crop::resized(r, 1, 1, {5.0, 6.0}, std::nullopt, false)) return false;

    Crop::State st;
    st.hasRect = true; st.rect = r; st.angle = 90.0;
    simDrag(st, 1, {{70.0, 80.0}, {70.0, 90.0}}, {});
    if (!nearRect(st.rect, n)) return false;
    simDrag(st, 1, {{70.0, 50.0}, {80.0, 55.0}}, {});
    if (!nearRect(st.rect, {n[0] + 10.0, n[1] + 5.0, n[2] + 10.0, n[3] + 5.0}) || st.angle != 90.0) return false;
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui/tests.rs handles_resize_with_shift_and_alt,
// shift_resize_follows_the_diagonal_of_the_top_right_and_bottom_left_corners,
// dragging_a_handle_past_the_other_side_flips_and_collapse_reverts)
static bool testCropResizeModifiersDiagonalAndFlip() {
    Crop::State st;
    st.hasRect = true; st.rect = {20.0, 20.0, 100.0, 60.0};
    simDrag(st, 1, {{100.0, 40.0}, {120.0, 50.0}}, {});
    if (!nearRect(st.rect, {20.0, 20.0, 120.0, 60.0})) return false;
    simDrag(st, 1, {{120.0, 60.0}, {140.0, 70.0}}, {});
    if (!nearRect(st.rect, {20.0, 20.0, 140.0, 70.0})) return false;

    // Shift on top-left corner follows frame's diagonal (#10871).
    st.rect = {20.0, 20.0, 140.0, 70.0};
    simDrag(st, 1, {{20.0, 20.0}, {10.0, 0.0}}, {true, false, false});
    if (!nearVal(st.rect[2], 140.0) || !nearVal(st.rect[3], 70.0)) return false;
    if (!nearVal((st.rect[2] - st.rect[0]) / (st.rect[3] - st.rect[1]), 120.0 / 50.0)) return false;
    if (!nearVal(st.rect[3] - st.rect[1], 50.0 * (1.0 + 2200.0 / 16900.0))) return false;

    // Top-right and bottom-left corners follow the other diagonal.
    st.rect = {20.0, 20.0, 140.0, 70.0};
    simDrag(st, 1, {{140.0, 20.0}, {150.0, 0.0}}, {true, false, false});
    if (!nearVal(st.rect[0], 20.0) || !nearVal(st.rect[3], 70.0)) return false;
    if (!nearVal(st.rect[2], 140.0 + 2640.0 / 169.0) || !nearVal(st.rect[1], 20.0 - 1100.0 / 169.0)) return false;

    st.rect = {20.0, 20.0, 140.0, 70.0};
    simDrag(st, 1, {{20.0, 70.0}, {10.0, 90.0}}, {true, false, false});
    if (!nearVal(st.rect[2], 140.0) || !nearVal(st.rect[1], 20.0)) return false;
    if (!nearVal(st.rect[0], 20.0 - 2640.0 / 169.0) || !nearVal(st.rect[3], 70.0 + 1100.0 / 169.0)) return false;

    // Alt resizes about centre.
    st.rect = {40.0, 20.0, 80.0, 60.0};
    simDrag(st, 1, {{80.0, 40.0}, {90.0, 40.0}}, {false, true, false});
    if (!nearRect(st.rect, {30.0, 20.0, 90.0, 60.0})) return false;

    // Options-bar ratio holds on an edge drag, centred on the other axis.
    st.rect = {40.0, 20.0, 80.0, 60.0};
    simDrag(st, 1, {{80.0, 40.0}, {100.0, 40.0}}, {}, 1.0);
    if (!nearRect(st.rect, {40.0, 10.0, 100.0, 70.0})) return false;

    // Dragging a handle past opposite side flips; collapse reverts.
    st.rect = {20.0, 20.0, 60.0, 60.0};
    simDrag(st, 1, {{60.0, 40.0}, {10.0, 40.0}}, {});
    if (!nearRect(st.rect, {10.0, 20.0, 20.0, 60.0})) return false;
    simDrag(st, 1, {{20.0, 40.0}, {10.0, 40.0}}, {});
    return nearRect(st.rect, {10.0, 20.0, 20.0, 60.0});
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui/tests.rs space_repositions_the_frame_being_drawn)
static bool testCropSpaceRepositionsDrawingFrame() {
    Crop::State st;
    Crop::beginDragClassic(st, 1, {10.0, 10.0}, 1.0);
    Crop::updateDragClassic(st, {50.0, 40.0}, {}, std::nullopt);
    if (!Crop::active(st, true)) return false;
    st.space = true;
    Crop::updateDragClassic(st, {70.0, 50.0}, {}, std::nullopt);
    if (!nearRect(st.rect, {30.0, 20.0, 70.0, 50.0})) return false;
    st.space = false;
    Crop::updateDragClassic(st, {90.0, 60.0}, {}, std::nullopt);
    Crop::releaseDragClassic(st);
    return nearRect(st.rect, {30.0, 20.0, 90.0, 60.0}) && !Crop::active(st, true);
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui/tests.rs a_pending_crop_greys_the_menus_photoshop_greys,
// history_jumps_wait_for_a_pending_crop, a_pending_crop_stays_with_its_document)
static bool testCropMenuBlockingHistoryGuardsAndStaleDoc() {
    Crop::State st;
    Crop::ensureDefaultFrame(st, true, 0, 1, 200, 100, false, {0, 0, 0, 0}, std::nullopt, false);
    if (Crop::blocks(st, true, 1, "file.new")) return false; // untouched default frame blocks nothing
    simDrag(st, 1, {{10.0, 10.0}, {50.0, 40.0}}, {});
    if (!Crop::pending(st, true, 1)) return false;
    const char* kept[] = {
        "file.close", "file.save", "file.saveAs", "file.saveACopy", "edit.undo", "edit.redo",
        "edit.toggleLastState", "edit.search", "image.crop", "view.zoomIn", "view.rulers",
        "window.panel.layers", "help.about"
    };
    const char* greyed[] = {
        "file.new", "file.open", "edit.cut", "edit.fill", "image.imageSize", "layer.new.layer",
        "select.all", "filter.blur.gaussianBlur", "view.proofSetup.workingCmyk", "view.flipHorizontal",
        "view.screenMode.fullScreen", "window.workspace.essentials", "window.panel.adjustments", "help.systemInfo"
    };
    for (const char* id : kept) if (Crop::blocks(st, true, 1, id)) return false;
    for (const char* id : greyed) if (!Crop::blocks(st, true, 1, id)) return false;
    if (!Crop::holdsHistory(st, true, 1, "history.selectState")) return false;
    if (!Crop::holdsHistory(st, true, 1, "history.stepBackward")) return false;
    if (Crop::historyEnabled(st, true, "edit.undo") != true) return false;
    if (Crop::historyEnabled(st, true, "edit.redo") != false) return false;
    if (Crop::historyEnabled(st, true, "edit.toggleLastState") != false) return false;

    // Switching document cancels stale crop and resets angle.
    st.angle = 30.0;
    if (!Crop::cancelStale(st, 2)) return false;
    if (st.hasRect || st.angle != 0.0) return false;
    // Closing a dismissed document never hides the next tab's frame (dismissed keyed by docId).
    Crop::ensureDefaultFrame(st, true, 0, 10, 200, 100, false, {0, 0, 0, 0}, std::nullopt, false);
    Crop::dismiss(st, true, 10, 200, 100);
    Crop::ensureDefaultFrame(st, true, 0, 10, 200, 100, false, {0, 0, 0, 0}, std::nullopt, false);
    if (st.hasRect) return false;
    Crop::ensureDefaultFrame(st, true, 0, 11, 200, 100, false, {0, 0, 0, 0}, std::nullopt, false);
    return st.hasRect && st.defaultFrame;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui/tests.rs turn_cursor_points_at_the_quadrant_corner,
// cursor_follows_the_frame, cursor_inside_the_default_frame_draws, double_click_inside_the_frame_commits)
static bool testCropCursorsAndDoubleClickCommit() {
    Crop::State st;
    if (Crop::cursorAt(st, true, false, {5.0, 5.0}, 1.0, 0.0, false) != Crop::CursorKind::None) return false;
    st.hasRect = true; st.rect = {20.0, 20.0, 100.0, 60.0};
    if (Crop::cursorAt(st, true, false, {20.0, 20.0}, 1.0, 0.0, false) != Crop::CursorKind::ResizeNwSe) return false;
    if (Crop::cursorAt(st, true, false, {100.0, 20.0}, 1.0, 0.0, false) != Crop::CursorKind::ResizeNeSw) return false;
    if (Crop::cursorAt(st, true, false, {60.0, 60.0}, 1.0, 0.0, false) != Crop::CursorKind::ResizeVertical) return false;
    if (Crop::cursorAt(st, true, false, {60.0, 40.0}, 1.0, 0.0, false) != Crop::CursorKind::Move) return false;
    if (Crop::cursorAt(st, true, false, {150.0, 40.0}, 1.0, 0.0, false) != Crop::CursorKind::Turn) return false;
    // Flip horizontal mirrors corner arrows.
    if (Crop::cursorAt(st, true, false, {20.0, 20.0}, 1.0, 0.0, true) != Crop::CursorKind::ResizeNeSw) return false;
    if (Crop::cursorAt(st, true, false, {100.0, 20.0}, 1.0, 0.0, true) != Crop::CursorKind::ResizeNwSe) return false;
    // Inside untouched default frame draws (Crosshair).
    st.defaultFrame = true;
    if (Crop::cursorAt(st, true, false, {60.0, 40.0}, 1.0, 0.0, false) != Crop::CursorKind::Crosshair) return false;
    st.defaultFrame = false;

    // Turn cursor quadrant directions.
    const double h = 0.70710678118654752440;
    auto checkDir = [&](std::array<double, 2> p, std::array<double, 2> want) {
        const auto d = Crop::turnCursorDir(st, true, false, p, 1.0);
        return d && nearPt(*d, want);
    };
    if (!checkDir({0.0, 0.0}, {h, h})) return false;
    if (!checkDir({130.0, 5.0}, {-h, h})) return false;
    if (!checkDir({130.0, 90.0}, {-h, -h})) return false;
    if (!checkDir({5.0, 90.0}, {h, -h})) return false;
    if (Crop::turnCursorDir(st, true, false, {60.0, 40.0}, 1.0).has_value()) return false;
    if (Crop::turnCursorDir(st, true, false, {20.0, 20.0}, 1.0).has_value()) return false;
    st.angle = 45.0;
    if (!checkDir({0.0, 0.0}, {1.0, 0.0})) return false;

    // Double-click inside frame commits; on handle or outside does not.
    st.angle = 0.0;
    if (!Crop::commitsAt(st, true, {60.0, 40.0}, 1.0)) return false;
    if (Crop::commitsAt(st, true, {20.0, 20.0}, 1.0)) return false;
    if (Crop::commitsAt(st, true, {150.0, 40.0}, 1.0)) return false;
    st.angle = 30.0;
    if (!Crop::commitsAt(st, true, {60.0, 40.0}, 1.0)) return false;
    if (Crop::commitsAt(st, true, {25.0, 22.0}, 1.0)) return false;
    return !Crop::commitsAt(st, false, {60.0, 40.0}, 1.0);
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui/tests.rs arrow_keys_nudge_the_pending_frame,
// x_swaps_the_frame_orientation_not_the_colours, readout_shows_the_frame_size_while_drawing_or_resizing,
// info_panel_shows_the_pending_frame_size)
static bool testCropNudgeSwapAndReadouts() {
    Crop::State st;
    st.hasRect = true; st.rect = {20.0, 20.0, 100.0, 60.0};
    if (!Crop::nudgeClassic(st, true, 1.0, 0.0)) return false;
    if (!nearRect(st.rect, {21.0, 20.0, 101.0, 60.0})) return false;
    if (!Crop::nudgeClassic(st, true, 0.0, 10.0)) return false;
    if (!nearRect(st.rect, {21.0, 30.0, 101.0, 70.0})) return false;
    if (!st.editing || st.defaultFrame) return false;
    // Non-finite step consumes key but keeps frame intact.
    if (!Crop::nudgeClassic(st, true, std::numeric_limits<double>::quiet_NaN(), 0.0)) return false;
    if (!nearRect(st.rect, {21.0, 30.0, 101.0, 70.0})) return false;

    // X orientation swap + ratio swap.
    st.rect = {20.0, 20.0, 100.0, 60.0}; st.angle = 25.0;
    std::string ratioKey = "16:9";
    if (!Crop::swapOrientationState(st, true, ratioKey, 200.0, 100.0, std::nullopt, false)) return false;
    if (!nearRect(st.rect, {40.0, 0.0, 80.0, 80.0}) || st.angle != 25.0 || ratioKey != "9:16") return false;
    if (Crop::swappedRatio("original", 200.0, 100.0) != std::optional<std::string>("100:200")) return false;
    if (Crop::swappedRatio("1.414:1", 1.0, 1.0) != std::optional<std::string>("1:1.414")) return false;
    if (Crop::swappedRatio("0:5", 1.0, 1.0).has_value()) return false;
    // Square default frame stays untouched on turnFrame.
    Crop::State sq;
    sq.hasRect = true; sq.rect = {50.0, 0.0, 150.0, 100.0}; sq.defaultFrame = true; sq.editing = false;
    if (Crop::turnFrame(sq, true, 1.0)) return false;
    if (!sq.defaultFrame || sq.editing) return false;

    // Readouts: sizing while drawing/resizing, infoSize between gestures, fillLabel.
    Crop::State rd;
    Crop::beginDragClassic(rd, 1, {10.0, 10.0}, 1.0);
    if (Crop::sizing(rd).has_value()) return false;
    Crop::updateDragClassic(rd, {70.4, 50.6}, {}, std::nullopt);
    const auto sz = Crop::sizing(rd);
    if (!sz || !nearPt(*sz, {60.0, 41.0})) return false;
    Crop::releaseDragClassic(rd);
    if (Crop::sizing(rd).has_value()) return false;
    const auto inf = Crop::infoSize(rd, true);
    if (!inf || !nearPt(*inf, {60.0, 41.0})) return false;
    if (Crop::infoSize(rd, false).has_value()) return false;
    if (std::string(Crop::fillLabel(true)) != "Background (default)") return false;
    if (std::string(Crop::fillLabel(false)) != "Transparent (default)") return false;
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui/tests.rs commit_passes_the_fill_choice,
// degenerate_and_bad_input_never_panics)
static bool testCropExtendingFillAndDegenerateGuards() {
    auto makeGrey = []() {
        Doc d = newDoc(60, 40, false);
        for (size_t i = 0; i < d.layers[0].img.px.size(); i += 4) {
            d.layers[0].img.px[i] = 128; d.layers[0].img.px[i + 1] = 128;
            d.layers[0].img.px[i + 2] = 128; d.layers[0].img.px[i + 3] = 255;
        }
        return d;
    };
    const uint8_t black[3] = {0, 0, 0};
    // Delete Cropped Pixels on + Background fill: extending corner is black background colour.
    Doc dBg = makeGrey();
    cropCanvas(dBg, {-10, -10, 70, 50}, true, black, false);
    if (dBg.w != 80 || dBg.h != 60) return false;
    if (dBg.layers[0].img.at(0, 0)[0] > 5 || dBg.layers[0].img.at(0, 0)[3] != 255) return false;
    // Content-Aware fill: extending corner is filled from the 128 grey surroundings.
    Doc dCa = makeGrey();
    cropCanvas(dCa, {-10, -10, 70, 50}, true, black, true);
    if (dCa.w != 80 || dCa.h != 60) return false;
    if (std::abs((int)dCa.layers[0].img.at(0, 0)[0] - 128) > 15) return false;
    // Delete Cropped Pixels off: layer keeps original pixels at offset (+10, +10), outside is transparent.
    Doc dTr = makeGrey();
    cropCanvas(dTr, {-10, -10, 70, 50}, false, black, false);
    if (dTr.w != 80 || dTr.h != 60 || dTr.layers[0].x != 10 || dTr.layers[0].y != 10) return false;

    // Degenerate / non-finite frames and drags never crash or corrupt angle to non-finite.
    Crop::State bad;
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    bad.hasRect = true; bad.rect = {nan, 0.0, 10.0, 10.0};
    simDrag(bad, 1, {{5.0, 5.0}, {nan, 3.0}, {6.0, 7.0}}, {true, true, false});
    bad.rect = {10.0, 10.0, 50.0, 40.0}; bad.angle = inf;
    simDrag(bad, 1, {{90.0, 90.0}, {nan, inf}}, {true, false, false});
    return std::isfinite(Crop::angleOf(bad)) && !Crop::frameSize({nan, 0.0, 1.0, 1.0}).has_value();
}

// ---------- Crop mode tests (after PhotoCraft crates/ui-egui/src/tools/crop_mode/tests.rs) ----------

static std::array<std::array<double, 2>, 4> screenBox(const Crop::State& st, const Crop::ViewState& view,
                                                      const std::array<double, 2>& vpCenter) {
    const auto cs = Crop::corners(st.rect, Crop::angleOf(st));
    return {
        Crop::viewToScreen(view, vpCenter, cs[0]),
        Crop::viewToScreen(view, vpCenter, cs[1]),
        Crop::viewToScreen(view, vpCenter, cs[2]),
        Crop::viewToScreen(view, vpCenter, cs[3]),
    };
}
static bool isUprightBox(const std::array<std::array<double, 2>, 4>& q) {
    return std::fabs(q[0][1] - q[1][1]) < 0.01 && std::fabs(q[2][1] - q[3][1]) < 0.01 &&
           std::fabs(q[0][0] - q[3][0]) < 0.01 && std::fabs(q[1][0] - q[2][0]) < 0.01 &&
           q[1][0] > q[0][0] && q[3][1] > q[0][1];
}
static bool closeBox(const std::array<std::array<double, 2>, 4>& a, const std::array<std::array<double, 2>, 4>& b, double eps = 0.02) {
    for (int i = 0; i < 4; ++i)
        if (std::hypot(a[i][0] - b[i][0], a[i][1] - b[i][1]) >= eps) return false;
    return true;
}
static std::array<double, 2> boxMid(const std::array<std::array<double, 2>, 4>& q) {
    return {(q[0][0] + q[2][0]) / 2.0, (q[0][1] + q[2][1]) / 2.0};
}
static void screenDragMode(Crop::State& st, Crop::ViewState& view, const std::array<double, 2>& vpCenter,
                           const std::vector<std::array<double, 2>>& pts, Crop::Modifiers mods,
                           const Crop::ModeOptions& opt, double docW = 200.0, double docH = 100.0) {
    const auto d0 = Crop::viewToDoc(view, vpCenter, pts.front());
    Crop::beginDrag(st, view, true, 1, d0, opt);
    for (size_t i = 1; i < pts.size(); ++i) {
        const auto di = Crop::viewToDoc(view, vpCenter, pts[i]);
        Crop::updateDrag(st, view, true, di, mods, std::nullopt, docW, docH, opt);
    }
    const auto dLast = Crop::viewToDoc(view, vpCenter, pts.back());
    Crop::updateDrag(st, view, true, dLast, mods, std::nullopt, docW, docH, opt);
    Crop::releaseDrag(st, view, true, opt);
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_mode/tests.rs dragging_outside_turns_the_image_and_the_box_stays_upright)
static bool testCropModeTurnImageKeepsBoxUpright() {
    const std::array<double, 2> vp = {400.0, 300.0};
    Crop::ViewState v{1.0, {100.0, 50.0}, 0.0, false};
    Crop::State st;
    st.hasRect = true; st.rect = {40.0, 30.0, 100.0, 70.0}; st.defaultFrame = false;
    const Crop::ModeOptions opt{false, true, false};
    const auto before = screenBox(st, v, vp);
    // Sweep +90° clockwise on screen: image turns +90°, frame angle is -90°, box stays upright & put!
    screenDragMode(st, v, vp, {{450.0, 300.0}, {440.0, 320.0}, {370.0, 380.0}}, {}, opt);
    if (!nearVal(Crop::angleOf(st), -90.0, 0.01)) return false;
    if (!nearVal(v.rotation, 90.0, 0.01)) return false;
    if (!isUprightBox(screenBox(st, v, vp)) || !closeBox(screenBox(st, v, vp), before)) return false;
    // Shift snaps in 15° steps: 22° sweep -> -105°.
    const double a = 22.0 * 3.14159265358979323846 / 180.0;
    screenDragMode(st, v, vp, {{450.0, 300.0}, {370.0 + 80.0 * std::cos(a), 300.0 + 80.0 * std::sin(a)}}, {true, false, false}, opt);
    if (!nearVal(Crop::angleOf(st), -105.0, 0.01)) return false;
    return isUprightBox(screenBox(st, v, vp)) && closeBox(screenBox(st, v, vp), before) && !Crop::turning(st).has_value();
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_mode/tests.rs a_move_never_recentres_the_box,
// dragging_inside_moves_the_image_under_the_box)
static bool testCropModeMoveImageNeverRecentresBox() {
    const std::array<double, 2> vp = {400.0, 300.0};
    Crop::ViewState v{1.0, {100.0, 50.0}, 0.0, false};
    Crop::State st;
    st.hasRect = true; st.rect = {40.0, 30.0, 100.0, 70.0}; st.defaultFrame = false;
    const Crop::ModeOptions opt{false, true, false};
    const auto before = screenBox(st, v, vp);
    screenDragMode(st, v, vp, {{370.0, 300.0}, {380.0, 305.0}, {390.0, 310.0}}, {}, opt);
    if (!nearRect(st.rect, {20.0, 20.0, 80.0, 60.0}, 1e-3)) return false;
    if (!closeBox(screenBox(st, v, vp), before)) return false;
    if (std::hypot(boxMid(screenBox(st, v, vp))[0] - 370.0, boxMid(screenBox(st, v, vp))[1] - 300.0) >= 0.02) return false;

    // Turned 30° first: move follows pointer on screen along turned image.
    const double rad = 30.0 * 3.14159265358979323846 / 180.0;
    screenDragMode(st, v, vp, {{450.0, 300.0}, {370.0 + 80.0 * std::cos(rad), 300.0 + 80.0 * std::sin(rad)}}, {}, opt);
    if (!nearVal(Crop::angleOf(st), -30.0, 0.01)) return false;
    const auto before2 = screenBox(st, v, vp);
    const auto img0 = Crop::viewToScreen(v, vp, {0.0, 0.0});
    const auto c0 = Crop::center(st.rect);
    screenDragMode(st, v, vp, {{370.0, 300.0}, {400.0, 300.0}}, {}, opt);
    const auto img1 = Crop::viewToScreen(v, vp, {0.0, 0.0});
    const auto c1 = Crop::center(st.rect);
    if (!closeBox(screenBox(st, v, vp), before2)) return false;
    if (std::hypot((img1[0] - img0[0]) - 30.0, img1[1] - img0[1]) >= 0.05) return false;
    return nearVal(std::hypot(c1[0] - c0[0], c1[1] - c0[1]), 30.0, 1e-3);
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_mode/tests.rs the_readout_is_the_images_turn_clockwise_positive)
static bool testCropModeTurnReadoutClockwisePositive() {
    const std::array<double, 2> vp = {400.0, 300.0};
    const double rad = 30.0 * 3.14159265358979323846 / 180.0;
    const std::array<double, 2> p0 = {450.0, 300.0};
    const std::array<double, 2> p1 = {370.0 + 80.0 * std::cos(rad), 300.0 + 80.0 * std::sin(rad)};
    // Default mode: clockwise sweep shows +30°, frame angle is -30°.
    Crop::ViewState v{1.0, {100.0, 50.0}, 0.0, false};
    Crop::State st; st.hasRect = true; st.rect = {40.0, 30.0, 100.0, 70.0};
    const Crop::ModeOptions defOpt{false, true, false};
    Crop::beginDrag(st, v, true, 1, Crop::viewToDoc(v, vp, p0), defOpt);
    Crop::updateDrag(st, v, true, Crop::viewToDoc(v, vp, p1), {}, std::nullopt, 200.0, 100.0, defOpt);
    const auto shown = Crop::turning(st);
    if (!shown || !nearVal(*shown, 30.0, 0.01) || !nearVal(Crop::angleOf(st), -30.0, 0.01)) return false;
    Crop::releaseDrag(st, v, true, defOpt);
    if (std::signbit(Crop::imageTurn(0.0))) return false; // never -0.0

    // Classic mode: shows +30° frame turn.
    Crop::ViewState vc{1.0, {100.0, 50.0}, 0.0, false};
    Crop::State stc; stc.hasRect = true; stc.rect = {40.0, 30.0, 100.0, 70.0};
    const Crop::ModeOptions clsOpt{true, true, false};
    Crop::beginDrag(stc, vc, true, 1, Crop::viewToDoc(vc, vp, p0), clsOpt);
    Crop::updateDrag(stc, vc, true, Crop::viewToDoc(vc, vp, p1), {}, std::nullopt, 200.0, 100.0, clsOpt);
    const auto shownC = Crop::turning(stc);
    return shownC && nearVal(*shownC, 30.0, 0.01);
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_mode/tests.rs auto_center_keeps_the_box_centred_while_a_handle_is_dragged)
static bool testCropModeAutoCenterLiveResize() {
    const std::array<double, 2> vp = {400.0, 300.0};
    for (bool autoCenter : {true, false}) {
        Crop::ViewState v{1.0, {100.0, 50.0}, 0.0, false};
        Crop::State st; st.hasRect = true; st.rect = {40.0, 30.0, 100.0, 70.0};
        const Crop::ModeOptions opt{false, autoCenter, false};
        // Turn 90° clockwise on screen first (-90° on image).
        screenDragMode(st, v, vp, {{450.0, 300.0}, {370.0, 380.0}}, {}, opt);
        const auto q = screenBox(st, v, vp);
        if (!isUprightBox(q)) return false;
        const std::array<double, 2> right = {q[1][0], (q[1][1] + q[2][1]) / 2.0};
        Crop::beginDrag(st, v, true, 1, Crop::viewToDoc(v, vp, right), opt);
        for (double dx : {10.0, 20.0}) {
            Crop::updateDrag(st, v, true, Crop::viewToDoc(v, vp, {right[0] + dx, right[1]}), {}, std::nullopt, 200.0, 100.0, opt);
            const auto n = screenBox(st, v, vp);
            if (!isUprightBox(n)) return false;
            if (!nearVal(n[1][0], right[0] + dx, 0.02)) return false;
            if (autoCenter) {
                if (std::hypot(boxMid(n)[0] - boxMid(q)[0], boxMid(n)[1] - boxMid(q)[1]) >= 0.02) return false;
                if (!nearVal((n[1][0] - n[0][0]) - (q[1][0] - q[0][0]), 2.0 * dx, 0.02)) return false;
            } else {
                if (!nearVal(n[0][0], q[0][0], 0.02)) return false;
            }
            if (!nearVal(n[3][1] - n[0][1], q[3][1] - q[0][1], 0.02)) return false;
        }
        Crop::releaseDrag(st, v, true, opt);
        if (autoCenter) {
            // Opposite edge stayed put on the image!
            const auto leftNow = Crop::corners(st.rect, Crop::angleOf(st))[0];
            const auto leftWas = Crop::corners({40.0, 30.0, 100.0, 70.0}, -90.0)[0];
            if (!nearPt(leftNow, leftWas, 1e-3)) return false;
        }
    }
    // Collapsed live-centred resize restores both frame and view.
    Crop::ViewState v{1.0, {100.0, 50.0}, 0.0, false};
    Crop::State st; st.hasRect = true; st.rect = {40.0, 30.0, 100.0, 70.0};
    const Crop::ModeOptions opt{false, true, false};
    const auto q = screenBox(st, v, vp);
    const std::array<double, 2> right = {q[1][0], (q[1][1] + q[2][1]) / 2.0};
    screenDragMode(st, v, vp, {right, {370.0, 300.0}}, {}, opt);
    return nearRect(st.rect, {40.0, 30.0, 100.0, 70.0}) && nearPt(v.center, {100.0, 50.0});
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_mode/tests.rs box_undo_and_redo_keep_the_box_put,
// arrows_nudge_the_image_shift_by_ten_and_x_recentres, picking_the_crop_tool_turns_a_rotated_view_upright)
static bool testCropModeUndoNudgeAndRotateView() {
    const std::array<double, 2> vp = {400.0, 300.0};
    for (bool autoCenter : {false, true}) {
        Crop::ViewState v{1.0, {100.0, 50.0}, 0.0, false};
        Crop::State st; st.hasRect = true; st.rect = {40.0, 30.0, 100.0, 70.0};
        const Crop::ModeOptions opt{false, autoCenter, false};
        screenDragMode(st, v, vp, {{450.0, 300.0}, {370.0, 380.0}}, {}, opt);
        const auto turned = st.rect;
        screenDragMode(st, v, vp, {{370.0, 300.0}, {380.0, 305.0}, {390.0, 310.0}}, {}, opt);
        const auto moved = st.rect;
        const std::array<double, 2> want = autoCenter ? std::array<double, 2>{400.0, 300.0} : std::array<double, 2>{370.0, 300.0};
        if (!Crop::stepHistoryWithView(st, v, true, false, opt) || !nearRect(st.rect, turned, 1e-3)) return false;
        if (std::hypot(boxMid(screenBox(st, v, vp))[0] - want[0], boxMid(screenBox(st, v, vp))[1] - want[1]) >= 0.05) return false;
        if (!Crop::stepHistoryWithView(st, v, true, false, opt) || !nearVal(Crop::angleOf(st), 0.0)) return false;
        if (!Crop::stepHistoryWithView(st, v, true, true, opt)) return false;
        if (!Crop::stepHistoryWithView(st, v, true, true, opt) || !nearRect(st.rect, moved, 1e-3)) return false;
    }

    // Default mode arrows nudge image, X re-centres with Auto Center.
    Crop::ViewState vn{1.0, {100.0, 50.0}, 0.0, false};
    Crop::State stn; stn.hasRect = true; stn.rect = {40.0, 30.0, 100.0, 70.0}; stn.angle = -90.0;
    const Crop::ModeOptions opt{false, true, false};
    Crop::syncView(stn, vn, true, true, false);
    const auto before = screenBox(stn, vn, vp);
    const auto img0 = Crop::viewToScreen(vn, vp, {0.0, 0.0});
    Crop::nudge(stn, vn, true, 1.0, 0.0, opt);
    const auto img1 = Crop::viewToScreen(vn, vp, {0.0, 0.0});
    if (!closeBox(screenBox(stn, vn, vp), before) || std::hypot((img1[0] - img0[0]) - 1.0, img1[1] - img0[1]) >= 0.02) return false;
    Crop::nudge(stn, vn, true, 0.0, 10.0, opt);
    const auto img2 = Crop::viewToScreen(vn, vp, {0.0, 0.0});
    if (!closeBox(screenBox(stn, vn, vp), before) || std::hypot((img2[0] - img0[0]) - 1.0, (img2[1] - img0[1]) - 10.0) >= 0.02) return false;
    std::string rk;
    Crop::swapOrientation(stn, vn, true, rk, 200.0, 100.0, std::nullopt, false, opt);
    if (!isUprightBox(screenBox(stn, vn, vp))) return false;
    if (std::hypot(boxMid(screenBox(stn, vn, vp))[0] - 400.0, boxMid(screenBox(stn, vn, vp))[1] - 300.0) >= 0.05) return false;

    // Picking Crop turns a rotated view upright about view's centre.
    Crop::ViewState vr{1.0, {100.0, 50.0}, 30.0, false};
    Crop::State str; str.hasRect = true; str.rect = {0.0, 0.0, 200.0, 100.0};
    Crop::syncView(str, vr, true, true, false);
    return vr.rotation == 0.0 && nearPt(vr.center, {100.0, 50.0});
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_mode/tests.rs pivoting_keeps_the_point_on_screen,
// crop_mode.rs kept_inside / keep_inside, degenerate_input_never_panics)
static bool testCropModeKeepInsidePivotAndGuards() {
    // Pivoting keeps point on screen for normal and flipped views.
    for (bool flip : {false, true}) {
        const std::pair<double, double> pairs[] = {{0.0, 30.0}, {45.0, -90.0}, {170.0, -170.0}};
        for (auto [from, to] : pairs) {
            const std::array<double, 2> c0 = {100.0, 50.0}, pt = {70.0, 20.0}, vp = {400.0, 300.0};
            const Crop::ViewState a{2.0, c0, from, flip};
            const auto n = Crop::pivotCenter(c0, pt, from, to, flip);
            const Crop::ViewState b{2.0, n, to, flip};
            const auto sp = Crop::viewToScreen(a, vp, pt), sq = Crop::viewToScreen(b, vp, pt);
            if (std::hypot(sp[0] - sq[0], sp[1] - sq[1]) >= 0.01) return false;
        }
    }
    // keptInside keeps full-canvas frame inside turned image by shrinking proportionally, and turning back restores it.
    const std::array<double, 4> full = {0.0, 0.0, 200.0, 100.0};
    const auto k45 = Crop::keptInside(full, 45.0, 200.0, 100.0);
    if (!k45) return false;
    const auto tb = Crop::turnedBounds(*k45, 45.0);
    if (tb[0] < -1e-4 || tb[1] < -1e-4 || tb[2] > 200.0 + 1e-4 || tb[3] > 100.0 + 1e-4) return false;
    if (!nearVal(((*k45)[2] - (*k45)[0]) / ((*k45)[3] - (*k45)[1]), 2.0, 1e-6)) return false;

    // Ctrl bypasses keepInside during TurnImage.
    const std::array<double, 2> vp = {400.0, 300.0};
    Crop::ViewState v{1.0, {100.0, 50.0}, 0.0, false};
    Crop::State st; st.hasRect = true; st.rect = full; st.defaultFrame = false;
    const Crop::ModeOptions opt{false, true, false};
    screenDragMode(st, v, vp, {{550.0, 300.0}, {500.0, 350.0}}, {false, false, true}, opt);
    if (!nearRect(st.rect, full)) return false;

    // NaN/Inf guards on pivotCenter & liveResize.
    const double nan = std::numeric_limits<double>::quiet_NaN();
    if (!nearPt(Crop::pivotCenter({1.0, 2.0}, {nan, 0.0}, 0.0, 90.0, false), {1.0, 2.0})) return false;
    if (!nearPt(Crop::pivotCenter({1.0, 2.0}, {0.0, 0.0}, nan, 90.0, true), {1.0, 2.0})) return false;
    return !Crop::resizedFrame({{nan, 0.0, 10.0, 10.0}, 0.0, 1, -1, {0.0, 0.0}, {5.0, 5.0}, std::nullopt, false}).has_value();
}

// ---------- Crop overlay & shield tests (after PhotoCraft crop_overlay.rs & crop_shield.rs) ----------

// after PhotoCraft (crates/ui-egui/src/tools/crop_overlay.rs every_guide_stays_in_the_unit_square,
// degenerate_frames_have_no_guides)
static bool testCropOverlayBoundsAndDegenerate() {
    const Crop::OverlayKind all[] = {
        Crop::OverlayKind::Thirds, Crop::OverlayKind::Grid, Crop::OverlayKind::Diagonal,
        Crop::OverlayKind::Triangle, Crop::OverlayKind::GoldenRatio, Crop::OverlayKind::GoldenSpiral
    };
    const std::pair<float, float> sizes[] = {
        {1.0f, 1.0f}, {300.0f, 200.0f}, {200.0f, 300.0f}, {5000.0f, 3.0f}, {3.0f, 5000.0f}, {1e7f, 1e7f}, {1e30f, 2.0f}
    };
    for (auto kind : all) {
        for (uint8_t o = 0; o < 8; ++o) {
            for (auto [w, h] : sizes) {
                const auto g = Crop::guides(kind, o, w, h);
                if (g.empty()) return false;
                for (const auto& poly : g) {
                    if (poly.size() < 2) return false;
                    for (const auto& p : poly) {
                        if (!std::isfinite(p[0]) || !std::isfinite(p[1]) ||
                            p[0] < -1e-5f || p[0] > 1.0f + 1e-5f || p[1] < -1e-5f || p[1] > 1.0f + 1e-5f)
                            return false;
                    }
                }
            }
        }
        const float nan = std::numeric_limits<float>::quiet_NaN();
        const float inf = std::numeric_limits<float>::infinity();
        const std::pair<float, float> bad[] = {{0.0f, 10.0f}, {10.0f, 0.0f}, {nan, 10.0f}, {inf, 10.0f}, {-5.0f, -5.0f}, {0.5f, 100.0f}};
        for (auto [w, h] : bad) {
            if (!Crop::guides(kind, 0, w, h).empty()) return false;
        }
    }
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_overlay.rs thirds_and_golden_ratio_positions,
// grid_spacing_is_bounded, diagonals_run_at_45_degrees_on_screen)
static bool testCropOverlayThirdsGridDiagonal() {
    auto vertXs = [](const std::vector<Crop::Polyline>& g) {
        std::vector<float> xs;
        for (const auto& l : g) if (l[0][1] == 0.0f && l[1][1] == 1.0f) xs.push_back(l[0][0]);
        return xs;
    };
    const auto t = vertXs(Crop::guides(Crop::OverlayKind::Thirds, 0, 300.0f, 200.0f));
    if (t.size() != 2 || std::fabs(t[0] - 1.0f / 3.0f) >= 1e-6f || std::fabs(t[1] - 2.0f / 3.0f) >= 1e-6f) return false;
    const auto gr = Crop::guides(Crop::OverlayKind::GoldenRatio, 0, 300.0f, 200.0f);
    const auto gxs = vertXs(gr);
    if (gr.size() != 4 || gxs.size() != 2 || std::fabs(gxs[0] - 0.381966f) >= 1e-5f || std::fabs(gxs[1] - 0.618034f) >= 1e-5f) return false;

    const std::pair<float, float> gSizes[] = {{10.0f, 10.0f}, {64.0f, 64.0f}, {640.0f, 320.0f}, {1e6f, 1e6f}};
    for (auto [w, h] : gSizes) {
        const auto g = Crop::guides(Crop::OverlayKind::Grid, 0, w, h);
        size_t v = 0;
        for (const auto& l : g) if (l[0][0] == l[1][0]) ++v;
        const size_t hz = g.size() - v;
        if (v < 1 || v >= Crop::GRID_MAX || hz < 1 || hz >= Crop::GRID_MAX) return false;
    }
    const auto g640 = Crop::guides(Crop::OverlayKind::Grid, 0, 640.0f, 320.0f);
    size_t v640 = 0, h640 = 0;
    for (const auto& l : g640) { if (l[0][0] == l[1][0]) ++v640; if (l[0][1] == l[1][1]) ++h640; }
    if (v640 != 19 || h640 != 9) return false;

    for (const auto& l : Crop::guides(Crop::OverlayKind::Diagonal, 0, 300.0f, 200.0f)) {
        const float dx = (l[1][0] - l[0][0]) * 300.0f, dy = (l[1][1] - l[0][1]) * 200.0f;
        if (std::fabs(std::fabs(dx) - std::fabs(dy)) >= 1e-3f || std::fabs(std::fabs(dx) - 200.0f) >= 1e-3f) return false;
    }
    const auto sq = Crop::guides(Crop::OverlayKind::Diagonal, 0, 100.0f, 100.0f);
    return sq[0][0] == std::array<float, 2>{0.0f, 0.0f} && sq[0][1] == std::array<float, 2>{1.0f, 1.0f};
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_overlay.rs triangle_perpendiculars_meet_the_diagonal_at_right_angles,
// golden_spiral_orientations_mirror_it_into_each_corner)
static bool testCropOverlayTriangleAndGoldenSpiral() {
    const float w = 300.0f, h = 200.0f;
    const auto g = Crop::guides(Crop::OverlayKind::Triangle, 0, w, h);
    if (g.size() != 3) return false;
    for (size_t i = 1; i < g.size(); ++i) {
        const float dx = (g[i][1][0] - g[i][0][0]) * w, dy = (g[i][1][1] - g[i][0][1]) * h;
        if (std::fabs(dx * w + dy * h) >= 1e-2f) return false;
        if (std::fabs(g[i][1][0] - g[i][1][1]) >= 1e-6f) return false;
    }
    const auto m = Crop::guides(Crop::OverlayKind::Triangle, 1, w, h);
    if (m[0][0] != std::array<float, 2>{1.0f, 0.0f} || m[0][1] != std::array<float, 2>{0.0f, 1.0f}) return false;
    if (Crop::guides(Crop::OverlayKind::Triangle, 2, w, h) != g) return false;

    const auto base = Crop::guides(Crop::OverlayKind::GoldenSpiral, 0, w, h);
    if (base.size() != 1 || base[0].size() <= 40) return false;
    if (base[0].front() != std::array<float, 2>{0.0f, 1.0f}) return false;
    const auto end = base[0].back();
    if (std::fabs(end[0] - 0.7236f) >= 0.02f || std::fabs(end[1] - 0.7236f) >= 0.02f) return false;
    for (uint8_t o = 1; o < 4; ++o) {
        const auto go = Crop::guides(Crop::OverlayKind::GoldenSpiral, o, w, h);
        for (size_t i = 0; i < base[0].size(); ++i) {
            const float ex = (o & 1) ? 1.0f - base[0][i][0] : base[0][i][0];
            const float ey = (o & 2) ? 1.0f - base[0][i][1] : base[0][i][1];
            if (std::fabs(ex - go[0][i][0]) >= 1e-6f || std::fabs(ey - go[0][i][1]) >= 1e-6f) return false;
        }
    }
    return Crop::guides(Crop::OverlayKind::GoldenSpiral, 4, w, h) == base;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_overlay.rs cycling_overlays_and_orientations,
// visibility_modes, the_overlay_shows_by_mode_and_gesture, turn_grid, frame_look)
static bool testCropOverlayCyclingShowAndTurnGrid() {
    Crop::OverlayKind k = Crop::OverlayKind::Thirds;
    uint8_t o = 0;
    for (int i = 0; i < 6; ++i) Crop::cycleOverlay(k, o);
    if (k != Crop::OverlayKind::Thirds || o != 0) return false;
    Crop::cycleOverlayOrientation(k, o);
    if (o != 0) return false;
    k = Crop::OverlayKind::GoldenSpiral;
    const uint8_t want[] = {1, 2, 3, 0, 1};
    for (uint8_t w : want) { Crop::cycleOverlayOrientation(k, o); if (o != w) return false; }
    Crop::cycleOverlay(k, o);
    if (k != Crop::OverlayKind::Thirds || o != 0) return false;
    o = 200; Crop::cycleOverlayOrientation(Crop::OverlayKind::Triangle, o);
    if (o >= 2) return false;
    if (!Crop::overlayShows(Crop::OverlayShow::Auto, true) || Crop::overlayShows(Crop::OverlayShow::Auto, false)) return false;
    if (!Crop::overlayShows(Crop::OverlayShow::Always, false) || Crop::overlayShows(Crop::OverlayShow::Never, true)) return false;
    if (Crop::overlayFromId("goldenSpiral") != Crop::OverlayKind::GoldenSpiral || Crop::overlayFromId("spiral").has_value()) return false;

    // Untouched frame hides overlay even in Always mode (#10930), TurnImage shows 48px turn grid (#10931).
    Crop::State st;
    st.hasRect = true; st.rect = {0.0, 0.0, 300.0, 200.0}; st.defaultFrame = true;
    const std::array<std::array<float, 2>, 4> q = {{{0.0f, 0.0f}, {300.0f, 0.0f}, {300.0f, 200.0f}, {0.0f, 200.0f}}};
    if (Crop::frameLook(st, false) != Crop::FrameLook::Untouched) return false;
    if (Crop::frameLook(st, true) != Crop::FrameLook::Classic) return false;
    if (!Crop::currentGuidesForFrame(st, true, false, Crop::OverlayKind::Triangle, 0, Crop::OverlayShow::Always, false, q, {0, 0}, {300, 200}).empty())
        return false;
    st.defaultFrame = false;
    if (Crop::frameLook(st, false) != Crop::FrameLook::Started) return false;
    if (Crop::currentGuidesForFrame(st, true, false, Crop::OverlayKind::Triangle, 0, Crop::OverlayShow::Always, false, q, {0, 0}, {300, 200}).size() != 3)
        return false;
    st.drag.kind = Crop::DragKind::TurnImage;
    const auto tg = Crop::currentGuidesForFrame(st, true, false, Crop::OverlayKind::Thirds, 0, Crop::OverlayShow::Always, false, q, {0, 0}, {300, 200});
    // 300px wide at 48px spacing centred -> 7 vertical lines (-144,-96,-48,0,48,96,144), 200px tall -> 5 horizontal (-96,-48,0,48,96) = 12 lines.
    return tg.size() == 12;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_shield.rs tests)
static bool testCropShieldFillOpacityColorAndStartedRules() {
    const std::array<uint8_t, 3> canvas = {40, 40, 40};
    Crop::ShieldOptions s;
    if (!s.showCroppedArea || !s.enabled || !s.autoAdjust || s.color != Crop::ShieldColorKind::MatchCanvas || s.opacity != 75.0f) return false;
    const auto still = Crop::shieldFill(s, canvas, false);
    const auto drag = Crop::shieldFill(s, canvas, true);
    if (!still || *still != Crop::Rgba8{40, 40, 40, 191}) return false;
    if (!drag || drag->a != 96) return false;
    s.autoAdjust = false;
    if (Crop::shieldFill(s, canvas, true) != still) return false;

    // Disabled or 0% draws nothing.
    Crop::ShieldOptions dis; dis.enabled = false;
    if (Crop::shieldFill(dis, canvas, false).has_value()) return false;
    Crop::ShieldOptions zero; zero.opacity = 0.0f;
    if (Crop::shieldFill(zero, canvas, false).has_value()) return false;

    // Custom color & Match Canvas.
    Crop::ShieldOptions cust; cust.color = Crop::ShieldColorKind::Custom; cust.customColor = {200, 10, 30}; cust.opacity = 100.0f;
    if (Crop::shieldFill(cust, canvas, false) != Crop::Rgba8{200, 10, 30, 255}) return false;

    // Hidden cropped area is opaque canvas regardless of enabled/custom/opacity.
    for (bool en : {true, false}) {
        Crop::ShieldOptions hid = cust; hid.showCroppedArea = false; hid.enabled = en; hid.opacity = 10.0f;
        if (Crop::shieldFill(hid, canvas, false) != Crop::Rgba8{40, 40, 40, 255}) return false;
        if (Crop::shieldFill(hid, canvas, true) != Crop::Rgba8{40, 40, 40, 255}) return false;
    }

    // Stray opacities are clamped or defaulted.
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    const std::pair<float, float> ops[] = {{nan, 0.75f}, {inf, 0.75f}, {-inf, 0.75f}, {-20.0f, 0.0f}, {250.0f, 1.0f}, {40.0f, 0.4f}};
    for (auto [o, want] : ops) {
        Crop::ShieldOptions so; so.opacity = o;
        if (std::fabs(so.opacityFraction() - want) >= 1e-6f) return false;
    }

    // Untouched default frame shows no shield unless Show Cropped Area is off (#10930).
    Crop::State st; st.hasRect = true; st.rect = {0, 0, 200, 100}; st.defaultFrame = true;
    Crop::ShieldOptions def;
    if (Crop::currentShield(st, def, true, canvas).has_value()) return false;
    def.showCroppedArea = false;
    if (Crop::currentShield(st, def, true, canvas) != Crop::Rgba8{40, 40, 40, 255}) return false;
    if (!Crop::hidesOutside(st, def, true)) return false;
    def.classicMode = true;
    if (Crop::hidesOutside(st, def, true)) return false;

    // Hex parsing.
    Crop::ShieldOptions hx;
    if (!Crop::setShieldCustomColorHex(hx, "#ff8000")) return false;
    if (hx.color != Crop::ShieldColorKind::Custom || hx.customColor != std::array<uint8_t, 3>{255, 128, 0}) return false;
    return !Crop::setShieldCustomColorHex(hx, "nope");
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_size.rs tests)
static bool testCropSizeParsingUnitsAndNormalization() {
    auto checkParse = [](const char* s, double wantV, Crop::LengthUnit wantU) {
        const auto p = Crop::parseLength(s, Crop::LengthUnit::Pixels);
        return p && std::fabs(p->first - wantV) < 1e-6 && p->second == wantU;
    };
    if (!checkParse("4 in", 4.0, Crop::LengthUnit::Inches)) return false;
    if (!checkParse("4in", 4.0, Crop::LengthUnit::Inches)) return false;
    if (!checkParse("10 cm", 10.0, Crop::LengthUnit::Centimeters)) return false;
    if (!checkParse("25 MM", 25.0, Crop::LengthUnit::Millimeters)) return false;
    if (!checkParse("8,5 in", 8.5, Crop::LengthUnit::Inches)) return false;
    if (!checkParse("3 pc", 3.0, Crop::LengthUnit::Picas)) return false;
    if (!checkParse("72 pt", 72.0, Crop::LengthUnit::Points)) return false;
    if (!checkParse("640", 640.0, Crop::LengthUnit::Pixels)) return false;
    if (Crop::parseLength("").has_value() || Crop::parseLength("0 in").has_value() ||
        Crop::parseLength("-5 px").has_value() || Crop::parseLength("50 %").has_value() ||
        Crop::parseLength("5 foo").has_value()) {
        return false;
    }

    // PostScript 72 pt/in vs Traditional 72.27 pt/in.
    if (std::fabs(Crop::unitToPx(72.0, Crop::LengthUnit::Points, 300.0, 72.0) - 300.0) >= 1e-6) return false;
    if (std::fabs(Crop::unitToPx(72.27, Crop::LengthUnit::Points, 300.0, 72.27) - 300.0) >= 1e-6) return false;
    if (std::fabs(Crop::unitToPx(6.0, Crop::LengthUnit::Picas, 300.0, 72.0) - 300.0) >= 1e-6) return false;
    if (std::fabs(Crop::unitToPx(2.54, Crop::LengthUnit::Centimeters, 300.0) - 300.0) >= 1e-6) return false;
    if (std::fabs(Crop::unitToPx(25.4, Crop::LengthUnit::Millimeters, 300.0) - 300.0) >= 1e-6) return false;

    // Normalization & 0.001 rounding guard (bare number inherits previous field's unit, or px when empty).
    if (Crop::normalizeLength("  4in ", "2 in") != "4 in") return false;
    if (Crop::normalizeLength("800", "4 in") != "800 in") return false;
    if (Crop::normalizeLength("800", "") != "800 px") return false;
    if (Crop::normalizeLength("", "4 in") != "") return false;
    if (Crop::normalizeLength("nope", "4 in") != "4 in") return false;
    if (Crop::normalizeLength("0.0001 px", "4 in") != "4 in") return false;
    if (Crop::normalizeResolution("300.00", "72") != "300") return false;
    if (Crop::normalizeResolution("bad", "72") != "72") return false;

    // Perspective Crop clamping limits (1..300000 px, 1..29999.999 ppi).
    const auto clHi = Crop::clampLength("500000 px", "100 px", 72.0);
    if (clHi.first != "300000 px" || !clHi.second.has_value()) return false;
    const auto clLo = Crop::clampLength("0.2 px", "100 px", 72.0);
    if (clLo.first != "1 px" || !clLo.second.has_value()) return false;
    const auto clOk = Crop::clampLength("1000 px", "100 px", 72.0);
    if (clOk.first != "1000 px" || clOk.second.has_value()) return false;
    const auto crHi = Crop::clampResolution("50000", "72", false);
    if (crHi.first != "29999.999" || !crHi.second.has_value()) return false;
    const auto crLo = Crop::clampResolution("0.5", "72", false);
    if (crLo.first != "1" || !crLo.second.has_value()) return false;
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_size.rs target/front_image/clear/swap/custom_ratio_fields)
static bool testCropSizeTargetFrontImageClearSwapAndCustomRatio() {
    Crop::SizeOptions o;
    o.ratio = "whr"; o.width = "4 in"; o.height = "5 in"; o.resolution = "300"; o.resolutionUnit = "px/in";
    const auto tgt = Crop::sizeTarget(o, 72.0);
    if (!tgt || std::fabs(tgt->widthPx - 1200.0) > 1e-6 || std::fabs(tgt->heightPx - 1500.0) > 1e-6 ||
        !tgt->resolutionPpi || std::fabs(*tgt->resolutionPpi - 300.0) > 1e-6) {
        return false;
    }
    const auto sr = Crop::sizeRatio(o, 72.0);
    if (!sr || std::fabs(*sr - 0.8) > 1e-6) return false;

    // px/cm conversion preserves physical PPI.
    Crop::convertResolutionUnit(o, "px/cm");
    if (o.resolutionUnit != "px/cm") return false;
    const auto rp = Crop::resolutionPpi(o);
    if (!rp || std::fabs(*rp - 300.0) > 0.2) return false;

    // Front Image fills px dimensions and keeps current resolution unit.
    Crop::SizeOptions fi;
    fi.resolutionUnit = "px/cm";
    Crop::frontImageSize(fi, 800, 600, 254.0);
    if (fi.ratio != "whr" || fi.width != "800 px" || fi.height != "600 px" || fi.resolution != "100") return false;

    // Swap swaps W & H in whr and ratio in ratio mode.
    if (!Crop::swapSize(fi) || fi.width != "600 px" || fi.height != "800 px") return false;
    Crop::clearSize(fi);
    if (fi.ratio != "whr" || !fi.width.empty() || !fi.height.empty() || !fi.resolution.empty()) return false;

    // Custom ratio 3-decimal precision (#10885) & partial entry preservation.
    Crop::SizeOptions ro;
    Crop::setCustomRatioFields(ro, 1.414f, 1.0f);
    if (ro.ratio != "1.414:1") return false;
    if (!Crop::swapSize(ro) || ro.ratio != "1:1.414") return false;
    Crop::setCustomRatioFields(ro, 5.0f, 0.0f);
    if (!ro.ratio.empty()) return false;
    const auto partial = Crop::customRatioFields(ro, 200.0, 100.0);
    if (partial.first != 5.0f || partial.second != 0.0f) return false;
    Crop::clearRatio(ro);
    if (!ro.ratio.empty() || ro.customRatioW != 0.0f || ro.customRatioH != 0.0f) return false;
    return Crop::builtinSizePresets().size() == 8;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_presets.rs & crop_options_labels_tests.rs)
static bool testCropPresetsSavableMatchesLabelsAndSelection() {
    Crop::SizeOptions sameU;
    sameU.ratio = "whr"; sameU.width = "4 in"; sameU.height = "5 in"; sameU.resolution = "300";
    const auto s1 = Crop::savablePreset(sameU);
    if (!s1 || s1->second != "4 x 5 in 300 ppi") return false;

    Crop::SizeOptions mixedU;
    mixedU.ratio = "whr"; mixedU.width = "4 in"; mixedU.height = "10 cm"; mixedU.resolution = "300"; mixedU.resolutionUnit = "px/cm";
    const auto s2 = Crop::savablePreset(mixedU);
    if (!s2 || s2->second != "4 in x 10 cm 300 px/cm") return false;

    Crop::SizeOptions noRes;
    noRes.ratio = "whr"; noRes.width = "1920 px"; noRes.height = "1080 px";
    const auto s3 = Crop::savablePreset(noRes);
    if (!s3 || s3->second != "1920 x 1080 px") return false;

    Crop::SizeOptions ratioP; ratioP.ratio = "2:3";
    const auto s4 = Crop::savablePreset(ratioP);
    if (!s4 || s4->second != "2 : 3") return false;

    Crop::SizeOptions emptyP;
    if (Crop::savablePreset(emptyP).has_value()) return false;
    Crop::SizeOptions origP; origP.ratio = "original";
    if (Crop::savablePreset(origP).has_value()) return false;
    Crop::SizeOptions oneSide; oneSide.ratio = "whr"; oneSide.width = "4 in";
    if (Crop::savablePreset(oneSide).has_value()) return false;

    std::vector<Crop::SavedPreset> users;
    Crop::SavedPreset mine = s1->first; mine.name = "My Portrait";
    users.push_back(mine);
    if (!Crop::presetMatches(sameU, mine)) return false;
    if (Crop::presetButtonLabel(sameU, users, false) != "My Portrait") return false;
    if (Crop::presetButtonLabel(emptyP, users, true) != "Selection") return false;
    if (Crop::presetButtonLabel(emptyP, users, false) != "Ratio") return false;
    if (Crop::presetButtonLabel(ratioP, users, true) != "2 : 3 (4 : 6)") return false;

    if (Crop::validatePresetName("   ").has_value()) return false;
    if (Crop::validatePresetName("  Wide  ") != std::optional<std::string>("Wide")) return false;
    if (Crop::validatePresetName(std::string(256, 'a')).has_value()) return false;

    if (std::string(Crop::fillLabel(true)) != "Background (default)") return false;
    if (std::string(Crop::fillLabel(false)) != "Transparent (default)") return false;
    Crop::State st;
    const std::array<int, 4> sel = {10, 20, 110, 80};
    Crop::ensureDefaultFrame(st, true, 0, 1, 200, 100, true, sel, std::nullopt, false);
    if (!Crop::showsSelectionEntry(st)) return false;
    st.defaultFrame = false;
    if (Crop::showsSelectionEntry(st)) return false;
    Crop::State plain;
    Crop::ensureDefaultFrame(plain, true, 0, 1, 200, 100, false, {0, 0, 0, 0}, std::nullopt, false);
    if (Crop::showsSelectionEntry(plain)) return false;
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_straighten.rs frame_angle / fitted / angle_readout)
static bool testCropStraightenAngleFittedAndReadout() {
    const auto a1 = Crop::straightenFrameAngle({0.0, 0.0}, {100.0, 10.0}, 1.0);
    if (!a1 || std::fabs(*a1 - std::atan2(10.0, 100.0) * 57.29577951308232) > 1e-6) return false;
    const auto a1Rev = Crop::straightenFrameAngle({100.0, 10.0}, {0.0, 0.0}, 1.0);
    if (!a1Rev || std::fabs(*a1Rev - *a1) > 1e-6) return false;
    const auto wall = Crop::straightenFrameAngle({0.0, 0.0}, {5.0, 100.0}, 1.0);
    if (!wall || std::fabs(*wall + std::atan2(5.0, 100.0) * 57.29577951308232) > 1e-6) return false;
    if (Crop::straightenFrameAngle({0.0, 0.0}, {50.0, 0.0}, 1.0) != std::optional<double>(0.0)) return false;
    if (Crop::straightenFrameAngle({0.0, 0.0}, {0.0, 50.0}, 1.0) != std::optional<double>(0.0)) return false;
    if (Crop::straightenFrameAngle({0.0, 0.0}, {1.0, 0.0}, 3.0).has_value()) return false;
    if (Crop::straightenFrameAngle({0.0, std::numeric_limits<double>::quiet_NaN()}, {10.0, 0.0}, 1.0).has_value()) return false;

    const auto fit = Crop::straightenFitted(200.0, 100.0, 200.0, 100.0, 15.0);
    if (!fit) return false;
    const double fw = (*fit)[2] - (*fit)[0], fh = (*fit)[3] - (*fit)[1];
    if (std::fabs(fw / fh - 2.0) > 1e-6) return false;
    if (std::fabs((*fit)[0] + (*fit)[2] - 200.0) > 1e-6 || std::fabs((*fit)[1] + (*fit)[3] - 100.0) > 1e-6) return false;
    const auto qs = Crop::corners(*fit, 15.0);
    for (const auto& q : qs) {
        if (q[0] < -1e-6 || q[0] > 200.0 + 1e-6 || q[1] < -1e-6 || q[1] > 100.0 + 1e-6) return false;
    }

    if (Crop::angleReadout(-0.03) != "0.0\xC2\xB0") return false;
    if (Crop::angleReadout(-179.97) != "180.0\xC2\xB0") return false;
    if (Crop::angleReadout(12.34) != "12.3\xC2\xB0") return false;
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_straighten.rs apply / mode / undo)
static bool testCropStraightenApplyModesAndUndo() {
    Crop::State st;
    st.hasRect = true; st.rect = {20.0, 10.0, 180.0, 90.0}; st.defaultFrame = true;
    Crop::ViewState view{1.0, {100.0, 50.0}, 0.0, false};
    Crop::StraightenState ss;
    if (Crop::straightenMode(true, st, ss)) return false;
    ss.toggle();
    if (!Crop::straightenMode(true, st, ss)) return false;

    if (!Crop::straightenApply(st, view, true, 200.0, 100.0, {0.0, 50.0}, {200.0, 70.0}, 1.0, true, false)) return false;
    if (st.defaultFrame || !st.editing || st.undo.size() != 1) return false;
    if (std::fabs(st.angle) < 1.0 || std::fabs(view.rotation + st.angle) > 1e-6) return false;
    for (const auto& q : Crop::corners(st.rect, st.angle)) {
        if (q[0] < -1e-6 || q[0] > 200.0 + 1e-6 || q[1] < -1e-6 || q[1] > 100.0 + 1e-6) return false;
    }

    const auto beforeRect = st.rect;
    if (!Crop::straightenApply(st, view, true, 200.0, 100.0, {0.0, 50.0}, {200.0, 30.0}, 1.0, false, true)) return false;
    if (st.rect != beforeRect || std::fabs(view.rotation) > 1e-6 || st.undo.size() != 2) return false;
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_task_bar.rs eligible)
static bool testCropTaskBarEligibility() {
    Crop::State st;
    if (Crop::taskBarEligible(true, true, false, true, st)) return false;
    st.hasRect = true; st.rect = {0, 0, 200, 100};
    if (!Crop::taskBarEligible(true, true, false, true, st)) return false;
    if (Crop::taskBarEligible(false, true, false, true, st)) return false;
    if (Crop::taskBarEligible(true, false, false, true, st)) return false;
    if (Crop::taskBarEligible(true, true, true, true, st)) return false;
    if (Crop::taskBarEligible(true, true, false, false, st)) return false;
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/perspective_crop_ui.rs tests)
static bool testPCropBoxCornerOrderPerspectiveSizeAndStaleDoc() {
    PCrop::State st;
    const Crop::Modifiers none{};
    // Straight drags (no width or no height) leave no quad, while a plain click places a corner.
    for (auto [x1, y1] : std::array<std::pair<double, double>, 2>{{{10.0, 60.0}, {90.0, 10.0}}}) {
        PCrop::pointerDown(st, true, 1, 1.0, {10.0, 10.0}, none, false);
        PCrop::pointerMove(st, true, 1, {x1, y1}, none);
        PCrop::pointerUp(st, true, 1, 1.0, {x1, y1}, none);
        if (st.hasQuad || !st.clicks.empty()) return false;
    }
    PCrop::pointerDown(st, true, 1, 1.0, {30.0, 30.0}, none, false);
    PCrop::pointerUp(st, true, 1, 1.0, {30.0, 30.0}, none);
    if (st.hasQuad || st.clicks.size() != 1 || st.clicks[0] != std::array<double, 2>{30.0, 30.0}) return false;
    PCrop::cancel(st);

    // Drag a box, move a corner, check free size = (120, 92) (longest edges when camera fails).
    PCrop::pointerDown(st, true, 1, 1.0, {20.0, 10.0}, none, false);
    PCrop::pointerMove(st, true, 1, {120.0, 90.0}, none);
    PCrop::pointerUp(st, true, 1, 1.0, {120.0, 90.0}, none);
    const PCrop::Quad box = {{{20.0, 10.0}, {120.0, 10.0}, {120.0, 90.0}, {20.0, 90.0}}};
    if (!st.hasQuad || st.quad != box) return false;
    PCrop::pointerDown(st, true, 1, 1.0, {121.0, 89.0}, none, false);
    PCrop::pointerUp(st, true, 1, 1.0, {141.0, 99.0}, none);
    if (st.quad[2] != std::array<double, 2>{140.0, 100.0}) return false;
    const auto sz1 = PCrop::outSize(st.quad, {100.0, 75.0}, std::nullopt, std::nullopt);
    if (!sz1 || sz1->first != 120 || sz1->second != 92) return false;

    // Four clicks in any order -> clockwise starting TL.
    const PCrop::Quad ord = PCrop::ordered({{{10.0, 90.0}, {100.0, 5.0}, {0.0, 0.0}, {90.0, 100.0}}});
    const PCrop::Quad wantOrd = {{{0.0, 0.0}, {100.0, 5.0}, {90.0, 100.0}, {10.0, 90.0}}};
    if (ord != wantOrd) return false;

    // Perspective size estimation (#11798): 800x500 doc -> ~731 x 588.
    const PCrop::Quad perspQ = {{{100.0, 50.0}, {700.0, 80.0}, {760.0, 450.0}, {40.0, 420.0}}};
    const auto sz2 = PCrop::outSize(perspQ, {400.0, 250.0}, std::nullopt, std::nullopt);
    if (!sz2 || std::abs((int)sz2->first - 731) > 1 || std::abs((int)sz2->second - 588) > 1) return false;

    // Switching documents drops the pending quad (#1918), same doc keeps it.
    if (PCrop::cancelStale(st, 1) || !st.hasQuad) return false;
    if (!PCrop::cancelStale(st, 2) || st.hasQuad || !st.clicks.empty()) return false;

    // Swap W and H without setting WHR (#7059).
    Crop::SizeOptions so; so.width = "4 in"; so.height = "6 in";
    PCrop::swapFields(so);
    return so.width == "6 in" && so.height == "4 in" && so.ratio != "whr";
}

// after PhotoCraft (crates/ui-egui/src/tools/perspective_crop_bar_buttons_tests.rs)
static bool testPCropBarButtonsSessionVisibility() {
    PCrop::State st;
    if (PCrop::pending(st)) return false;
    st.hasQuad = true; st.quad = {{{20, 20}, {180, 20}, {180, 130}, {20, 130}}};
    if (!PCrop::pending(st)) return false;
    PCrop::cancel(st);
    if (PCrop::pending(st)) return false;
    st.clicks = {{20.0, 20.0}, {180.0, 25.0}};
    if (!PCrop::pending(st)) return false;
    PCrop::cancel(st);
    return !PCrop::pending(st);
}

// after PhotoCraft (crates/ui-egui/src/tools/perspective_crop_click_preview_tests.rs)
static bool testPCropClickPreviewGridAndZeroAreaDrag() {
    const std::array<double, 2> A = {30.0, 20.0}, B = {170.0, 25.0}, C = {160.0, 130.0}, D = {40.0, 120.0};
    const Crop::Modifiers none{};
    auto click = [&](PCrop::State& s, const std::array<double, 2>& p) {
        PCrop::pointerDown(s, true, 1, 1.0, p, none, false);
        PCrop::pointerUp(s, true, 1, 1.0, p, none);
    };
    auto hover = [&](PCrop::State& s, const std::array<double, 2>& p) {
        PCrop::pointerMove(s, true, 1, p, none);
    };

    PCrop::State st;
    hover(st, {100.0, 70.0});
    if (PCrop::clickPreview(st).has_value() || st.hasHover) return false;
    click(st, A);
    hover(st, {100.0, 70.0});
    if (PCrop::clickPreview(st).has_value()) return false;
    click(st, B);
    hover(st, {120.0, 100.0});
    if (PCrop::clickPreview(st) != std::optional<PCrop::Quad>(PCrop::Quad{{A, B, {120.0, 100.0}, {120.0, 100.0}}})) return false;
    hover(st, {90.0, 140.0});
    if (PCrop::clickPreview(st) != std::optional<PCrop::Quad>(PCrop::Quad{{A, B, {90.0, 140.0}, {90.0, 140.0}}})) return false;

    // Two-click grid meets at the pointer; three-click convex grid uses homography.
    const std::array<double, 2> h = {120.0, 100.0};
    const auto gl2 = PCrop::gridLines({A, B, h, h}, 4);
    if (gl2.size() != 6) return false;
    int meets = 0;
    for (const auto& seg : gl2) {
        if (std::hypot(seg[1][0] - h[0], seg[1][1] - h[1]) < 1e-9) ++meets;
    }
    if (meets != 3) return false;
    const auto H = PCrop::rectToQuad({0.0, 0.0, 1.0, 1.0}, {A, B, C, D});
    if (!H) return false;
    const auto midTop = PCrop::applyHomography(*H, 0.5, 0.0);
    const auto gl4 = PCrop::gridLines({A, B, C, D}, 2);
    bool hasMid = false;
    for (const auto& seg : gl4) {
        if (std::fabs(seg[0][0] - midTop[0]) < 1e-9 && std::fabs(seg[0][1] - midTop[1]) < 1e-9) hasMid = true;
    }
    if (!hasMid) return false;

    // Non-finite pointer drops preview; document switch drops clicks & preview.
    hover(st, {std::numeric_limits<double>::quiet_NaN(), 70.0});
    if (PCrop::clickPreview(st).has_value()) return false;
    hover(st, {100.0, 70.0});
    if (!PCrop::clickPreview(st).has_value()) return false;
    PCrop::cancelStale(st, 2);
    if (PCrop::clickPreview(st).has_value() || !st.clicks.empty()) return false;

    // 3 clicks + zero-area straight drag preserves the 3 clicked corners (#13065), 4th click finishes.
    auto clickDoc = [&](PCrop::State& s, int docId, const std::array<double, 2>& p) {
        PCrop::pointerDown(s, true, docId, 1.0, p, none, false);
        PCrop::pointerUp(s, true, docId, 1.0, p, none);
    };
    clickDoc(st, 2, A); clickDoc(st, 2, B); clickDoc(st, 2, C);
    PCrop::pointerMove(st, true, 2, {45.0, 110.0}, none);
    if (PCrop::clickPreview(st) != std::optional<PCrop::Quad>(PCrop::Quad{{A, B, C, {45.0, 110.0}}})) return false;
    PCrop::pointerDown(st, true, 2, 1.0, {60.0, 70.0}, none, false);
    PCrop::pointerMove(st, true, 2, {120.0, 70.0}, none);
    PCrop::pointerUp(st, true, 2, 1.0, {120.0, 70.0}, none);
    if (st.hasQuad || st.clicks.size() != 3) return false;
    clickDoc(st, 2, D);
    return st.hasQuad && st.clicks.empty() && st.quad == PCrop::Quad{{A, B, C, D}};
}

// after PhotoCraft (crates/ui-egui/src/tools/perspective_crop_deselect_tests.rs)
static bool testPCropDeselectOnFirstPress() {
    const Crop::Modifiers none{};
    // First drag requests deselect once; subsequent edits do not.
    PCrop::State st;
    const auto r1 = PCrop::pointerDown(st, true, 1, 1.0, {20.0, 20.0}, none, true, true);
    if (!r1.needDeselect) return false;
    PCrop::pointerMove(st, true, 1, {180.0, 130.0}, none);
    PCrop::pointerUp(st, true, 1, 1.0, {180.0, 130.0}, none);
    if (!st.hasQuad) return false;
    const auto r2 = PCrop::pointerDown(st, true, 1, 1.0, {20.0, 20.0}, none, true, true);
    if (r2.needDeselect) return false;

    // Selection made between corner clicks is kept (only the first press deselects).
    PCrop::State st2;
    const auto c1 = PCrop::pointerDown(st2, true, 1, 1.0, {20.0, 20.0}, none, true, true);
    PCrop::pointerUp(st2, true, 1, 1.0, {20.0, 20.0}, none);
    if (!c1.needDeselect) return false;
    const auto c2 = PCrop::pointerDown(st2, true, 1, 1.0, {180.0, 25.0}, none, true, true);
    PCrop::pointerUp(st2, true, 1, 1.0, {180.0, 25.0}, none);
    if (c2.needDeselect) return false;

    // Without a selection: never requests deselect.
    PCrop::State st3;
    const auto n1 = PCrop::pointerDown(st3, true, 1, 1.0, {20.0, 20.0}, none, false, true);
    if (n1.needDeselect) return false;

    // Refused deselect (e.g. job locks doc): starts no quad.
    PCrop::State st4;
    const auto lk = PCrop::pointerDown(st4, true, 1, 1.0, {20.0, 20.0}, none, true, false);
    PCrop::pointerMove(st4, true, 1, {180.0, 130.0}, none);
    PCrop::pointerUp(st4, true, 1, 1.0, {180.0, 130.0}, none);
    return !lk.needDeselect && !PCrop::pending(st4);
}

// after PhotoCraft (crates/ui-egui/src/tools/perspective_crop_fields_tests.rs)
static bool testPCropFieldsClampingAlertsFrontImageAndClear() {
    const std::string pxAlert = "A value between 1.000 Pixels and 300000.000 Pixels is required. Closest value inserted.";
    const std::string resAlert = "A number between 1.000 and 29999.999 is required. Closest value inserted.";
    const std::string invalid = "Invalid numeric entry. Restored last valid value.";

    if (Crop::clampLength("-5", "100 px", 72.0) != std::make_pair(std::string("1 px"), std::optional<std::string>(pxAlert))) return false;
    if (Crop::clampLength("0", "100 px", 72.0) != std::make_pair(std::string("1 px"), std::optional<std::string>(pxAlert))) return false;
    if (Crop::clampLength("999999", "100 px", 72.0) != std::make_pair(std::string("300000 px"), std::optional<std::string>(pxAlert))) return false;
    if (Crop::clampLength("1", "100 px", 72.0) != std::make_pair(std::string("1 px"), std::optional<std::string>{})) return false;
    if (Crop::clampLength("300000", "", 72.0) != std::make_pair(std::string("300000 px"), std::optional<std::string>{})) return false;
    if (Crop::clampLength("", "100 px", 72.0) != std::make_pair(std::string(""), std::optional<std::string>{})) return false;

    const auto inClamp = Crop::clampLength("9999 in", "100 px", 72.0);
    if (inClamp.first != "4166.667 in" ||
        inClamp.second != std::optional<std::string>("A value between 0.014 Inches and 4166.667 Inches is required. Closest value inserted.")) {
        return false;
    }
    if (Crop::clampLength("abc", "120 px", 72.0) != std::make_pair(std::string("120 px"), std::optional<std::string>(invalid))) return false;
    if (Crop::clampResolution("lots", "300", false) != std::make_pair(std::string("300"), std::optional<std::string>(invalid))) return false;
    if (Crop::clampResolution("0", "300", false) != std::make_pair(std::string("1"), std::optional<std::string>(resAlert))) return false;
    if (Crop::clampResolution("99999", "300", false) != std::make_pair(std::string("29999.999"), std::optional<std::string>(resAlert))) return false;
    if (Crop::clampResolution("20000", "300", false) != std::make_pair(std::string("20000"), std::optional<std::string>{})) return false;

    const auto cmClamp = Crop::clampResolution("99999", "100", true);
    if (cmClamp.first != "11811.023" ||
        cmClamp.second != std::optional<std::string>("A number between 0.394 and 11811.023 is required. Closest value inserted.")) {
        return false;
    }
    if (Crop::clampResolution("0", "100", true).first != "0.394") return false;
    if (Crop::clampResolution("11811.0232", "100", true) != std::make_pair(std::string("11811.023"), std::optional<std::string>{})) return false;
    if (Crop::fitResolution(29999.9995, false) != "29999.999") return false;
    if (Crop::fitResolution(118.110236, true) != "118.11") return false;

    // Front Image clamps 30000 ppi doc to 29999.999; Clear also resets resolution unit to px/in.
    Crop::SizeOptions o;
    PCrop::frontImage(o, 200, 150, 30000.0);
    if (o.width != "200 px" || o.height != "150 px" || o.resolution != "29999.999") return false;
    o.resolutionUnit = "px/cm";
    PCrop::clearFields(o);
    return o.width.empty() && o.height.empty() && o.resolution.empty() && o.resolutionUnit == "px/in";
}

// after PhotoCraft (crates/ui-egui/src/tools/perspective_crop_modifiers_tests.rs)
static bool testPCropModifiersShiftAltAndCornerDrag() {
    auto makeRect = [](double x0, double y0, double x1, double y1) -> PCrop::Quad {
        return {{{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}};
    };
    auto drag = [](PCrop::State& s, const std::array<double, 2>& a, const std::array<double, 2>& b, Crop::Modifiers m) {
        PCrop::pointerDown(s, true, 1, 1.0, a, m, false);
        PCrop::pointerMove(s, true, 1, {(a[0] + b[0]) * 0.5, (a[1] + b[1]) * 0.5}, m);
        PCrop::pointerMove(s, true, 1, b, m);
        PCrop::pointerUp(s, true, 1, 1.0, b, m);
    };
    const Crop::Modifiers sh{true, false, false}, al{false, true, false}, sa{true, true, false}, none{}, ct{false, false, true};

    // Shift square of shorter side (both forward and up-left).
    PCrop::State st;
    drag(st, {100.0, 100.0}, {522.0, 320.0}, sh);
    if (!st.hasQuad || st.quad != makeRect(100.0, 100.0, 320.0, 320.0)) return false;
    st.hasQuad = false;
    drag(st, {500.0, 400.0}, {450.0, 100.0}, sh);
    if (!st.hasQuad || st.quad != makeRect(450.0, 350.0, 500.0, 400.0)) return false;

    // Alt centred box & Shift+Alt centred square.
    st.hasQuad = false;
    drag(st, {400.0, 250.0}, {600.0, 350.0}, al);
    if (!st.hasQuad || st.quad != makeRect(200.0, 150.0, 600.0, 350.0)) return false;
    st.hasQuad = false;
    drag(st, {400.0, 250.0}, {600.0, 350.0}, sa);
    if (!st.hasQuad || st.quad != makeRect(300.0, 150.0, 500.0, 350.0)) return false;

    // Shift corner drag locks dominant axis.
    const PCrop::Quad base = makeRect(100.0, 100.0, 500.0, 400.0);
    st.hasQuad = true; st.quad = base;
    drag(st, {500.0, 400.0}, {600.0, 430.0}, sh);
    if (st.quad[2] != std::array<double, 2>{600.0, 400.0}) return false;
    st.quad = base;
    drag(st, {500.0, 400.0}, {520.0, 470.0}, sh);
    if (st.quad[2] != std::array<double, 2>{500.0, 470.0} || st.quad[0] != base[0] || st.quad[1] != base[1]) return false;

    // Alt corner drag keeps rectangle; dragging past opposite corner turns 180 deg (still convex!).
    st.quad = base;
    drag(st, {500.0, 400.0}, {740.0, 430.0}, al);
    if (st.quad != makeRect(100.0, 100.0, 740.0, 430.0)) return false;
    st.quad = base;
    drag(st, {500.0, 400.0}, {40.0, 60.0}, al);
    const PCrop::Quad turned180 = {{{100.0, 100.0}, {40.0, 100.0}, {40.0, 60.0}, {100.0, 60.0}}};
    if (st.quad != turned180 || !PCrop::convexQuad(st.quad)) return false;

    // Releasing Alt mid-drag puts neighbours back to press quad.
    st.quad = base;
    PCrop::pointerDown(st, true, 1, 1.0, {500.0, 400.0}, al, false);
    PCrop::pointerMove(st, true, 1, {740.0, 430.0}, al);
    if (st.quad != makeRect(100.0, 100.0, 740.0, 430.0)) return false;
    PCrop::pointerMove(st, true, 1, {700.0, 450.0}, none);
    if (st.quad != PCrop::Quad{{base[0], base[1], {700.0, 450.0}, base[3]}}) return false;
    PCrop::pointerUp(st, true, 1, 1.0, {700.0, 450.0}, none);

    // Alt on skewed quad moves corner alone; Ctrl keeps normal behaviour.
    const PCrop::Quad skewed = {{{100.0, 100.0}, {500.0, 130.0}, {480.0, 400.0}, {120.0, 380.0}}};
    st.quad = skewed;
    drag(st, skewed[2], {700.0, 450.0}, al);
    if (st.quad != PCrop::Quad{{skewed[0], skewed[1], {700.0, 450.0}, skewed[3]}}) return false;
    st.hasQuad = false;
    drag(st, {100.0, 100.0}, {522.0, 320.0}, ct);
    return st.hasQuad && st.quad == makeRect(100.0, 100.0, 522.0, 320.0);
}

// after PhotoCraft (crates/ui-egui/src/tools/perspective_crop_shield_tests.rs)
static bool testPCropShieldColorPiecesAndFollowDrag() {
    // Shield colour dims red (255, 0, 0) to ~(225, 16, 16).
    const double a = PCrop::SHIELD_RGBA.a / 255.0;
    const double r = 255.0 * (1.0 - a) + PCrop::SHIELD_RGBA.r * a;
    const double g = 0.0 * (1.0 - a) + PCrop::SHIELD_RGBA.g * a;
    const double b = 0.0 * (1.0 - a) + PCrop::SHIELD_RGBA.b * a;
    if (std::fabs(r - 225.0) > 4.0 || std::fabs(g - 16.0) > 4.0 || std::fabs(b - 16.0) > 4.0) return false;

    auto polyArea = [](const std::vector<std::array<double, 2>>& poly) {
        double s = 0.0;
        for (size_t i = 0; i < poly.size(); ++i) {
            const auto& p0 = poly[i];
            const auto& p1 = poly[(i + 1) % poly.size()];
            s += p0[0] * p1[1] - p1[0] * p0[1];
        }
        return std::fabs(s) * 0.5;
    };
    auto polyContains = [](const std::vector<std::array<double, 2>>& poly, const std::array<double, 2>& pt) {
        bool allPos = true, allNeg = true;
        for (size_t i = 0; i < poly.size(); ++i) {
            const auto& p0 = poly[i];
            const auto& p1 = poly[(i + 1) % poly.size()];
            const double cr = (p1[0] - p0[0]) * (pt[1] - p0[1]) - (p1[1] - p0[1]) * (pt[0] - p0[0]);
            if (cr <= 1e-9) allPos = false;
            if (cr >= -1e-9) allNeg = false;
        }
        return allPos || allNeg;
    };

    const PCrop::Quad canvas = {{{0.0, 0.0}, {200.0, 0.0}, {200.0, 150.0}, {0.0, 150.0}}};
    const std::vector<std::array<double, 2>> cVec(canvas.begin(), canvas.end());
    const PCrop::Quad cw = {{{30.0, 20.0}, {170.0, 30.0}, {160.0, 120.0}, {40.0, 110.0}}};
    const PCrop::Quad ccw = {{{40.0, 110.0}, {160.0, 120.0}, {170.0, 30.0}, {30.0, 20.0}}};
    for (const auto& q : {cw, ccw}) {
        const auto pieces = PCrop::shieldPieces(canvas, q);
        double cov = 0.0;
        for (const auto& pc : pieces) cov += polyArea(pc);
        const double qA = polyArea(std::vector<std::array<double, 2>>(q.begin(), q.end()));
        if (std::fabs(cov - (polyArea(cVec) - qA)) >= 1e-6) return false;
        for (const auto& pt : std::array<std::array<double, 2>, 3>{{{100.0, 70.0}, {50.0, 40.0}, {150.0, 100.0}}}) {
            for (const auto& pc : pieces) if (polyContains(pc, pt)) return false;
        }
        for (const auto& pt : std::array<std::array<double, 2>, 4>{{{5.0, 5.0}, {195.0, 145.0}, {100.0, 5.0}, {5.0, 75.0}}}) {
            int hits = 0;
            for (const auto& pc : pieces) if (polyContains(pc, pt)) ++hits;
            if (hits != 1) return false;
        }
    }

    // Quad extending past canvas dims only inside canvas; degenerate/NaN has no shield.
    const PCrop::Quad past = {{{100.0, 50.0}, {260.0, 50.0}, {260.0, 200.0}, {100.0, 170.0}}};
    const auto pastPieces = PCrop::shieldPieces(canvas, past);
    double pastCov = 0.0;
    for (const auto& pc : pastPieces) {
        pastCov += polyArea(pc);
        for (const auto& v : pc) if (v[0] < -1e-9 || v[0] > 200.0 + 1e-9 || v[1] < -1e-9 || v[1] > 150.0 + 1e-9) return false;
    }
    if (std::fabs(pastCov - (200.0 * 150.0 - 100.0 * 100.0)) >= 1e-6) return false;
    if (!PCrop::shieldPieces(canvas, {{{10.0, 10.0}, {10.0, 10.0}, {10.0, 10.0}, {10.0, 10.0}}}).empty()) return false;
    if (!PCrop::shieldPieces(canvas, {{{std::numeric_limits<double>::quiet_NaN(), 0.0}, {1.0, 0.0}, {1.0, 1.0}, {0.0, 1.0}}}).empty()) return false;

    // Active quad follows live New box drag, corner drag, move drag and clears on cancel.
    PCrop::State st;
    if (PCrop::activeQuad(st).has_value()) return false;
    PCrop::pointerDown(st, true, 1, 1.0, {20.0, 20.0}, {}, false);
    PCrop::pointerMove(st, true, 1, {180.0, 130.0}, {});
    if (!PCrop::activeQuad(st) || PCrop::shieldPieces(canvas, *PCrop::activeQuad(st)).size() != 4) return false;
    PCrop::pointerUp(st, true, 1, 1.0, {180.0, 130.0}, {});
    PCrop::cancel(st);
    return !PCrop::activeQuad(st).has_value();
}

int runCropSelfTests(int& totalOut) {
    struct Test { const char* name; bool (*run)(); };
    const Test tests[] = {
        {"Crop ratio fit keeps centre, angle and area", testCropFitRatioKeepsCentreAngleArea},
        {"Crop saved ratio fits selection or canvas and drops untouched", testCropSavedRatioFitsSelectionOrCanvas},
        {"Crop picking tool frames canvas or selection and draws inside default", testCropPickingToolFramesCanvasOrSelection},
        {"Crop Reset restores default frame with box Undo and output-size rules", testCropResetAndBoxUndo},
        {"Crop hit-test finds handles, tiny middle and turned axes", testCropHitTestingUprightAndTurned},
        {"Crop outside drag rotates about centre with 15-degree Shift snap", testCropOutsideRotationAndSnap},
        {"Crop turned resize moves along own axes and keeps opposite edge", testCropTurnedResizeAndMove},
        {"Crop Shift diagonal resize, Alt centre, handle flip and collapse revert", testCropResizeModifiersDiagonalAndFlip},
        {"Crop Space repositions the frame being drawn", testCropSpaceRepositionsDrawingFrame},
        {"Crop pending menu blocking, history guards and stale document cancel", testCropMenuBlockingHistoryGuardsAndStaleDoc},
        {"Crop cursors, flipped arrows, turn quadrant and double-click commit", testCropCursorsAndDoubleClickCommit},
        {"Crop arrow nudge, X orientation swap and WxH/Info readouts", testCropNudgeSwapAndReadouts},
        {"Crop extending fill (Background/Content-Aware/Transparent) and NaN guards", testCropExtendingFillAndDegenerateGuards},
        {"Crop default mode turns image while keeping box upright and put", testCropModeTurnImageKeepsBoxUpright},
        {"Crop default mode drag inside moves image and never recentres box", testCropModeMoveImageNeverRecentresBox},
        {"Crop turn angle readout is clockwise positive for image and frame", testCropModeTurnReadoutClockwisePositive},
        {"Crop Auto Center live resize keeps box centred and opposite edge fixed", testCropModeAutoCenterLiveResize},
        {"Crop mode box Undo/Redo, image arrow nudge, X re-centre and Rotate View reset", testCropModeUndoNudgeAndRotateView},
        {"Crop mode keepInside, Ctrl bypass, view pivot and NaN guards", testCropModeKeepInsidePivotAndGuards},
        {"Crop overlays stay in unit square and reject degenerate frames", testCropOverlayBoundsAndDegenerate},
        {"Crop Thirds, Golden Ratio, Grid spacing and 45-degree Diagonal guides", testCropOverlayThirdsGridDiagonal},
        {"Crop Golden Triangle perpendiculars and Golden Spiral 4-corner orientations", testCropOverlayTriangleAndGoldenSpiral},
        {"Crop overlay cycling, show modes, untouched look and 48px turning grid", testCropOverlayCyclingShowAndTurnGrid},
        {"Crop shield defaults, Auto Adjust, Match Canvas/Custom, clamping and hex", testCropShieldFillOpacityColorAndStartedRules},
        {"Crop size length parsing, pt/pc units, normalization and PCrop clamping", testCropSizeParsingUnitsAndNormalization},
        {"Crop size target, Front Image, px/cm conversion, swap, clear and custom ratio", testCropSizeTargetFrontImageClearSwapAndCustomRatio},
        {"Crop presets savable names, matching, button labels, Selection entry and Fill label", testCropPresetsSavableMatchesLabelsAndSelection},
        {"Crop straighten angle (LTR/RTL/vertical), fitted box and readout formatting", testCropStraightenAngleFittedAndReadout},
        {"Crop straighten apply fit vs Ctrl keep-size, view turn and box Undo", testCropStraightenApplyModesAndUndo},
        {"Crop contextual task bar eligibility rules", testCropTaskBarEligibility},
        {"PCrop box/corner drag, ordering, Zhang-He perspective size, swap and stale doc", testPCropBoxCornerOrderPerspectiveSizeAndStaleDoc},
        {"PCrop bar Cancel/Commit session visibility rules", testPCropBarButtonsSessionVisibility},
        {"PCrop 2/3-click rubber-band preview, homography grid and zero-area drag", testPCropClickPreviewGridAndZeroAreaDrag},
        {"PCrop first press deselects active selection once and respects refusal", testPCropDeselectOnFirstPress},
        {"PCrop fields 1..300000 px / 1..29999.999 ppi alerts, Front Image and Clear", testPCropFieldsClampingAlertsFrontImageAndClear},
        {"PCrop Shift/Alt modifiers on box and corner drags, 180-deg flip and mid-drag release", testPCropModifiersShiftAltAndCornerDrag},
        {"PCrop shield color, canvas-minus-quad pieces, past-canvas clip and live drag", testPCropShieldColorPiecesAndFollowDrag},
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
