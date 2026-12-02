// Chimera - File menu commands and algorithms ported from PhotoCraft:
// File Info (XMP), Open Recent, New from Clipboard, Crop and Straighten Photos,
// Fit Image, Contact Sheet II, Export (As, Save for Web, Layers to Files, Artboards to PDF,
// Color Lookup Tables .cube, Paths to Illustrator .ai), Scripts (Delete All Empty Layers,
// Flatten All Layer Effects, Flatten All Masks, Load Files into Stack, Image Processor),
// and Package.
// after PhotoCraft (crates/engine/src/cmd/file_cmds/*, automate_cmds.rs, artboard_cmds.rs,
//                   print_cmds.rs, web_cmds/*, extra_cmds.rs, crates/algo/src/scancrop.rs)
#pragma once
#include "doc.h"
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace MenuFile {

// ---------- File Info (XMP), after PhotoCraft (crates/engine/src/cmd/file_cmds/info.rs) ----------
std::string xmlEscape(const std::string& s);
std::string xmlUnescape(const std::string& s);
FileInfo readFileInfoXmp(const std::string& xmp);
std::string writeFileInfoXmp(const FileInfo& info);
std::string exposureText(double seconds);
std::string dateText(const std::string& raw);

// ---------- Open Recent, after PhotoCraft (crates/ui-egui/src/menus.rs open_recent_tests) ----------
struct RecentFiles {
    std::vector<std::string> items;
    size_t cap = 20;
    void push(const std::string& path);
    bool remove(const std::string& path);
    void clear();
    bool load(const std::string& cfgPath);
    bool save(const std::string& cfgPath) const;
};

// ---------- New from Clipboard (Win32 CF_DIB / CF_DIBV5) ----------
bool readClipboardImage(Image& out, std::string& err);

// ---------- Automate > Crop and Straighten Photos, after PhotoCraft (crates/algo/src/scancrop.rs) ----------
struct FoundPhoto {
    double center[2] = {0.0, 0.0};
    double width = 0.0;
    double height = 0.0;
    double angle = 0.0;   // degrees, -45..=45
    double area = 0.0;
    std::array<std::array<double, 2>, 4> corners() const;
};
std::vector<FoundPhoto> findScannedPhotos(int w, int h, const std::vector<std::array<float, 4>>& rgba);
std::vector<Doc> cropAndStraightenDoc(const Doc& src, std::string& err);

// ---------- Automate > Fit Image, after PhotoCraft (crates/engine/src/cmd/file_cmds/processing.rs fit_image) ----------
bool fitImageDoc(Doc& d, int maxW, int maxH, bool dontEnlarge, int& outW, int& outH);

// ---------- Automate > Contact Sheet II, after PhotoCraft (crates/engine/src/cmd/automate_cmds.rs contact_sheet) ----------
struct ContactSheetOpts {
    int widthPx = 1200;
    int heightPx = 1500;
    float dpi = 150.0f;
    int columns = 4;
    int rows = 5;
    bool autoSpacing = true;
    int hSpacingPx = 16;
    int vSpacingPx = 16;
    bool acrossFirst = true;
    bool rotateForBestFit = false;
    bool caption = true;
    float fontSize = 18.0f;
    bool flatten = false;
};
double unitsToPx(double v, const std::string& unit, double dpi);
std::vector<Doc> buildContactSheet(const std::vector<std::string>& files, const ContactSheetOpts& opts,
                                   std::vector<std::string>& errors);

// ---------- Export > Layers to Files, after PhotoCraft (crates/engine/src/cmd/file_cmds/export.rs) ----------
struct LayerExportOpts {
    std::string dir;
    std::string format = "png";   // png, jpg, bmp, tga, tif, qoi, psd
    std::string prefix;
    bool visibleOnly = true;
    bool trim = false;
    int jpgQuality = 90;
};
struct SkippedLayer {
    int index = -1;
    std::string name;
    std::string reason;
};
struct LayerExportReport {
    std::vector<std::string> files;
    std::vector<SkippedLayer> skipped;
};
bool exportLayersToFiles(const Doc& d, const LayerExportOpts& opts, LayerExportReport& report, std::string& err);

// ---------- Export > Artboards to Files & PDF, after PhotoCraft (crates/engine/src/cmd/artboard_cmds.rs) ----------
struct ArtboardExportOpts {
    std::string dir;
    std::string format = "png";   // png, jpg, bmp, tga, tif, qoi, psd
    std::string prefix;           // "" = none; otherwise "<prefix>_<i:04>_<name>.<ext>"
    bool useDocPrefix = false;    // when prefix is empty and useDocPrefix is true, derive prefix from doc.path stem
    int jpgQuality = 90;
    std::vector<int> indices;     // empty = all artboards, top of Layers panel first
};
bool exportArtboardsToFiles(const Doc& d, const ArtboardExportOpts& opts, std::vector<std::string>& outFiles, std::string& err);

struct PdfPage {
    int w = 0, h = 0;
    float dpi = 72.0f;
    std::vector<uint8_t> jpeg;
};
std::vector<uint8_t> rasterPdf(const std::vector<PdfPage>& pages);
bool exportArtboardsToPdf(const Doc& d, const std::string& path, int jpgQuality, int& pageCount, std::string& err,
                          const std::vector<int>& indices = {});

// ---------- Export > Color Lookup Tables (.cube), after PhotoCraft (crates/engine/src/cmd/file_cmds/export.rs bake_cube) ----------
bool bakeCubeLut(const Doc& d, int gridSize, const std::string& title, std::string& outCube, int& layerCount, std::string& err);

// ---------- Export > Paths to Illustrator (.ai), after PhotoCraft (crates/engine/src/cmd/print_cmds.rs paths_to_ai) ----------
bool pathsToAi(const Doc& d, const std::string& which, std::string& outAi, int& pathCount, std::string& err);

// ---------- Export > Export As & Save for Web (Legacy), after PhotoCraft (crates/engine/src/cmd/web_cmds/*) ----------
struct SaveForWebOpts {
    int format = 0;       // 0 = PNG-24, 1 = PNG-8, 2 = JPEG, 3 = BMP, 4 = TGA
    int quality = 80;     // JPEG quality 1..100
    int colors = 256;     // PNG-8 palette size 2..256
    bool dither = true;   // PNG-8 Floyd-Steinberg dither
    bool transparency = true;
    uint8_t matte[3] = {255, 255, 255};
    float scalePct = 100.0f;   // 1..400
    bool exportHtml = false;
};
struct SaveForWebResult {
    std::vector<uint8_t> bytes;
    Image preview;
    int outW = 0, outH = 0;
};
Image quantizeMedianCut(const Image& src, int maxColors, bool dither);
std::string htmlSliceTable(const std::string& title, int w, int h,
                           const std::vector<std::pair<Rect, std::string>>& cells);
bool saveForWebEncode(const Doc& d, const SaveForWebOpts& opts, SaveForWebResult& res, std::string& err);
bool exportDocAs(const Doc& d, const std::string& path, float scalePct, int jpgQuality, std::string& err);

// ---------- Scripts, after PhotoCraft (crates/engine/src/cmd/file_cmds/processing.rs & extra_cmds.rs) ----------
int deleteAllEmptyLayers(Doc& d);
int flattenAllLayerEffects(Doc& d);
int flattenAllMasks(Doc& d, int& skipped);
bool loadFilesIntoStack(const std::vector<std::string>& paths, bool align, bool makeSmart, Doc& out, std::string& err);

struct ImageProcessorOpts {
    std::vector<std::string> inputPaths;
    std::string outputDir;
    std::string format = "jpg";   // jpg, png, tif, psd, bmp, tga
    int jpgQuality = 88;
    bool resize = false;
    int maxW = 1920, maxH = 1080;
};
struct ImageProcessorReport {
    std::vector<std::string> files;
    std::vector<std::string> errors;
};
ImageProcessorReport runImageProcessor(const ImageProcessorOpts& opts);

// ---------- Package, after PhotoCraft (crates/engine/src/cmd/print_cmds.rs package) ----------
struct PackageReport {
    std::string projectPath;
    std::vector<std::string> copiedLinks;
    std::vector<std::string> missingLinks;
};
bool packageDocument(const Doc& d, const std::string& folder, PackageReport& report, std::string& err);

// Helper: list image files in a folder
std::vector<std::string> listImagesInFolder(const std::string& dir, bool recursive = false);
std::string sanitizeFilename(const std::string& s);

} // namespace MenuFile
