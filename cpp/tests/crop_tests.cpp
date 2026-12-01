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
