// Chimera - Menu & Panel parity self-tests ported from PhotoCraft.
// Covers: File, Edit, Image, Layer, Type, Select, Filter extras, View, Window/Panels, Help.
#include "doc.h"
#include "ops.h"
#include "filters.h"
#include "lutfile.h"
#include "menu_file.h"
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

} // namespace

int runMenuSelfTests(int& totalOut) {
    struct Test { const char* name; bool (*run)(); };
    static const Test tests[] = {
        {"File: File Info XMP, exposure/date formatting & .chimera FIN1 round-trip", testFileInfoXmpAndPersistence},
        {"File: Open Recent dedupe, cap 20, remove, clear & persistence", testOpenRecentList},
        {"File: Automate > Crop and Straighten Photos (Otsu, hull, min-rect & warp)", testCropAndStraightenPhotos},
        {"File: Fit Image, Color Lookup .cube, Paths .ai, Layers to Files & Artboards PDF", testFileExportsAndFitImage},
        {"File: Save for Web (PNG-8/JPG/HTML), Scripts, Contact Sheet II, Processor & Package", testSaveForWebScriptsAndAutomate},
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
