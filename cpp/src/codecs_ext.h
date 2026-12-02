// Chimera - Additional image codecs ported from PhotoCraft (MIT OR Apache-2.0):
// TIFF with Photoshop layers (crates/psd/src/tiff.rs, crates/io/src/tiff_layers.rs, crates/codecs/src/codecs/tiff.rs),
// OpenEXR (crates/io/src/exr_native.rs, crates/codecs/src/codecs/exr.rs), Radiance HDR, and extra flat codecs.
#pragma once

#include "doc.h"
#include "psd.h"
#include <cstdint>
#include <string>
#include <vector>

namespace Codecs {

// ---- TIFF + Layered TIFF (after PhotoCraft crates/psd/src/tiff.rs, crates/io/src/tiff_layers.rs) ----

enum class TiffByteOrder { Big, Little };

enum class TiffCompression : uint16_t {
    None = 1,
    Lzw = 5,
    Deflate = 8,
    PackBits = 32773,
    OldDeflate = 32946,
};

struct TiffExportOptions {
    bool layered = true;
    TiffByteOrder byteOrder = TiffByteOrder::Big; // Big-endian keeps 37724/34377 lossless; Little-endian transcodes
    TiffCompression compression = TiffCompression::Deflate;
    bool predictor = true;
};

// Photoshop Tag 37724 (ImageSourceData) & Tag 34377 (ImageResources) byte-order transcoding
// after PhotoCraft (crates/psd/src/tiff.rs & crates/psd/src/tiff/transcode.rs)
struct ImageSourceData {
    Psd::Version version = Psd::Version::Psd;
    TiffByteOrder byteOrder = TiffByteOrder::Big;
    std::optional<Psd::LayerInfo> layerInfo;
    std::array<uint8_t, 4> layerInfoKey = {'L', 'a', 'y', 'r'};
    std::optional<Psd::GlobalLayerMask> globalLayerMask;
    std::vector<Psd::TaggedBlock> globalBlocks;
    std::vector<uint8_t> trailing;

    static Psd::Error fromBytes(const uint8_t* data, size_t len, ImageSourceData& out, std::vector<std::string>* warnings = nullptr);
    Psd::Error toBytes(TiffByteOrder order, std::vector<uint8_t>& out, std::vector<std::string>* warnings = nullptr) const;
    static ImageSourceData fromPsd(const Psd::PsdFile& file);
    Psd::PsdFile intoPsd(const Psd::Header& header, std::vector<Psd::ImageResource> resources, Psd::ImageData imageData) const;
};

Psd::Error tiffResourcesFromBytes(const uint8_t* data, size_t len, std::vector<Psd::ImageResource>& out, std::vector<std::string>* warnings = nullptr);
Psd::Error tiffResourcesToBytes(const std::vector<Psd::ImageResource>& resources, TiffByteOrder order, std::vector<uint8_t>& out, std::vector<std::string>* warnings = nullptr);

bool isTiffPath(const std::string& path);
bool importTiffBytes(const std::vector<uint8_t>& bytes, Doc& out, std::string& err, std::vector<std::string>* warnings = nullptr);
bool loadTiffDoc(const std::string& path, Doc& out, std::string& err, std::vector<std::string>* warnings = nullptr);
bool loadTiffFlatImage(const std::string& path, Image& out, std::string& err);
bool exportTiffBytes(const Doc& doc, std::vector<uint8_t>& out, std::string& err, const TiffExportOptions& opts = {}, std::vector<std::string>* warnings = nullptr);
bool saveTiffDoc(const Doc& doc, const std::string& path, std::string& err, const TiffExportOptions& opts = {}, std::vector<std::string>* warnings = nullptr);

// ---- OpenEXR (.exr) (after PhotoCraft crates/io/src/exr_native.rs, crates/codecs/src/codecs/exr.rs, exr_stream.rs) ----

enum class ExrCompression : uint8_t {
    None = 0,
    Rle = 1,
    Zips = 2,
    Zip = 3,
};

struct ExrExportOptions {
    ExrCompression compression = ExrCompression::Zip;
    bool useHalf = true; // true = 16-bit HALF, false = 32-bit FLOAT
};

bool isExrPath(const std::string& path);
bool importExrBytes(const std::vector<uint8_t>& bytes, Doc& out, std::string& err, std::vector<std::string>* warnings = nullptr);
bool loadExrDoc(const std::string& path, Doc& out, std::string& err, std::vector<std::string>* warnings = nullptr);
bool loadExrFlatImage(const std::string& path, Image& out, std::string& err);
bool exportExrBytes(const Doc& doc, std::vector<uint8_t>& out, std::string& err, const ExrExportOptions& opts = {});
bool saveExrDoc(const Doc& doc, const std::string& path, std::string& err, const ExrExportOptions& opts = {});

// Multi-part & multi-channel EXR inspection & selective layer import (after PhotoCraft crates/io/src/exr_parts.rs)
enum ExrEntryKind {
    EXR_ENTRY_PART = 0,
    EXR_ENTRY_GROUP,
    EXR_ENTRY_CRYPTOMATTE
};

struct ExrPartEntry {
    ExrEntryKind kind = EXR_ENTRY_PART;
    std::string name;
    std::string view;      // stereo view attribute ("left"/"right"), empty when none
    uint32_t width = 0;
    uint32_t height = 0;
    size_t channels = 0;   // color channel count (or stream count for Cryptomatte)
};

struct ExrPartSelection {
    std::vector<std::string> parts;
    std::vector<std::string> groups;
    std::string view = "both"; // "both", "left", or "right"
    bool precomp = false;      // additive beauty precomp from Arnold light-path AOVs
};

struct ExrChannelSpec {
    std::string name;
    std::vector<float> samples; // width * height linear float samples
};

struct ExrPartSpec {
    std::string name;
    std::string view;
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<ExrChannelSpec> channels;
};

bool inspectExrParts(const std::vector<uint8_t>& bytes, std::vector<ExrPartEntry>& entries, std::string& err);
bool importExrPartsBytes(const std::vector<uint8_t>& bytes, const ExrPartSelection& sel, Doc& out,
                         std::string& err, std::vector<std::string>* warnings = nullptr);
bool loadExrPartsDoc(const std::string& path, const ExrPartSelection& sel, Doc& out,
                     std::string& err, std::vector<std::string>* warnings = nullptr);
bool buildMultiPartExrBytes(const std::vector<ExrPartSpec>& parts, std::vector<uint8_t>& out, std::string& err,
                            ExrCompression comp = ExrCompression::Zip, bool useHalf = true);

// ---- Radiance HDR (.hdr / .rgbe) (after PhotoCraft crates/codecs/src/codecs/via_image.rs & Radiance RGBE spec) ----

bool isHdrPath(const std::string& path);
bool importHdrBytes(const std::vector<uint8_t>& bytes, Doc& out, std::string& err);
bool loadHdrDoc(const std::string& path, Doc& out, std::string& err);
bool loadHdrFlatImage(const std::string& path, Image& out, std::string& err);
bool exportHdrBytes(const Doc& doc, std::vector<uint8_t>& out, std::string& err);
bool saveHdrDoc(const Doc& doc, const std::string& path, std::string& err);

// ---- Netpbm PNM / PBM / PGM / PPM / PAM / PFM (after PhotoCraft crates/codecs/src/codecs/pnm.rs) ----

bool isPnmPath(const std::string& path);
bool importPnmBytes(const std::vector<uint8_t>& bytes, Doc& out, std::string& err);
bool loadPnmDoc(const std::string& path, Doc& out, std::string& err);
bool loadPnmFlatImage(const std::string& path, Image& out, std::string& err);
bool exportPnmBytes(const Doc& doc, const std::string& extHint, std::vector<uint8_t>& out, std::string& err);
bool savePnmDoc(const Doc& doc, const std::string& path, std::string& err);

// ---- TGA 2.0 RLE writer & ZSoft PCX reader (after PhotoCraft crates/codecs/src/codecs/{tga,pcx}.rs) ----

bool isPcxPath(const std::string& path);
bool looksLikePcx(const uint8_t* data, size_t len);
bool importPcxBytes(const std::vector<uint8_t>& bytes, Doc& out, std::string& err);
bool loadPcxDoc(const std::string& path, Doc& out, std::string& err);
bool loadPcxFlatImage(const std::string& path, Image& out, std::string& err);

bool isTgaPath(const std::string& path);
void tgaRleRow(const uint8_t* row, size_t pixels, size_t bpp, std::vector<uint8_t>& out);
bool exportTgaBytes(const Doc& doc, std::vector<uint8_t>& out, std::string& err);
bool saveTgaDoc(const Doc& doc, const std::string& path, std::string& err);

// ---- DirectDraw Surface (.dds) (after PhotoCraft crates/codecs/src/codecs/{dds,dds_bc}.rs) ----

enum class DdsCompression { None, Bc1, Bc2, Bc3 };

struct DdsExportOptions {
    DdsCompression compression = DdsCompression::None;
    bool mipmaps = false;
};

bool isDdsPath(const std::string& path);
bool importDdsBytes(const std::vector<uint8_t>& bytes, Doc& out, std::string& err);
bool loadDdsDoc(const std::string& path, Doc& out, std::string& err);
bool loadDdsFlatImage(const std::string& path, Image& out, std::string& err);
bool exportDdsBytes(const Doc& doc, std::vector<uint8_t>& out, std::string& err, const DdsExportOptions& opts = {});
bool saveDdsDoc(const Doc& doc, const std::string& path, std::string& err, const DdsExportOptions& opts = {});

// ---- QOI (Quite OK Image, .qoi) (after PhotoCraft crates/codecs/src/codecs/via_image.rs & QOI spec) ----

bool isQoiPath(const std::string& path);
bool importQoiBytes(const std::vector<uint8_t>& bytes, Doc& out, std::string& err);
bool loadQoiDoc(const std::string& path, Doc& out, std::string& err);
bool loadQoiFlatImage(const std::string& path, Image& out, std::string& err);
bool exportQoiBytes(const Doc& doc, std::vector<uint8_t>& out, std::string& err);
bool saveQoiDoc(const Doc& doc, const std::string& path, std::string& err);

} // namespace Codecs
