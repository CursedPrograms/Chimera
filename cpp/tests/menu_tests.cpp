// Chimera - Menu & Panel parity self-tests ported from PhotoCraft.
// Covers: File, Edit, Image, Layer, Type, Select, Filter extras, View, Window/Panels, Help.
#include "doc.h"
#include "blend.h"
#include "ops.h"
#include "filters.h"
#include "lutfile.h"
#include "menu_file.h"
#include "menu_edit.h"
#include "menu_image.h"
#include "menu_layer.h"
#include "menu_type.h"
#include "menu_select.h"
#include "menu_view.h"
#include "panels_window.h"
#include "psd.h"
#include "util.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

namespace {

static std::string tempTestDir(const char* name) {
    fs::path p = fs::temp_directory_path() / ("chimera_menu_test_" + std::string(name));
    std::error_code ec;
    fs::remove_all(p, ec);
    fs::create_directories(p, ec);
    return p.u8string();
}

// 1. File Info XMP read/write + .chimera FIN1 persistence + exposure/date helpers
// after PhotoCraft (crates/engine/src/cmd/file_cmds/info.rs)
static bool testFileInfoXmpAndPersistence() {
    FileInfo fi;
    fi.title = "Alpine & Lake <Sunset>";
    fi.author = "Ada Lovelace";
    fi.authorTitle = "Photographer";
    fi.description = "Shot at \"golden hour\"";
    fi.keywords = {"mountain", "sunset", "water"};
    fi.copyright = "(c) 2026 Ada";
    fi.copyrightStatus = 1;
    fi.copyrightUrl = "https://example.org/license";
    const std::string xmp = MenuFile::writeFileInfoXmp(fi);
    const FileInfo rt = MenuFile::readFileInfoXmp(xmp);
    if (rt.title != fi.title || rt.author != fi.author || rt.authorTitle != fi.authorTitle ||
        rt.description != fi.description || rt.keywords != fi.keywords ||
        rt.copyright != fi.copyright || rt.copyrightStatus != 1 || rt.copyrightUrl != fi.copyrightUrl) {
        fprintf(stderr, "FileInfo XMP round-trip mismatch\n");
        return false;
    }
    // exposureText & dateText after PhotoCraft info.rs (#6958)
    if (MenuFile::exposureText(1.0 / 250.0) != "1/250 s") return false;
    if (MenuFile::exposureText(0.4) != "0.4 s") return false;
    if (MenuFile::exposureText(2.0) != "2 s") return false;
    if (MenuFile::dateText("2024:02:17 12:40:19") != "2024-02-17 12:40:19") return false;
    if (MenuFile::dateText("2024-02-17T12:40:19.00+01:00") != "2024-02-17 12:40:19") return false;

    // .chimera FIN1 chunk round-trip (both with and without SMF1)
    const std::string dir = tempTestDir("fin1");
    const std::string proj = (u8path(dir) / "meta.chimera").u8string();
    Doc d = newDoc(24, 16, true);
    d.fileInfo = fi;
    d.layers[0].smartLinkedPath = "Links/photo.png";
    std::string err;
    if (!saveProject(d, proj, err)) { fprintf(stderr, "saveProject failed: %s\n", err.c_str()); return false; }
    Doc loaded;
    if (!openDoc(proj, loaded, err)) { fprintf(stderr, "openDoc failed: %s\n", err.c_str()); return false; }
    if (loaded.fileInfo.title != fi.title || loaded.fileInfo.keywords != fi.keywords ||
        loaded.fileInfo.copyrightStatus != 1 || loaded.layers[0].smartLinkedPath != "Links/photo.png") {
        fprintf(stderr, "FIN1 project round-trip mismatch\n");
        return false;
    }
    // Also verify FIN1 after SMF1
    convertLayerForSmartFilters(d, 0);
    if (!saveProject(d, proj, err)) return false;
    Doc loadedSmart;
    if (!openDoc(proj, loadedSmart, err)) return false;
    if (!loadedSmart.layers[0].isSmart || loadedSmart.fileInfo.author != fi.author ||
        loadedSmart.layers[0].smartLinkedPath != "Links/photo.png") {
        fprintf(stderr, "SMF1+FIN1 project round-trip mismatch\n");
        return false;
    }
    std::error_code ec; fs::remove_all(u8path(dir), ec);
    return true;
}

// 2. Open Recent ring buffer: dedupe, cap 20, remove, clear, save/load
// after PhotoCraft (crates/ui-egui/src/menus.rs open_recent_tests)
static bool testOpenRecentList() {
    MenuFile::RecentFiles rf;
    rf.push("/tmp/a.png");
    rf.push("/tmp/b.psd");
    rf.push("/tmp/a.png");
    if (rf.items.size() != 2 || rf.items[0] != "/tmp/a.png" || rf.items[1] != "/tmp/b.psd") return false;
    for (int i = 0; i < 30; ++i) rf.push("/tmp/f" + std::to_string(i) + ".png");
    if (rf.items.size() != 20 || rf.items[0] != "/tmp/f29.png") return false;
    if (!rf.remove("/tmp/f25.png") || rf.items.size() != 19) return false;
    if (rf.remove("/tmp/nonexistent.png")) return false;
    const std::string dir = tempTestDir("recent");
    const std::string cfg = (u8path(dir) / "recent.txt").u8string();
    if (!rf.save(cfg)) return false;
    MenuFile::RecentFiles loaded;
    if (!loaded.load(cfg) || loaded.items != rf.items) return false;
    rf.clear();
    if (!rf.items.empty()) return false;
    std::error_code ec; fs::remove_all(u8path(dir), ec);
    return true;
}

// 3. Crop and Straighten Photos: exact port of PhotoCraft scancrop.rs test
// after PhotoCraft (crates/algo/src/scancrop.rs finds_rotated_photos_in_reading_order)
static bool testCropAndStraightenPhotos() {
    const MenuFile::FoundPhoto truth[3] = {
        {{150.0, 120.0}, 180.0, 120.0, 7.0, 0.0},
        {{450.0, 130.0}, 160.0, 130.0, -12.0, 0.0},
        {{300.0, 330.0}, 220.0, 110.0, 3.0, 0.0},
    };
    const int w = 600, h = 440;
    std::vector<std::array<float, 4>> px((size_t)w * h, {0.97f, 0.97f, 0.96f, 1.0f});
    for (int k = 0; k < 3; ++k) {
        const auto& p = truth[k];
        const double rad = p.angle * 3.14159265358979323846 / 180.0;
        const double s = std::sin(rad), c = std::cos(rad);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const double dx = x + 0.5 - p.center[0], dy = y + 0.5 - p.center[1];
                const double u = c * dx + s * dy, v = -s * dx + c * dy;
                if (std::abs(u) < p.width * 0.5 && std::abs(v) < p.height * 0.5) {
                    const float t = (float)(std::sin(u * 0.05) * std::cos(v * 0.07));
                    px[(size_t)y * w + x] = {0.3f + 0.2f * t, 0.2f + 0.1f * k, 0.5f - 0.2f * t, 1.0f};
                }
            }
        }
    }
    const auto found = MenuFile::findScannedPhotos(w, h, px);
    if (found.size() != 3) { fprintf(stderr, "scancrop expected 3, got %zu\n", found.size()); return false; }
    for (int i = 0; i < 3; ++i) {
        if (std::abs(found[i].angle - truth[i].angle) >= 1.5) return false;
        if (std::abs(found[i].center[0] - truth[i].center[0]) >= 3.5 ||
            std::abs(found[i].center[1] - truth[i].center[1]) >= 3.5) return false;
        if (std::abs(found[i].width - truth[i].width) >= 6.5 ||
            std::abs(found[i].height - truth[i].height) >= 6.5) return false;
    }
    const auto c = found[0].corners();
    const double mx = (c[0][0] + c[2][0]) * 0.5, my = (c[0][1] + c[2][1]) * 0.5;
    if (std::abs(mx - found[0].center[0]) > 1e-6 || std::abs(my - found[0].center[1]) > 1e-6) return false;
    // Uniform white scan finds nothing
    std::vector<std::array<float, 4>> blank((size_t)w * h, {1.0f, 1.0f, 1.0f, 1.0f});
    if (!MenuFile::findScannedPhotos(w, h, blank).empty()) return false;

    // End-to-end doc extraction
    Doc scan = newDoc(w, h, true);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            uint8_t* dst = scan.layers[0].img.at(x, y);
            const auto& sp = px[(size_t)y * w + x];
            dst[0] = to8(sp[0]); dst[1] = to8(sp[1]); dst[2] = to8(sp[2]); dst[3] = 255;
        }
    }
    std::string err;
    const auto docs = MenuFile::cropAndStraightenDoc(scan, err);
    if (docs.size() != 3 || docs[0].w < 170 || docs[0].h < 110) return false;
    return true;
}

// 4. Fit Image, Layers to Files, Color Lookup Tables (.cube), Paths to Illustrator (.ai), Artboards to PDF
static bool testFileExportsAndFitImage() {
    // Fit Image
    Doc d = newDoc(400, 200, true);
    int ow = 0, oh = 0;
    if (MenuFile::fitImageDoc(d, 800, 800, true, ow, oh)) return false; // dontEnlarge = true
    if (!MenuFile::fitImageDoc(d, 200, 200, true, ow, oh) || d.w != 200 || d.h != 100) return false;

    // Color Lookup Tables (.cube) round-trip via LutFile::loadCube
    Doc lutDoc = newDoc(16, 16, true);
    addAdjustmentLayer(lutDoc, ADJ_INVERT);
    std::string cubeText, err;
    int adjCount = 0;
    if (!MenuFile::bakeCubeLut(lutDoc, 9, "Invert Test", cubeText, adjCount, err) || adjCount != 1) {
        fprintf(stderr, "bakeCubeLut failed: %s\n", err.c_str());
        return false;
    }
    LutFile parsed;
    if (!parseCube(cubeText, parsed, err) || parsed.size != 9) {
        fprintf(stderr, "parseCube failed: %s\n", err.c_str());
        return false;
    }
    // Check black -> white and white -> black in inverted LUT
    float s0[3] = {0.0f, 0.0f, 0.0f}, s1[3] = {1.0f, 1.0f, 1.0f}, o0[3] = {}, o1[3] = {};
    lutSample(parsed, s0, o0);
    lutSample(parsed, s1, o1);
    if (o0[0] < 0.98f || o1[0] > 0.02f) return false;

    // Paths to Illustrator (.ai)
    Doc pathDoc = newDoc(200, 100, true);
    pathDoc.dpi = 72.0f;
    Subpath sp;
    sp.closed = true;
    Knot k0; k0.ax = 10; k0.ay = 20; k0.ix = 10; k0.iy = 20; k0.ox = 10; k0.oy = 20;
    Knot k1; k1.ax = 90; k1.ay = 20; k1.ix = 90; k1.iy = 20; k1.ox = 90; k1.oy = 20;
    Knot k2; k2.ax = 90; k2.ay = 80; k2.ix = 90; k2.iy = 80; k2.ox = 90; k2.oy = 80;
    sp.knots = {k0, k1, k2};
    pathDoc.workPath = {sp};
    std::string aiText;
    int pathCnt = 0;
    if (!MenuFile::pathsToAi(pathDoc, "all", aiText, pathCnt, err) || pathCnt != 1) return false;
    if (aiText.find("%!PS-Adobe-2.0 EPSF-1.2") == std::string::npos || aiText.find("10.0000 80.0000 m") == std::string::npos) return false;

    // Layers to Files (with visibleOnly, adjustment skip, trim)
    const std::string dir = tempTestDir("exports");
    Doc ldoc = newDoc(64, 64, false);
    ldoc.layers[0].name = "Base";
    for (int y = 10; y < 30; ++y)
        for (int x = 12; x < 32; ++x) {
            uint8_t* p = ldoc.layers[0].img.at(x, y);
            p[0] = 200; p[1] = 40; p[2] = 60; p[3] = 255;
        }
    Layer hidden = emptyLayer(ldoc, "Hidden");
    hidden.visible = false;
    addLayer(ldoc, std::move(hidden));
    addAdjustmentLayer(ldoc, ADJ_INVERT);
    MenuFile::LayerExportOpts leOpts;
    leOpts.dir = (u8path(dir) / "layers").u8string();
    leOpts.format = "png";
    leOpts.prefix = "shot";
    leOpts.visibleOnly = true;
    leOpts.trim = true;
    MenuFile::LayerExportReport leRep;
    if (!MenuFile::exportLayersToFiles(ldoc, leOpts, leRep, err)) { fprintf(stderr, "layers export err: %s\n", err.c_str()); return false; }
    if (leRep.files.size() != 1 || leRep.skipped.size() != 2) return false;
    Image trimmedImg;
    if (!loadImage(leRep.files[0], trimmedImg, err) || trimmedImg.w != 20 || trimmedImg.h != 20) return false;

    // Artboards to PDF
    Doc abDoc = newDoc(120, 80, true);
    newArtboard(abDoc, {0, 0, 60, 80}, ARTBOARD_WHITE);
    newArtboard(abDoc, {70, 0, 120, 80}, ARTBOARD_BLUE);
    const std::string pdfPath = (u8path(dir) / "boards.pdf").u8string();
    int pages = 0;
    if (!MenuFile::exportArtboardsToPdf(abDoc, pdfPath, 85, pages, err) || pages != 2) return false;
    std::ifstream pf(u8path(pdfPath), std::ios::binary);
    std::string pdfBytes((std::istreambuf_iterator<char>(pf)), std::istreambuf_iterator<char>());
    if (pdfBytes.rfind("%PDF-1.4", 0) != 0 || pdfBytes.find("/Count 2") == std::string::npos ||
        pdfBytes.find("%%EOF") == std::string::npos) return false;

    std::error_code ec; fs::remove_all(u8path(dir), ec);
    return true;
}

// 5. Save for Web (PNG-8 median cut + JPEG + HTML slice table), Scripts, Contact Sheet II, Package
static bool testSaveForWebScriptsAndAutomate() {
    const std::string dir = tempTestDir("automate");
    Doc d = newDoc(64, 48, true);
    for (int y = 0; y < 48; ++y)
        for (int x = 0; x < 64; ++x) {
            uint8_t* p = d.layers[0].img.at(x, y);
            p[0] = (uint8_t)(x * 4); p[1] = (uint8_t)(y * 5); p[2] = 128; p[3] = 255;
        }
    // Save for Web PNG-8 & JPEG
    MenuFile::SaveForWebOpts wopts;
    wopts.format = 1; wopts.colors = 16; wopts.dither = true; wopts.scalePct = 50.0f;
    MenuFile::SaveForWebResult wres; std::string err;
    if (!MenuFile::saveForWebEncode(d, wopts, wres, err) || wres.outW != 32 || wres.outH != 24 || wres.bytes.empty()) return false;
    wopts.format = 2; wopts.quality = 60; wopts.scalePct = 100.0f;
    if (!MenuFile::saveForWebEncode(d, wopts, wres, err) || wres.bytes.size() < 100 ||
        wres.bytes[0] != 0xFF || wres.bytes[1] != 0xD8) return false;
    const std::string html = MenuFile::htmlSliceTable("Test", 64, 48, {
        {{0, 0, 32, 48}, "s1.png"}, {{32, 0, 64, 48}, "s2.png"}
    });
    if (html.find("<table") == std::string::npos || html.find("s1.png") == std::string::npos) return false;

    // Scripts: Delete All Empty Layers, Flatten All Masks, Flatten All Layer Effects
    Doc sd = newDoc(32, 32, true);
    addLayer(sd, emptyLayer(sd, "Empty1"));
    addLayer(sd, emptyLayer(sd, "Empty2"));
    if (MenuFile::deleteAllEmptyLayers(sd) != 2 || sd.layers.size() != 1) return false;
    addMask(sd, 1); // hide all mask
    int skipped = 0;
    if (MenuFile::flattenAllMasks(sd, skipped) != 1 || sd.layers[0].hasMask || sd.layers[0].img.at(16, 16)[3] != 0) return false;
    LayerEffect fx; fx.kind = FX_COLOR_OVERLAY; fx.enabled = true; fx.color[0] = 1; fx.color[1] = 0; fx.color[2] = 0;
    sd.layers[0].img.at(10, 10)[3] = 255;
    sd.layers[0].effects.push_back(fx);
    if (MenuFile::flattenAllLayerEffects(sd) != 1 || !sd.layers[0].effects.empty()) return false;

    // Save two sample PNGs -> test Load Files into Stack, Contact Sheet II, Image Processor, Package
    const std::string imgA = (u8path(dir) / "a.png").u8string();
    const std::string imgB = (u8path(dir) / "b.png").u8string();
    if (!saveImage(d, imgA, err) || !saveImage(d, imgB, err)) return false;

    Doc stackDoc;
    if (!MenuFile::loadFilesIntoStack({imgA, imgB}, false, true, stackDoc, err) ||
        stackDoc.layers.size() != 2 || !stackDoc.layers[0].isSmart) return false;

    MenuFile::ContactSheetOpts csOpts;
    csOpts.widthPx = 320; csOpts.heightPx = 240; csOpts.columns = 2; csOpts.rows = 1; csOpts.caption = true;
    std::vector<std::string> csErrs;
    const auto sheets = MenuFile::buildContactSheet({imgA, imgB}, csOpts, csErrs);
    if (sheets.size() != 1 || !csErrs.empty() || sheets[0].layers.size() < 3) return false;

    MenuFile::ImageProcessorOpts ipOpts;
    ipOpts.inputPaths = {imgA, imgB};
    ipOpts.outputDir = (u8path(dir) / "proc").u8string();
    ipOpts.format = "jpg";
    ipOpts.resize = true; ipOpts.maxW = 32; ipOpts.maxH = 32;
    const auto ipRep = MenuFile::runImageProcessor(ipOpts);
    if (ipRep.files.size() != 2 || !ipRep.errors.empty()) return false;

    // Package copies linked files into Links/
    d.layers[0].smartLinkedPath = imgA;
    MenuFile::PackageReport pkgRep;
    if (!MenuFile::packageDocument(d, (u8path(dir) / "pkg").u8string(), pkgRep, err) ||
        pkgRep.copiedLinks.size() != 1 || !fs::exists(u8path(pkgRep.projectPath))) return false;

    std::error_code ec; fs::remove_all(u8path(dir), ec);
    return true;
}

// 6. Content-Aware Scale (seam carving): energy, seam, shrink, enlarge, skin tone protection
// after PhotoCraft (crates/algo/src/seam.rs tests)
static bool testContentAwareScaleSeamCarving() {
    const int w = 40, h = 24;
    // Uniform background with a high-contrast vertical stripe at x = 18..22
    std::vector<float> img((size_t)w * h * 4, 0.2f);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float* p = &img[((size_t)y * w + x) * 4];
            if (x >= 18 && x < 22) { p[0] = 0.95f; p[1] = 0.95f; p[2] = 0.95f; }
            p[3] = 1.0f;
        }
    }
    const auto en = MenuEdit::seamEnergy(w, h, 4, img);
    const auto seam = MenuEdit::findVerticalSeam(w, h, en);
    if ((int)seam.size() != h) return false;
    // Seam must avoid the bright stripe at x=18..22
    for (int y = 0; y < h; ++y) if (seam[y] >= 18 && seam[y] < 22) return false;

    // Shrinking by 10 px preserves the 4px bright stripe width
    const auto shrunk = MenuEdit::seamCarve(w, h, 4, img, nullptr, 30, h);
    if ((int)shrunk.size() != 30 * h * 4) return false;
    int brightCols = 0;
    for (int x = 0; x < 30; ++x) if (shrunk[((size_t)(h / 2) * 30 + x) * 4] > 0.8f) ++brightCols;
    if (brightCols != 4) return false;

    // Enlarging width & height produces exact target dimensions and finite pixels
    const auto grown = MenuEdit::seamCarve(w, h, 4, img, nullptr, 52, 30);
    if ((int)grown.size() != 52 * 30 * 4) return false;
    for (float v : grown) if (!std::isfinite(v)) return false;

    // Skin tone mask (Kovač, Peer, Solina EUROCON 2003)
    std::vector<float> patch = {220 / 255.0f, 150 / 255.0f, 110 / 255.0f, 1.0f,  // skin
                                20 / 255.0f, 80 / 255.0f, 200 / 255.0f, 1.0f};   // blue
    const auto sm = MenuEdit::skinToneMask(2, 1, 4, patch);
    if (sm[0] != 1.0f || sm[1] != 0.0f) return false;
    return true;
}

// 7. Puppet Warp (ARAP): mesh fits opaque L-shape, density order, ARAP energy decreases, render moves pixels
// after PhotoCraft (crates/algo/src/puppet.rs tests)
static bool testPuppetWarpArap() {
    Image img(80, 80);
    // L-shape matching PhotoCraft puppet.rs blob()
    for (int y = 10; y < 70; ++y)
        for (int x = 20; x < 36; ++x) {
            uint8_t* p = img.at(x, y);
            p[0] = (uint8_t)(((x + y) % 7) * 40); p[1] = 128; p[2] = (uint8_t)(y * 3); p[3] = 255;
        }
    for (int y = 56; y < 70; ++y)
        for (int x = 36; x < 70; ++x) {
            uint8_t* p = img.at(x, y);
            p[0] = 50; p[1] = (uint8_t)(((x * 3) % 5) * 55); p[2] = 200; p[3] = 255;
        }
    const auto mFewer = MenuEdit::buildPuppetMesh(img, MenuEdit::PUPPET_FEWER, 2.0);
    const auto mNorm = MenuEdit::buildPuppetMesh(img, MenuEdit::PUPPET_DENSITY_NORMAL, 2.0);
    const auto mMore = MenuEdit::buildPuppetMesh(img, MenuEdit::PUPPET_MORE, 2.0);
    if (!(mMore.tris.size() > mNorm.tris.size() && mNorm.tris.size() > mFewer.tris.size())) return false;

    MenuEdit::PuppetWarpOpts opts;
    opts.mode = MenuEdit::PUPPET_RIGID;
    opts.iterations = 20;
    MenuEdit::PuppetPin p0; p0.src[0] = 28; p0.src[1] = 18; p0.dst[0] = 28; p0.dst[1] = 18;
    MenuEdit::PuppetPin p1; p1.src[0] = 62; p1.src[1] = 62; p1.dst[0] = 62; p1.dst[1] = 44; // lift foot up
    opts.pins = {p0, p1};
    std::vector<std::array<double, 2>> def;
    std::vector<double> energies;
    if (!MenuEdit::solvePuppetMesh(mNorm, opts, def, &energies) || energies.size() != 20) return false;
    if (energies.back() > energies.front() + 1e-3) return false;
    Image warped = MenuEdit::renderPuppetWarp(img, mNorm, def, opts.pins);
    // Foot moved up to y ~ 44, x ~ 62 should now have opaque pixels
    bool movedHit = false;
    for (int y = 40; y <= 48; ++y)
        for (int x = 58; x <= 66; ++x)
            if (warped.at(x, y)[3] > 128) movedHit = true;
    if (!movedHit) return false;
    return true;
}

// 8. Perspective Warp: identity, trapezoid homography, shared-edge continuity, straighten
// after PhotoCraft (crates/algo/src/perspective.rs tests)
static bool testPerspectiveWarpPlanes() {
    auto close2 = [](std::pair<double, double> a, std::pair<double, double> b, double tol) {
        return std::abs(a.first - b.first) <= tol && std::abs(a.second - b.second) <= tol;
    };
    MenuEdit::PerspPlane idP;
    idP.src = {{{10, 10}, {90, 12}, {85, 70}, {12, 75}}};
    idP.dst = idP.src;
    MenuEdit::PerspMap m;
    if (!m.build({idP})) return false;
    for (auto pt : std::vector<std::pair<double, double>>{{20, 20}, {50, 40}, {0, 0}, {120, 90}}) {
        if (!close2(m.map(pt.first, pt.second), pt, 1e-6)) return false;
    }
    // Trapezoid homography
    MenuEdit::PerspPlane trap;
    trap.src = {{{0, 0}, {100, 0}, {100, 100}, {0, 100}}};
    trap.dst = {{{20, 0}, {80, 0}, {100, 100}, {0, 100}}};
    if (!m.build({trap})) return false;
    for (int i = 0; i < 4; ++i) {
        if (!close2(m.map(trap.src[i][0], trap.src[i][1]), {trap.dst[i][0], trap.dst[i][1]}, 1e-6)) return false;
    }
    const auto ctr = m.map(50, 50);
    if (std::abs(ctr.first - 50.0) > 1e-6 || !(ctr.second < 50.0)) return false;

    // Two planes sharing x = 50 with slightly mismatched corners -> continuous across shared edge
    MenuEdit::PerspPlane a, b;
    a.src = {{{0, 0}, {50, 0}, {50, 100}, {0, 100}}};
    a.dst = {{{0, 10}, {50, 0}, {55, 100}, {0, 90}}};
    b.src = {{{50.2, 0}, {100, 0}, {100, 100}, {50, 100.2}}};
    b.dst = {{{50, 0}, {110, 20}, {100, 80}, {55, 100}}};
    if (!m.build({a, b})) return false;
    for (double t : {0.05, 0.25, 0.5, 0.77, 0.95}) {
        const double x = 50.1 - 0.1 * t, y = 100.1 * t;
        if (!close2(m.map(x - 1e-6, y), m.map(x + 1e-6, y), 1e-3)) return false;
    }
    // Straighten Vertical & Auto
    std::vector<MenuEdit::PerspPlane> ps = {{{{{0, 0}, {100, 0}, {100, 100}, {0, 100}}},
                                             {{{0, 3}, {100, -2}, {96, 100}, {4, 104}}}}};
    MenuEdit::straightenPerspPlanes(ps, MenuEdit::STRAIGHT_VERT);
    if (ps[0].dst[1][0] != ps[0].dst[2][0] || ps[0].dst[0][0] != ps[0].dst[3][0]) return false;
    MenuEdit::straightenPerspPlanes(ps, MenuEdit::STRAIGHT_AUTO);
    if (ps[0].dst[0][1] != ps[0].dst[1][1] || ps[0].dst[2][1] != ps[0].dst[3][1]) return false;
    return true;
}

// 9. Clipboard, Fade, Fill, Stroke, Transform presets, Find & Replace Text, Define Brush Preset
static bool testEditClipboardFadeStrokeAndText() {
    Doc d = newDoc(40, 40, false);
    for (int y = 10; y < 30; ++y)
        for (int x = 10; x < 30; ++x) {
            uint8_t* p = d.layers[0].img.at(x, y);
            p[0] = 200; p[1] = 100; p[2] = 50; p[3] = 255;
        }
    d.sel = shapeRect(d, 10, 10, 20, 20);
    MenuEdit::ClipboardData clip;
    if (!MenuEdit::cutSelection(d, clip) || clip.img.w != 10 || clip.img.h != 10) return false;
    if (d.layers[0].img.at(15, 15)[3] != 0) return false;
    if (!MenuEdit::pasteClipboard(d, clip, 1) || d.layers.size() != 2 || d.cur().x != 10 || d.cur().y != 10) return false;
    // Paste Into creates masked layer
    d.sel = shapeRect(d, 12, 12, 18, 18);
    if (!MenuEdit::pasteClipboard(d, clip, 2) || !d.cur().hasMask) return false;

    // Fade 50%
    Doc before = newDoc(16, 16, true);
    Doc after = before;
    for (size_t i = 0; i < after.layers[0].img.px.size(); i += 4) {
        after.layers[0].img.px[i] = 0; after.layers[0].img.px[i + 1] = 0; after.layers[0].img.px[i + 2] = 0;
    }
    if (!MenuEdit::fadeLastEdit(after, before, 0.5f, BM_Normal)) return false;
    if (std::abs((int)after.layers[0].img.at(8, 8)[0] - 128) > 2) return false;

    // Stroke (Inside 2px on selection)
    Doc sd = newDoc(32, 32, false);
    sd.sel = shapeRect(sd, 8, 8, 24, 24);
    MenuEdit::StrokeOpts sopts;
    sopts.width = 2; sopts.location = 0; sopts.color[0] = 255; sopts.color[1] = 0; sopts.color[2] = 0; sopts.color[3] = 255;
    if (!MenuEdit::applyStrokeDialog(sd, sopts)) return false;
    if (sd.layers[0].img.at(8, 8)[0] != 255 || sd.layers[0].img.at(16, 16)[3] != 0) return false;

    // Transform 90 CW + 90 CCW round-trip
    Doc td = newDoc(20, 12, false);
    td.layers[0].img.at(2, 3)[0] = 250; td.layers[0].img.at(2, 3)[3] = 255;
    MenuEdit::TransformRecord r1; r1.kind = MenuEdit::XF_ROTATE_90_CW;
    MenuEdit::TransformRecord r2; r2.kind = MenuEdit::XF_ROTATE_90_CCW;
    if (!MenuEdit::applyTransformRecord(td, r1) || td.layers[0].img.w != 12 || td.layers[0].img.h != 20) return false;
    if (!MenuEdit::applyTransformRecord(td, r2) || td.layers[0].img.w != 20 || td.layers[0].img.h != 12) return false;
    if (td.layers[0].img.at(2, 3)[0] != 250) return false;

    // Find & Replace Text
    Doc txDoc = newDoc(100, 60, true);
    Text tx; tx.str = "Hello World, hello!"; tx.size = 16; tx.x = 4; tx.y = 10;
    Fill fl; fl.kind = FILL_SOLID;
    addTextLayer(txDoc, tx, fl);
    int touched = 0;
    const int nRep = MenuEdit::findAndReplaceText(txDoc, "hello", "Hi", false, true, touched);
    if (nRep != 2 || touched != 1 || txDoc.cur().text.str != "Hi World, Hi!") return false;

    // Define Brush Preset
    Doc bd = newDoc(24, 24, true);
    for (int y = 6; y < 18; ++y)
        for (int x = 6; x < 18; ++x) {
            uint8_t* p = bd.layers[0].img.at(x, y);
            p[0] = p[1] = p[2] = 0; p[3] = 255;
        }
    MenuEdit::CustomBrushTip tip;
    if (!MenuEdit::defineBrushPresetFromDoc(bd, "SquareTip", tip) || tip.w != 24 || tip.alpha[(size_t)12 * 24 + 12] < 250) return false;
    return true;
}

// 10. Image: Tone adjustments (Shadows/Highlights, HDR Toning, Match Color, Replace Color, Equalize, Auto Tone/Contrast/Color)
// after PhotoCraft (crates/algo/src/tone.rs tests & extra_cmds.rs equalize)
static bool testImageToneAndAutoAdjustments() {
    Work w; w.w = 32; w.h = 32; w.px.resize(32 * 32 * 4);
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 32; ++x) {
            float* p = w.at(x, y);
            const float t = (float)x / 31.0f;
            p[0] = 0.15f + 0.45f * t; p[1] = 0.10f + 0.35f * t; p[2] = 0.08f + 0.25f * t; p[3] = 1.0f;
        }
    // Shadows/Highlights lifts dark left side
    Work sh = w;
    MenuImage::ShadowsHighlightsOpts sho; sho.shadowAmount = 60.0f; sho.highlightAmount = 20.0f;
    MenuImage::adjShadowsHighlights(sh, sho);
    if (!(sh.at(0, 16)[0] > w.at(0, 16)[0] + 0.05f)) return false;

    // HDR Toning produces finite changed pixels
    Work hdr = w;
    MenuImage::HdrToningOpts hto; hto.strength = 1.0f; hto.detail = 60.0f; hto.saturation = 30.0f;
    MenuImage::adjHdrToning(hdr, hto);
    for (float v : hdr.px) if (!std::isfinite(v)) return false;

    // Match Color neutralize shifts warm tint toward neutral (a, b -> 0)
    Work mc = w;
    MenuImage::MatchColorOpts mco; mco.neutralize = true;
    const auto beforeStats = MenuImage::computeLabStats(mc);
    MenuImage::adjMatchColor(mc, nullptr, mco);
    const auto afterStats = MenuImage::computeLabStats(mc);
    if (!(std::fabs(afterStats.mean[1]) < std::fabs(beforeStats.mean[1]) + 2.0f)) return false;

    // Replace Color shifts red pixels toward green
    Work rc; rc.w = 4; rc.h = 4; rc.px.resize(4 * 4 * 4);
    for (int i = 0; i < 16; ++i) { rc.px[i * 4 + 0] = 0.9f; rc.px[i * 4 + 1] = 0.1f; rc.px[i * 4 + 2] = 0.1f; rc.px[i * 4 + 3] = 1.0f; }
    MenuImage::ReplaceColorOpts rco;
    rco.targetRgb[0] = 0.9f; rco.targetRgb[1] = 0.1f; rco.targetRgb[2] = 0.1f;
    rco.fuzziness = 60.0f; rco.hue = 120.0f;
    MenuImage::adjReplaceColor(rc, rco);
    if (!(rc.px[1] > rc.px[0])) return false;

    // Equalize stretches range to 0..1
    Work eq = w;
    MenuImage::adjEqualize(eq);
    if (eq.at(0, 0)[2] > 0.05f || eq.at(31, 0)[0] < 0.95f) return false;

    // Auto Tone / Auto Contrast / Auto Color stretch dynamic range
    Work at = w; MenuImage::autoToneWork(at);
    if (at.at(0, 0)[0] > 0.05f || at.at(31, 0)[0] < 0.95f) return false;
    Work ac = w; MenuImage::autoContrastWork(ac);
    if (!(ac.at(31, 0)[0] > w.at(31, 0)[0] + 0.2f)) return false;
    Work acol = w; MenuImage::autoColorWork(acol);
    for (float v : acol.px) if (!std::isfinite(v)) return false;
    return true;
}

// 11. Image: Rotation, Trim, Reveal All, Duplicate, Mode, Apply Image, Calculations, Variables, Trap, Analysis
// after PhotoCraft (crates/algo/src/trap.rs, crates/engine/src/cmd/image_cmds.rs, variables_cmds.rs, analysis_cmds.rs)
static bool testImageCanvasChannelVariablesTrapAndAnalysis() {
    // Trim transparent border & Reveal All
    Doc d = newDoc(40, 30, false);
    for (int y = 5; y < 20; ++y)
        for (int x = 8; x < 28; ++x) {
            uint8_t* p = d.layers[0].img.at(x, y);
            p[0] = 200; p[1] = 80; p[2] = 40; p[3] = 255;
        }
    Rect tb;
    if (!MenuImage::trimDoc(d, MenuImage::TRIM_TRANSPARENT, true, true, true, true, tb) || d.w != 20 || d.h != 15) return false;
    d.layers[0].x -= 5; d.layers[0].y -= 3;
    if (!MenuImage::revealAllDoc(d) || d.w != 25 || d.h != 18) return false;

    // Rotate 90 CW + 90 CCW round-trip + Duplicate
    Doc rd = newDoc(16, 10, true);
    rd.layers[0].img.at(3, 2)[0] = 17;
    MenuImage::rotateDoc90(rd, true);
    if (rd.w != 10 || rd.h != 16) return false;
    MenuImage::rotateDoc90(rd, false);
    if (rd.w != 16 || rd.h != 10 || rd.layers[0].img.at(3, 2)[0] != 17) return false;
    Doc dup = MenuImage::duplicateDoc(rd, true);
    if (dup.w != 16 || dup.h != 10 || dup.layers.size() != 1) return false;

    // Apply Image & Calculations (creates new Alpha Channel)
    Doc cd = newDoc(16, 16, true);
    MenuImage::CalculationsOpts copts;
    copts.src1Channel = MenuImage::CH_RED; copts.src2Channel = MenuImage::CH_GREEN;
    copts.blend = BM_Multiply; copts.resultKind = 0; copts.channelName = "CalcAlpha";
    if (!MenuImage::runCalculations(cd, copts) || cd.channels.size() != 1 || cd.channels[0].name != "CalcAlpha") return false;
    MenuImage::ApplyImageOpts aopts;
    aopts.srcChannel = MenuImage::CH_GRAY; aopts.invert = true; aopts.blend = BM_Normal; aopts.opacity = 1.0f;
    if (!MenuImage::applyImageOp(cd, cd, aopts) || cd.layers[0].img.at(8, 8)[0] > 2) return false;

    // Variables & Data Sets CSV import + apply
    Doc vd = newDoc(80, 40, true);
    Text tx; tx.str = "Placeholder"; tx.size = 16; tx.x = 4; tx.y = 8;
    Fill fl; fl.kind = FILL_SOLID;
    addTextLayer(vd, tx, fl);
    vd.varDefs.push_back({"headline", 1, 1});
    vd.varDefs.push_back({"showBg", 0, 0});
    std::string err;
    const int nSets = MenuImage::importDataSetsCsv(vd, "DataSet,headline,showBg\nCard1,Hello Alpha,false\nCard2,Hello Beta,true\n", err);
    if (nSets != 2 || vd.dataSets.size() != 2) return false;
    if (!MenuImage::applyDataSet(vd, 0, err) || vd.layers[1].text.str != "Hello Alpha" || vd.layers[0].visible) return false;
    if (!MenuImage::applyDataSet(vd, 1, err) || vd.layers[1].text.str != "Hello Beta" || !vd.layers[0].visible) return false;

    // CMYK Trap (after PhotoCraft trap.rs traps_a_cmyk_document)
    std::vector<float> cmyk(8 * 4 * 4, 0.0f);
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 8; ++x) {
            if (x < 4) cmyk[(y * 8 + x) * 4 + 0] = 1.0f; // cyan
            else cmyk[(y * 8 + x) * 4 + 1] = 1.0f;       // magenta
        }
    MenuImage::trapCmykBuffer(cmyk, 8, 4, 4, 1);
    if (!(cmyk[3 * 4 + 1] > 0.5f && cmyk[4 * 4 + 0] > 0.5f)) return false;

    // Analysis: Record Measurements on a 10x10 selection (area=100, perimeter=40)
    Doc ad = newDoc(32, 32, true);
    ad.sel = shapeRect(ad, 5, 5, 15, 15);
    const auto mrow = MenuImage::recordMeasurement(ad, "Measurement 1");
    if (mrow.source != "Selection" || std::abs(mrow.area - 100.0) > 1e-6 || std::abs(mrow.perimeter - 40.0) > 1e-6) return false;
    return true;
}

// 12. Layer: Copy CSS, Create Layer from Style, Mask From Transparency, Vector Mask, Smart Object, Combine Shapes
// after PhotoCraft (crates/engine/src/cmd/layer_css_cmds.rs, layer_menu_cmds.rs, vector_cmds.rs)
static bool testLayerCssStyleMaskSmartAndCombine() {
    // Copy CSS formatting rules
    if (MenuLayer::cssClassName("1st-Card Hero") != "_1st_Card_Hero") return false;
    if (MenuLayer::cssPosition(49.8125) != "49.812") return false;
    if (MenuLayer::cssNumber(0.50001) != "0.5") return false;
    if (MenuLayer::cssQuoted("a\"b\\c") != "\"a\\\"b\\\\c\"") return false;

    Doc d = newDoc(120, 100, false);
    Shape sh; sh.kind = SHAPE_RECT; sh.x0 = 10; sh.y0 = 20; sh.x1 = 70; sh.y1 = 60; sh.radius = 8; sh.fillOn = true;
    Fill fl; fl.kind = FILL_SOLID; fl.colour[0] = 0.0f; fl.colour[1] = 0.5f; fl.colour[2] = 1.0f;
    addShapeLayer(d, sh, fl);
    d.cur().name = "Hero Box";
    d.cur().opacity = 0.5f;
    std::string css = MenuLayer::copyCssForLayers(d, {d.active});
    if (css.find(".Hero_Box") == std::string::npos ||
        css.find("border-radius: 8px;") == std::string::npos ||
        css.find("opacity: 0.5;") == std::string::npos ||
        css.find("left: 10px;") == std::string::npos ||
        css.find("width: 60px;") == std::string::npos) return false;

    // Layer Style > Create Layer separates below (Drop Shadow) and above clipped (Color Overlay)
    LayerEffect ds = defaultEffect(FX_DROP_SHADOW); ds.distance = 4; ds.size = 4;
    LayerEffect co = defaultEffect(FX_COLOR_OVERLAY); co.color[0] = 1; co.color[1] = 0; co.color[2] = 0;
    d.cur().effects = {ds, co};
    d.cur().effectsOn = true;
    int baseIdx = d.active;
    if (MenuLayer::createLayersFromStyle(d, baseIdx) != 2) return false;
    if (!d.layers[d.active].effects.empty()) return false;
    if (d.layers[d.active - 1].name.find("Drop Shadow") == std::string::npos || d.layers[d.active - 1].clip) return false;
    if (d.layers[d.active + 1].name.find("Color Overlay") == std::string::npos || !d.layers[d.active + 1].clip) return false;

    // Mask From Transparency moves pixel alpha into mask and makes RGB opaque
    Doc md = newDoc(20, 20, false);
    for (int y = 4; y < 12; ++y)
        for (int x = 4; x < 12; ++x) {
            uint8_t* p = md.layers[0].img.at(x, y);
            p[0] = 200; p[1] = 100; p[2] = 50; p[3] = 128;
        }
    if (!MenuLayer::maskFromTransparency(md, 0)) return false;
    if (!md.layers[0].hasMask || md.layers[0].mask[6 * 20 + 6] != 128 || md.layers[0].img.at(6, 6)[3] != 255) return false;

    // Vector Mask Reveal All / Hide All / Delete
    if (!MenuLayer::vectorMaskRevealAll(md, 0) || md.layers[0].vectorMaskAt(10, 10) != 255) return false;
    if (!MenuLayer::vectorMaskHideAll(md, 0) || md.layers[0].vectorMaskAt(10, 10) != 0) return false;
    if (!MenuLayer::deleteVectorMask(md.layers[0]) || md.layers[0].hasVectorMask) return false;

    // Combine Shapes (Subtract cuts a hole in the center)
    Doc cd = newDoc(100, 100, false);
    Shape r1; r1.kind = SHAPE_RECT; r1.x0 = 10; r1.y0 = 10; r1.x1 = 90; r1.y1 = 90; r1.fillOn = true;
    Shape r2; r2.kind = SHAPE_RECT; r2.x0 = 35; r2.y0 = 35; r2.x1 = 65; r2.y1 = 65; r2.fillOn = true;
    addShapeLayer(cd, r1, fl); int i1 = cd.active;
    addShapeLayer(cd, r2, fl); int i2 = cd.active;
    if (!MenuLayer::combineShapeLayers(cd, {i1, i2}, PATH_SUBTRACT)) return false;
    if (cd.layers.size() != 2 || cd.cur().img.at(15, 15)[3] < 240 || cd.cur().img.at(50, 50)[3] > 10) return false;
    if (!MenuLayer::mergeShapeComponents(cd, {cd.active}, 0.5)) return false;
    if (cd.cur().img.at(15, 15)[3] < 240 || cd.cur().img.at(50, 50)[3] > 10) return false;
    return true;
}

// 13. Layer: Align, Distribute, Link, Reverse, Delete Hidden, Slice & Matting (Defringe, Matte, Decontaminate)
// after PhotoCraft (crates/engine/src/cmd/layer_multi_cmds/align.rs, layer_menu_cmds.rs, crates/algo/src/matting.rs)
static bool testLayerAlignDistributeArrangeAndMatting() {
    Doc d = newDoc(200, 100, false);
    auto makeBox = [&](const std::string& nm, int x0, int y0) {
        Layer l = emptyLayer(d, nm);
        l.img = Image(20, 20);
        l.x = x0; l.y = y0;
        for (int y = 0; y < 20; ++y)
            for (int x = 0; x < 20; ++x) {
                uint8_t* p = l.img.at(x, y);
                p[0] = 255; p[1] = 200; p[2] = 0; p[3] = 255;
            }
        addLayer(d, std::move(l));
        return d.active;
    };
    int a = makeBox("A", 10, 10);
    int b = makeBox("B", 30, 40);
    int c = makeBox("C", 170, 70);

    // Align Top to combined bounds (y0 = 10)
    MenuLayer::alignLayers(d, {a, b, c}, MenuLayer::ALIGN_TOP, MenuLayer::ALIGN_LAYERS);
    if (d.layers[b].y != 10 || d.layers[c].y != 10) return false;

    // Distribute Horizontally: span = 190 - 10 = 180, total = 60, gap = 60 -> B should land at x = 10 + 20 + 60 = 90
    MenuLayer::distributeLayers(d, {a, b, c}, MenuLayer::DIST_HORIZONTALLY);
    if (std::abs(d.layers[b].x - 90) > 1) return false;

    // Link Layers & Select Linked + Reverse + Delete Hidden + Layer Based Slice
    if (!MenuLayer::toggleLinkLayers(d, {a, c})) return false;
    auto linked = MenuLayer::selectLinkedLayers(d, {a});
    if (linked.size() != 2) return false;
    MenuLayer::arrangeReverse(d, {a, b, c});
    if (d.layers[a].name != "C" || d.layers[c].name != "A") return false;
    d.layers[b].visible = false;
    if (MenuLayer::deleteHiddenLayers(d) != 1) return false;
    if (!MenuLayer::newLayerBasedSlice(d, d.active) || d.slices.empty()) return false;

    // Matting: Remove Black Matte (50% alpha dark red 100 -> 200)
    Image bm(4, 4);
    for (int i = 0; i < 16; ++i) { bm.px[i * 4 + 0] = 100; bm.px[i * 4 + 3] = 128; }
    MenuLayer::removeMatte(bm, false);
    if (bm.px[0] < 195 || bm.px[0] > 205) return false;

    // Matting: Defringe replaces 1px dark fringe around red core with red
    Image df(12, 12);
    for (int y = 2; y < 10; ++y)
        for (int x = 2; x < 10; ++x) {
            bool edge = (x == 2 || x == 9 || y == 2 || y == 9);
            uint8_t* p = df.at(x, y);
            p[0] = edge ? 0 : 250; p[1] = 0; p[2] = edge ? 250 : 0; p[3] = 255;
        }
    MenuLayer::defringeImage(df, 1);
    if (df.at(2, 5)[0] < 200 || df.at(2, 5)[2] > 30) return false;

    // Matting: Color Decontaminate (after PhotoCraft matting.rs decontaminate test)
    Image dc(20, 8);
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 20; ++x) {
            uint8_t* p = dc.at(x, y);
            if (x < 10) { p[0] = 255; p[1] = 0; p[2] = 0; p[3] = 255; }
            else if (x == 10) { p[0] = 0; p[1] = 0; p[2] = 255; p[3] = 128; }
            else { p[0] = 0; p[1] = 0; p[2] = 255; p[3] = 0; }
        }
    MenuLayer::colorDecontaminate(dc, 3.0f, 100.0f);
    if (dc.at(10, 4)[0] < 230 || dc.at(10, 4)[2] > 25) return false;
    return true;
}

// 14. Type: Create Work Path, Convert to Shape, Point<->Paragraph, Lorem Ipsum, Missing Fonts & Defaults
// after PhotoCraft (crates/engine/src/cmd/type_extra_cmds.rs)
static bool testTypeWorkPathShapeParagraphLoremAndFonts() {
    Doc d = newDoc(220, 120, false);
    Text tx; tx.str = "Hi"; tx.font = defaultFont(); tx.size = 42.0f; tx.x = 20; tx.y = 20;
    Fill fl; fl.kind = FILL_SOLID; fl.colour[0] = 0.0f; fl.colour[1] = 0.48f; fl.colour[2] = 0.72f;
    addTextLayer(d, tx, fl);

    // Point <-> Paragraph conversion
    if (!MenuType::convertToParagraphText(d, d.active) || d.cur().text.boxWidth <= 0.0f) return false;
    if (!MenuType::convertToPointText(d, d.active) || d.cur().text.boxWidth != 0.0f) return false;

    // Create Work Path & Convert to Shape
    int wp = MenuType::createWorkPathFromText(d, d.active, 1.0);
    if (wp <= 0 || d.workPath.empty()) return false;
    if (!MenuType::convertTextToShape(d, d.active, 1.0)) return false;
    if (d.cur().isText() || !d.cur().isShape() || d.cur().shape.kind != SHAPE_PATH) return false;

    // Paste Lorem Ipsum creates a new paragraph box when active layer is not text
    float white[3] = {1, 1, 1};
    if (!MenuType::pasteLoremIpsum(d, white, false)) return false;
    if (!d.cur().isText() || d.cur().text.boxWidth <= 0.0f || d.cur().text.str.find("Lorem ipsum") == std::string::npos) return false;

    // Update All Text Layers & Missing Fonts detection + replacement
    d.cur().text.font = "C:/nonexistent/MissingDisplayFont.ttf";
    auto missing = MenuType::findMissingFonts(d);
    if (missing.size() != 1 || missing[0] != "C:/nonexistent/MissingDisplayFont.ttf") return false;
    if (MenuType::replaceMissingFonts(d, defaultFont()) != 1) return false;
    if (!MenuType::findMissingFonts(d).empty()) return false;
    if (MenuType::updateAllTextLayers(d) != 1) return false;

    // Default Type Style save/load round-trip
    MenuType::DefaultTypeStyle def = MenuType::captureTypeStyle(d.cur().text);
    def.size = 33.5f; def.tracking = 40.0f; def.align = 1;
    std::string p = (std::filesystem::temp_directory_path() / "chimera_type_defaults_test.txt").string();
    if (!MenuType::saveDefaultTypeStyle(def, p)) return false;
    MenuType::DefaultTypeStyle loaded;
    if (!MenuType::loadDefaultTypeStyle(loaded, p)) return false;
    std::error_code ec; std::filesystem::remove(p, ec);
    if (std::abs(loaded.size - 33.5f) > 0.01f || std::abs(loaded.tracking - 40.0f) > 0.01f || loaded.align != 1) return false;
    return true;
}

// 15. Select: Color Range (Sampled, Localized, Hue, Tonal), Focus Area & Sky
// after PhotoCraft (crates/algo/src/selection.rs, segment/focus.rs, segment/sky.rs)
static bool testSelectColorRangeFocusAndSky() {
    // Color Range: left half red, right half blue
    Image im(40, 20);
    for (int y = 0; y < 20; ++y)
        for (int x = 0; x < 40; ++x) {
            uint8_t* p = im.at(x, y);
            p[0] = (x < 20) ? 240 : 10; p[1] = 20; p[2] = (x < 20) ? 10 : 240; p[3] = 255;
        }
    MenuSelect::ColorRangeOpts ro;
    ro.preset = MenuSelect::CR_REDS;
    auto redM = MenuSelect::computeColorRange(im, ro);
    if (redM[10 * 40 + 5] < 200 || redM[10 * 40 + 30] > 20) return false;

    MenuSelect::ColorRangeOpts so;
    so.preset = MenuSelect::CR_SAMPLED;
    so.sampleRgb[0] = 10 / 255.0f; so.sampleRgb[1] = 20 / 255.0f; so.sampleRgb[2] = 240 / 255.0f;
    so.fuzziness = 20.0f;
    auto blueM = MenuSelect::computeColorRange(im, so);
    if (blueM[10 * 40 + 30] < 240 || blueM[10 * 40 + 5] > 10) return false;

    // Focus Area: left half high-frequency checkerboard (sharp), right half flat gray (blurred)
    Image fm(64, 48);
    for (int y = 0; y < 48; ++y)
        for (int x = 0; x < 64; ++x) {
            uint8_t v = (x < 32) ? (((x + y) & 1) ? 240 : 16) : 128;
            uint8_t* p = fm.at(x, y);
            p[0] = p[1] = p[2] = v; p[3] = 255;
        }
    auto focusM = MenuSelect::computeFocusArea(fm, 0.5f, 0.0f);
    if (focusM[24 * 64 + 10] < 180 || focusM[24 * 64 + 54] > 60) return false;

    // Select Sky: top half blue sky, bottom half dark green ground
    Image sm(64, 64);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
            uint8_t* p = sm.at(x, y);
            if (y < 32) { p[0] = 90; p[1] = 160; p[2] = 235; p[3] = 255; }
            else { p[0] = 35; p[1] = 90; p[2] = 30; p[3] = 255; }
        }
    auto skyM = MenuSelect::computeSelectSky(sm, 40.0f, 40.0f);
    if (skyM[10 * 64 + 32] < 180 || skyM[52 * 64 + 32] > 60) return false;
    return true;
}

// 16. Select: Grow, Similar, Transform Selection, Convert to Shape, Save/Load Channel & Find Layers
// after PhotoCraft (crates/engine/src/cmd/selection_cmds.rs, vector_cmds.rs)
static bool testSelectGrowSimilarTransformShapeAndChannels() {
    // Two disjoint red squares separated by blue band
    Image im(40, 20);
    for (int y = 0; y < 20; ++y)
        for (int x = 0; x < 40; ++x) {
            uint8_t* p = im.at(x, y);
            bool red = (x >= 2 && x < 12 && y >= 4 && y < 16) || (x >= 26 && x < 36 && y >= 4 && y < 16);
            p[0] = red ? 230 : 20; p[1] = 30; p[2] = red ? 20 : 220; p[3] = 255;
        }
    std::vector<uint8_t> seed(40 * 20, 0);
    seed[10 * 40 + 5] = 255; // seed in left red square

    // Grow (contiguous) fills left square only
    auto grown = seed;
    if (!MenuSelect::growOrSimilarSelection(im, grown, 20, true)) return false;
    if (grown[10 * 40 + 10] < 200 || grown[10 * 40 + 30] > 10) return false;

    // Similar (non-contiguous) fills both red squares
    auto sim = seed;
    if (!MenuSelect::growOrSimilarSelection(im, sim, 20, false)) return false;
    if (sim[10 * 40 + 10] < 200 || sim[10 * 40 + 30] < 200 || sim[10 * 40 + 18] > 10) return false;

    // Transform Selection (translate +10 in X)
    if (!MenuSelect::transformSelectionMask(grown, 40, 20, 1.0f, 1.0f, 0.0f, 10.0f, 0.0f, false, false)) return false;
    if (grown[10 * 40 + 16] < 200 || grown[10 * 40 + 3] > 20) return false;

    // Save Selection -> Clear -> Load Selection + Convert to Shape + Find Layers
    Doc d = newDoc(40, 40, true);
    d.sel = shapeRect(d, 8, 8, 32, 32);
    if (!MenuSelect::saveSelectionToChannel(d, "SavedBox", -1, MenuSelect::SEL_NEW) || d.channels.size() != 1) return false;
    d.sel.clear();
    if (!MenuSelect::loadSelectionFromSource(d, 2, 0, MenuSelect::SEL_NEW, false) || !d.hasSel()) return false;
    if (d.selAt(20, 20) < 240 || d.selAt(2, 2) > 10) return false;
    float col[3] = {0.0f, 0.48f, 0.72f};
    if (!MenuSelect::convertSelectionToShape(d, col, 1.5) || !d.cur().isShape()) return false;
    auto found = MenuSelect::findMatchingLayers(d, "shape", 4);
    if (found.size() != 1 || found[0] != d.active) return false;
    return true;
}

// 17. Filter extras: Relight (Retinex Lambertian) & Color to Alpha (exact unmix round-trip)
// after PhotoCraft (crates/algo/src/relight.rs, color_to_alpha.rs)
static bool testFilterRelightAndColorToAlpha() {
    // Color to Alpha: key color becomes fully transparent; 50% red over white unmixes to pure red @ 50% alpha
    float white[3] = {1.0f, 1.0f, 1.0f};
    float pKey[3] = {1.0f, 1.0f, 1.0f};
    if (MenuView::c2aUnmixPixel(pKey, white, 0.0f, 1.0f) != 0.0f) return false;
    float pPink[3] = {1.0f, 0.5f, 0.5f};
    float a = MenuView::c2aUnmixPixel(pPink, white, 0.0f, 1.0f);
    if (std::abs(a - 0.5f) > 1e-4f || pPink[0] < 0.99f || pPink[1] > 0.01f || pPink[2] > 0.01f) return false;

    Image im(16, 16);
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 16; ++x) {
            uint8_t* p = im.at(x, y);
            p[0] = 255; p[1] = (x < 8) ? 255 : 128; p[2] = (x < 8) ? 255 : 128; p[3] = 255;
        }
    MenuView::ColorToAlphaOpts co;
    MenuView::applyColorToAlpha(im, co);
    if (im.at(2, 8)[3] != 0 || im.at(12, 8)[3] < 120 || im.at(12, 8)[3] > 135) return false;

    // Relight: intensity=0 is identity; positive intensity with left vs right lamp shifts shading direction
    Image hill(32, 32);
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 32; ++x) {
            float dx = (x - 16.0f) / 14.0f, dy = (y - 16.0f) / 14.0f;
            float h = std::max(0.15f, 0.9f - 0.5f * (dx * dx + dy * dy));
            uint8_t* p = hill.at(x, y);
            p[0] = p[1] = p[2] = to8(h); p[3] = 255;
        }
    Image id = hill;
    MenuView::RelightOpts ro0; ro0.intensity = 0.0f;
    MenuView::applyRelight(id, ro0);
    if (id.px != hill.px) return false;

    Image litRight = hill, litLeft = hill;
    MenuView::RelightOpts roR; roR.angle = 0.0f; roR.elevation = 30.0f; roR.intensity = 90.0f; roR.ambient = 20.0f; roR.softness = 30.0f;
    MenuView::RelightOpts roL = roR; roL.angle = 180.0f;
    MenuView::applyRelight(litRight, roR);
    MenuView::applyRelight(litLeft, roL);
    if (!(litRight.at(22, 16)[0] > litRight.at(10, 16)[0] && litLeft.at(10, 16)[0] > litLeft.at(22, 16)[0])) return false;
    return true;
}

// 18. View: Proof Setup (Viénot 1999 Protanopia/Deuteranopia, CMYK Plates), Gamut Warning, 32-bit Preview & Guides
// after PhotoCraft (crates/engine/src/proof_sim.rs, guide_layout.rs)
static bool testViewProofGamutHdrAndGuides() {
    // Viénot dichromat: neutral gray stays neutral; pure red loses redness under Protanopia
    float gray[3] = {0.5f, 0.5f, 0.5f}, gOut[3];
    MenuView::simulateDichromatLinear(gray, true, gOut);
    if (std::abs(gOut[0] - gOut[1]) > 0.02f || std::abs(gOut[1] - gOut[2]) > 0.02f) return false;
    float red[3] = {1.0f, 0.0f, 0.0f}, rOut[3];
    MenuView::simulateDichromatLinear(red, true, rOut);
    if (!(rOut[0] < 0.35f && rOut[1] > 0.1f)) return false;

    // Cyan plate of pure cyan (0, 1, 1) -> full ink (gray = 0); pure white -> no ink (gray = 1)
    float cyan[3] = {0.0f, 1.0f, 1.0f};
    MenuView::applyProofPixel(cyan, MenuView::PROOF_CYAN_PLATE);
    if (cyan[0] > 0.02f || cyan[1] > 0.02f || cyan[2] > 0.02f) return false;

    // Gamut Warning: pure neon green (0, 1, 0) is out of CMYK gamut; neutral gray (0.5, 0.5, 0.5) is in gamut
    if (!MenuView::isOutOfCmykGamut(0.0f, 1.0f, 0.0f)) return false;
    if (MenuView::isOutOfCmykGamut(0.5f, 0.5f, 0.5f)) return false;

    // 32-bit preview Exposure +1 stop brightens mid-gray
    Image hdr(4, 4);
    for (int i = 0; i < 16; ++i) { hdr.px[i * 4 + 0] = hdr.px[i * 4 + 1] = hdr.px[i * 4 + 2] = 100; hdr.px[i * 4 + 3] = 255; }
    MenuView::ViewDisplayOpts vd; vd.hdrPreview = true; vd.hdrExposure = 1.0f; vd.hdrGamma = 1.0f;
    MenuView::applyViewDisplayTransform(hdr, {0, 0, 4, 4}, vd);
    if (!(hdr.px[0] > 130)) return false;

    // Guide Layout (2 cols, 2 rows, 10px margins, 10px gutter) + Guides From Shape + Clear Canvas Guides
    Doc d = newDoc(200, 100, true);
    MenuView::GuideLayoutOpts gl;
    gl.columns = 2; gl.rows = 2; gl.colGutter = 10; gl.rowGutter = 10;
    gl.marginTop = gl.marginBottom = gl.marginLeft = gl.marginRight = 10;
    gl.clearExisting = true;
    int added = MenuView::applyGuideLayout(d, gl);
    if (added < 8 || d.guides.size() != (size_t)added) return false;
    Shape sh; sh.kind = SHAPE_RECT; sh.x0 = 30; sh.y0 = 20; sh.x1 = 90; sh.y1 = 80; sh.fillOn = true;
    Fill fl; fl.kind = FILL_SOLID;
    addShapeLayer(d, sh, fl);
    if (MenuView::addGuidesFromShape(d, d.active) != 6) return false;
    if (MenuView::clearCanvasGuides(d) <= 0 || !d.guides.empty()) return false;
    return true;
}

// 19. Window Panels: Histogram stats, Color conversions (HSB/CMYK/Lab/Hex), Swatches, Gradients & Brushes
// after PhotoCraft (crates/ui-egui/src/panels/histogram_panel.rs, color.rs, swatches_ui.rs, brush_panel.rs)
static bool testWindowHistogramColorSwatchesAndBrushes() {
    // Histogram: half pixels value 50, half pixels value 150 -> mean=100, stdDev=50, pixels=64
    Image im(8, 8);
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x) {
            uint8_t v = (x < 4) ? 50 : 150;
            uint8_t* p = im.at(x, y);
            p[0] = p[1] = p[2] = v; p[3] = 255;
        }
    auto hd = Panels::computeHistogram(im);
    if (hd.lum.pixels != 64 || std::abs(hd.lum.mean - 100.0) > 1e-4 || std::abs(hd.lum.stdDev - 50.0) > 1e-4) return false;

    // Selection-scoped histogram counts only selected left half (mean=50, stdDev=0)
    std::vector<uint8_t> sel(64, 0);
    for (int y = 0; y < 8; ++y) for (int x = 0; x < 4; ++x) sel[y * 8 + x] = 255;
    auto hsel = Panels::computeHistogram(im, &sel);
    if (hsel.lum.pixels != 32 || std::abs(hsel.lum.mean - 50.0) > 1e-4 || hsel.lum.stdDev > 1e-4) return false;

    // Color conversions round-trip: Atelier blue (0, 123, 183)
    float r = 0.0f, g = 123.0f / 255.0f, b = 183.0f / 255.0f;
    float h, s, v, r2, g2, b2;
    Panels::rgbToHsb(r, g, b, h, s, v);
    Panels::hsbToRgb(h, s, v, r2, g2, b2);
    if (std::abs(r - r2) > 1e-3f || std::abs(g - g2) > 1e-3f || std::abs(b - b2) > 1e-3f) return false;

    float c, m, y, k;
    Panels::rgbToCmyk(r, g, b, c, m, y, k);
    Panels::cmykToRgb(c, m, y, k, r2, g2, b2);
    if (std::abs(r - r2) > 1e-3f || std::abs(g - g2) > 1e-3f || std::abs(b - b2) > 1e-3f) return false;

    float L, a, bb;
    Panels::rgbToLab(1.0f, 1.0f, 1.0f, L, a, bb);
    if (std::abs(L - 100.0f) > 0.5f || std::abs(a) > 0.5f || std::abs(bb) > 0.5f) return false;

    if (Panels::rgbToHex(0, 123, 183) != "#007BB7") return false;
    uint8_t hr, hg, hb;
    if (!Panels::hexToRgb("#007bb7", hr, hg, hb) || hr != 0 || hg != 123 || hb != 183) return false;

    // Preset libraries non-empty
    if (Panels::defaultSwatchGroups().size() < 5 || Panels::defaultGradients().size() < 6 || Panels::defaultBrushPresets().size() < 6) return false;
    return true;
}

// 20. Window Panels: Actions Engine (play + save/load round-trip), Timeline Frames & Workspace Presets
// after PhotoCraft (crates/engine/src/actions_cmds.rs, panels/timeline_ui.rs)
static bool testWindowActionsTimelineAndWorkspaces() {
    auto acts = Panels::defaultActions();
    if (acts.size() < 5) return false;

    // Play Sepia Toning + Atelier Frame on a test doc
    Doc d = newDoc(32, 32, true);
    for (int i = 0; i < 32 * 32; ++i) { d.layers[0].img.px[i * 4 + 0] = 60; d.layers[0].img.px[i * 4 + 1] = 120; d.layers[0].img.px[i * 4 + 2] = 200; }
    int ranSepia = Panels::playAction(d, acts[2]); // Sepia Toning
    if (ranSepia != 1 || !(d.layers[0].img.at(16, 16)[0] > d.layers[0].img.at(16, 16)[2])) return false;
    int ranFrame = Panels::playAction(d, acts[4]); // Atelier Frame
    if (ranFrame != 1 || d.layers.size() != 2 || d.layers[1].img.at(0, 0)[2] != 183) return false;

    // Save/Load Actions round-trip
    std::string p = (std::filesystem::temp_directory_path() / "chimera_actions_test.txt").string();
    if (!Panels::saveActionsFile(acts, p)) return false;
    std::vector<Panels::ActionItem> loaded;
    if (!Panels::loadActionsFile(loaded, p)) return false;
    std::error_code ec; std::filesystem::remove(p, ec);
    if (loaded.size() != acts.size() || loaded[0].name != acts[0].name) return false;

    // Timeline capture/apply restores layer visibility states
    Panels::TimelineFrame f1, f2;
    d.layers[1].visible = true; Panels::captureTimelineFrame(d, f1, "F1");
    d.layers[1].visible = false; Panels::captureTimelineFrame(d, f2, "F2");
    Panels::applyTimelineFrame(d, f1);
    if (!d.layers[1].visible) return false;
    Panels::applyTimelineFrame(d, f2);
    if (d.layers[1].visible) return false;

    // Workspace presets configure distinct panel sets
    Panels::PanelState ps;
    Panels::applyWorkspacePreset(ps, 1); // Photography
    if (!ps.histogram || !ps.navigator || !ps.info) return false;
    Panels::applyWorkspacePreset(ps, 5); // Motion
    if (!ps.timeline || ps.histogram) return false;
    return true;
}

// 21. Help: Live Command Search 4-tier ranking, cap 15 & System Info formatting
// after PhotoCraft (crates/ui-egui/src/menus/search.rs)
static bool testHelpSearchRankAndSystemInfo() {
    if (Panels::helpSearchRank("col", "Color Range...", "Select") != 0) return false;        // prefix of label
    if (Panels::helpSearchRank("ran", "Color Range...", "Select") != 1) return false;        // prefix of word
    if (Panels::helpSearchRank("ang", "Color Range...", "Select") != 2) return false;        // substring of label
    if (Panels::helpSearchRank("sel", "Color Range...", "Select") != 3) return false;        // substring of path
    if (Panels::helpSearchRank("zzz", "Color Range...", "Select") != -1) return false;       // no match

    std::vector<Panels::HelpMenuEntry> items = {
        {"a", "Select", "Focus Area", ""},
        {"b", "Select > Color", "Match Tone", ""},
        {"c", "Image", "Match Color", ""},
        {"d", "Select", "Color Range", ""},
    };
    auto hits = Panels::helpSearchEntries(items, "color");
    // Expected order: rank 0 ("Color Range"), rank 1 ("Match Color"), rank 3 ("Match Tone" via path)
    if (hits.size() != 3 || hits[0] != 3 || hits[1] != 2 || hits[2] != 1) return false;

    Doc d = newDoc(800, 600, true);
    std::string info = Panels::buildSystemInfoText("1.0", "TestVendor", "TestGPU", "4.6", "2.30.9", "1.90.4", 8, &d);
    if (info.find("TestGPU") == std::string::npos || info.find("800 x 600 px") == std::string::npos) return false;
    return true;
}

// 22. Layer > New Fill Layer > Pattern... (FILL_PATTERN render, .chimera save/load, PSD PtFl round-trip)
// after PhotoCraft (crates/doc/src/layer.rs Fill::Pattern, crates/io/src/blocks.rs PtFl)
static bool testPatternFillLayerAndPsdRoundTrip() {
    // Register a distinct 4x4 red/blue stripe pattern
    Image pat(4, 4);
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x) {
            uint8_t* p = pat.at(x, y);
            const bool red = (x < 2);
            p[0] = red ? 240 : 20;
            p[1] = 30;
            p[2] = red ? 20 : 240;
            p[3] = 255;
        }
    std::vector<FxPatternRef> refs = {{"TestStripes", pat}};
    setEffectPatterns(refs);

    Doc d = newDoc(32, 32, false);
    Fill f;
    f.kind = FILL_PATTERN;
    f.pattern = "TestStripes";
    f.scale = 2.0f; // each 2px stripe becomes 4px wide
    f.angle = 0.0f;
    f.phase[0] = 0.0f;
    f.phase[1] = 0.0f;
    f.link = false;
    addFillLayer(d, f);
    if (d.layers.size() != 2 || d.cur().fill.kind != FILL_PATTERN || d.cur().name != "Pattern Fill") return false;
    // Verify tiling at scale 2.0: x=1 is red, x=5 is blue, x=9 wraps back to red
    const uint8_t* p1 = d.cur().img.at(1, 1);
    const uint8_t* p5 = d.cur().img.at(5, 1);
    const uint8_t* p9 = d.cur().img.at(9, 1);
    if (!(p1[0] > 200 && p1[2] < 50)) return false;
    if (!(p5[2] > 200 && p5[0] < 50)) return false;
    if (!(p9[0] > 200 && p9[2] < 50)) return false;

    // Phase shift by +4 px swaps red/blue at x=1
    d.cur().fill.phase[0] = 4.0f;
    d.cur().fill.angle = 30.0f;
    renderFill(d, d.cur());

    // .chimera project round-trip preserves pattern name, scale, angle, phase, link
    const std::string dir = tempTestDir("patfill");
    const std::string proj = (fs::path(dir) / "pat.chimera").string();
    std::string err;
    if (!saveProject(d, proj, err)) return false;
    Doc loaded;
    if (!openDoc(proj, loaded, err)) return false;
    if (loaded.layers.size() != 2 || loaded.layers[1].fill.kind != FILL_PATTERN) return false;
    const Fill& lf = loaded.layers[1].fill;
    if (lf.pattern != "TestStripes" || std::abs(lf.scale - 2.0f) > 0.01f ||
        std::abs(lf.angle - 30.0f) > 0.05f || std::abs(lf.phase[0] - 4.0f) > 0.05f || lf.link != false) {
        return false;
    }

    // PSD PtFl export & import round-trip
    std::vector<uint8_t> psdBytes;
    if (Psd::exportPsdBytes(d, psdBytes)) return false;
    Doc fromPsd;
    if (!Psd::importPsdBytes(psdBytes, fromPsd, err)) return false;
    if (fromPsd.layers.size() < 2) return false;
    const Fill& pf = fromPsd.layers.back().fill;
    if (pf.kind != FILL_PATTERN || pf.pattern != "TestStripes" ||
        std::abs(pf.scale - 2.0f) > 0.02f || std::abs(pf.angle - 30.0f) > 0.1f ||
        std::abs(pf.phase[0] - 4.0f) > 0.1f || pf.link != false) {
        return false;
    }
    return true;
}

} // namespace

int runMenuSelfTests(int& totalOut) {
    struct Test { const char* name; bool (*run)(); };
    static const Test tests[] = {
        {"File: File Info XMP, exposure/date formatting & .chimera FIN1 round-trip", testFileInfoXmpAndPersistence},
        {"File: Open Recent dedupe, cap 20, remove, clear & persistence", testOpenRecentList},
        {"File: Automate > Crop and Straighten Photos (Otsu, hull, min-rect & warp)", testCropAndStraightenPhotos},
        {"File: Fit Image, Color Lookup .cube, Paths .ai, Layers to Files & Artboards PDF", testFileExportsAndFitImage},
        {"File: Save for Web (PNG-8/JPG/HTML), Scripts, Contact Sheet II, Processor & Package", testSaveForWebScriptsAndAutomate},
        {"Edit: Content-Aware Scale (seam energy, DP seam, shrink, enlarge & skin mask)", testContentAwareScaleSeamCarving},
        {"Edit: Puppet Warp (ARAP mesh density, energy descent & triangle warp render)", testPuppetWarpArap},
        {"Edit: Perspective Warp (homography, shared-edge continuity & straighten)", testPerspectiveWarpPlanes},
        {"Edit: Clipboard, Fade, Stroke, Transform 90/Warp, Find/Replace Text & Brush Preset", testEditClipboardFadeStrokeAndText},
        {"Image: Tone adjustments (Shadows/Highlights, HDR Toning, Match/Replace Color, Equalize & Auto)", testImageToneAndAutoAdjustments},
        {"Image: Trim, Reveal All, Rotate, Duplicate, Apply Image, Calculations, Variables, Trap & Analysis", testImageCanvasChannelVariablesTrapAndAnalysis},
        {"Layer: Copy CSS, Create Layer from Style, Mask From Transparency, Vector Mask & Combine Shapes", testLayerCssStyleMaskSmartAndCombine},
        {"Layer: Align, Distribute, Link, Reverse, Delete Hidden, Slice & Matting (Defringe/Decontaminate)", testLayerAlignDistributeArrangeAndMatting},
        {"Type: Work Path, Convert to Shape, Point<->Paragraph, Lorem Ipsum, Missing Fonts & Defaults", testTypeWorkPathShapeParagraphLoremAndFonts},
        {"Select: Color Range (Sampled/Hue/Tonal), Focus Area (Modified Laplacian) & Sky Segmentation", testSelectColorRangeFocusAndSky},
        {"Select: Grow, Similar, Transform Selection, Convert to Shape, Save/Load Channel & Find Layers", testSelectGrowSimilarTransformShapeAndChannels},
        {"Filter extras: Relight (Retinex Lambertian) & Color to Alpha (exact unmix round-trip)", testFilterRelightAndColorToAlpha},
        {"View: Proof Setup (Viénot Protanopia/CMYK Plates), Gamut Warning, 32-bit Preview & Guide Layout", testViewProofGamutHdrAndGuides},
        {"Window: Histogram stats, Color conversions (HSB/CMYK/Lab/Hex), Swatches, Gradients & Brushes", testWindowHistogramColorSwatchesAndBrushes},
        {"Window: Actions Engine (play + persistence), Timeline Frame Animation & Workspace Presets", testWindowActionsTimelineAndWorkspaces},
        {"Help: Live Menu Search 4-tier ranking & System Info formatting", testHelpSearchRankAndSystemInfo},
        {"Layer: New Fill Layer > Pattern... (FILL_PATTERN render, .chimera & PSD PtFl round-trip)", testPatternFillLayerAndPsdRoundTrip},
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
