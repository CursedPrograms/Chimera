// Chimera - Photoshop PSD/PSB binary codec and document importer/exporter.
// Ported from PhotoCraft (github.com/storytold/photocraft, crates/psd and crates/io, MIT OR Apache-2.0).
#pragma once

#include "doc.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace Psd {

// ---- limits & constants (after PhotoCraft crates/psd/src/header.rs, compression.rs, layer.rs)
constexpr uint32_t MAX_DIMENSION = 300000;
constexpr uint16_t MAX_CHANNELS = 56;
constexpr uint16_t MAX_LAYER_CHANNELS = 64;
constexpr size_t MAX_DESCRIPTOR_DEPTH = 64;
constexpr size_t MAX_GROUP_DEPTH = 64;
constexpr uint64_t MAX_DECODED_BYTES = (sizeof(size_t) >= 8) ? (uint64_t(8) << 30) : (uint64_t(2) << 30);

constexpr int16_t CHANNEL_TRANSPARENCY = -1;
constexpr int16_t CHANNEL_USER_MASK = -2;
constexpr int16_t CHANNEL_REAL_USER_MASK = -3;

// ---- error kind (after PhotoCraft crates/psd/src/error.rs)
enum class ErrorKind {
    None,
    InvalidSignature,
    UnsupportedVersion,
    UnexpectedEof,
    Invalid,
    Unsupported,
    Decompress,
    LimitExceeded,
    OutOfMemory,
};

struct Error {
    ErrorKind kind = ErrorKind::None;
    std::string message;
    size_t offset = 0;
    size_t needed = 0;

    bool ok() const { return kind == ErrorKind::None; }
    explicit operator bool() const { return !ok(); }
    static Error none() { return {}; }
    static Error make(ErrorKind k, std::string msg) { return {k, std::move(msg), 0, 0}; }
    static Error eof(size_t off, size_t need) {
        return {ErrorKind::UnexpectedEof, "unexpected end of PSD data", off, need};
    }
};

// ---- header (after PhotoCraft crates/psd/src/header.rs)
enum class Version : uint16_t {
    Psd = 1,
    Psb = 2,
};

inline bool isPsb(Version v) { return v == Version::Psb; }

enum class ColorMode : uint16_t {
    Bitmap = 0,
    Grayscale = 1,
    Indexed = 2,
    Rgb = 3,
    Cmyk = 4,
    Multichannel = 7,
    Duotone = 8,
    Lab = 9,
};

// Helper for raw u16 color mode storage (preserves unknown values).
struct ColorModeValue {
    uint16_t raw = 3; // Rgb
    ColorModeValue() = default;
    explicit ColorModeValue(uint16_t v) : raw(v) {}
    ColorModeValue(ColorMode m) : raw(static_cast<uint16_t>(m)) {}
    bool operator==(const ColorModeValue& o) const { return raw == o.raw; }
    bool operator!=(const ColorModeValue& o) const { return raw != o.raw; }
    bool operator==(ColorMode m) const { return raw == static_cast<uint16_t>(m); }
    bool operator!=(ColorMode m) const { return raw != static_cast<uint16_t>(m); }
    std::optional<uint16_t> colorChannels() const;
    bool isKnown() const;
};

size_t rowBytes(size_t width, uint16_t depth);

struct Header {
    Version version = Version::Psd;
    std::array<uint8_t, 6> reserved = {0, 0, 0, 0, 0, 0};
    uint16_t channels = 3;
    uint32_t height = 1;
    uint32_t width = 1;
    uint16_t depth = 8;
    ColorModeValue colorMode = ColorMode::Rgb;

    static Header make(Version v, uint32_t w, uint32_t h, uint16_t ch, uint16_t d, ColorModeValue cm) {
        Header hdr;
        hdr.version = v;
        hdr.width = w;
        hdr.height = h;
        hdr.channels = ch;
        hdr.depth = d;
        hdr.colorMode = cm;
        return hdr;
    }

    size_t rowBytes() const { return Psd::rowBytes(width, depth); }
    Error validate() const;
    bool operator==(const Header& o) const {
        return version == o.version && reserved == o.reserved && channels == o.channels &&
               height == o.height && width == o.width && depth == o.depth && colorMode == o.colorMode;
    }
    bool operator!=(const Header& o) const { return !(*this == o); }
};

// ---- blend modes (after PhotoCraft crates/psd/src/blend.rs)
enum class BlendModeKind {
    PassThrough,
    Normal,
    Dissolve,
    Darken,
    Multiply,
    ColorBurn,
    LinearBurn,
    DarkerColor,
    Lighten,
    Screen,
    ColorDodge,
    LinearDodge,
    LighterColor,
    Overlay,
    SoftLight,
    HardLight,
    VividLight,
    LinearLight,
    PinLight,
    HardMix,
    Difference,
    Exclusion,
    Subtract,
    Divide,
    Hue,
    Saturation,
    Color,
    Luminosity,
    Unknown,
};

struct PsdBlendMode {
    BlendModeKind kind = BlendModeKind::Normal;
    std::array<uint8_t, 4> unknownKey = {'n', 'o', 'r', 'm'};

    PsdBlendMode() = default;
    PsdBlendMode(BlendModeKind k) : kind(k) {}
    static PsdBlendMode fromKey(const std::array<uint8_t, 4>& k);
    std::array<uint8_t, 4> key() const;
    bool operator==(const PsdBlendMode& o) const {
        return kind == o.kind && (kind != BlendModeKind::Unknown || unknownKey == o.unknownKey);
    }
    bool operator!=(const PsdBlendMode& o) const { return !(*this == o); }
};

// Map between PsdBlendMode and Chimera's BlendMode enum (BM_Normal .. BM_Luminosity).
int psdBlendToChimera(const PsdBlendMode& bm, bool* isPassThrough = nullptr, bool* wasUnknown = nullptr);
PsdBlendMode chimeraBlendToPsd(int chimeraBlend, bool passThrough = false);

// ---- binary reader / writer (after PhotoCraft crates/psd/src/io.rs)
class Reader {
public:
    Reader(const uint8_t* data, size_t len, bool little = false)
        : data_(data), len_(len), pos_(0), little_(little) {}
    explicit Reader(const std::vector<uint8_t>& v, bool little = false)
        : data_(v.data()), len_(v.size()), pos_(0), little_(little) {}

    size_t pos() const { return pos_; }
    size_t remaining() const { return len_ - pos_; }
    bool empty() const { return pos_ >= len_; }
    const uint8_t* peekRest() const { return data_ + pos_; }

    Error bytes(size_t n, const uint8_t*& out);
    Error bytesU64(uint64_t n, const uint8_t*& out, size_t& outLen);
    Error sub(uint64_t n, Reader& out);
    Error skip(size_t n);
    Error u8(uint8_t& out);
    Error u16(uint16_t& out);
    Error i16(int16_t& out);
    Error u32(uint32_t& out);
    Error i32(int32_t& out);
    Error u64(uint64_t& out);
    Error i64(int64_t& out);
    Error f64(double& out);
    Error arr4(std::array<uint8_t, 4>& out);
    Error arr6(std::array<uint8_t, 6>& out);
    Error lenField(bool longLen, uint64_t& out);
    Error checkCount(uint64_t count, uint64_t minItemSize) const;

private:
    const uint8_t* data_ = nullptr;
    size_t len_ = 0;
    size_t pos_ = 0;
    bool little_ = false;
};

void putU8(std::vector<uint8_t>& out, uint8_t v);
void putU16(std::vector<uint8_t>& out, uint16_t v);
void putI16(std::vector<uint8_t>& out, int16_t v);
void putU32(std::vector<uint8_t>& out, uint32_t v);
void putI32(std::vector<uint8_t>& out, int32_t v);
void putU64(std::vector<uint8_t>& out, uint64_t v);
void putI64(std::vector<uint8_t>& out, int64_t v);
void putF64(std::vector<uint8_t>& out, double v);
void putBytes(std::vector<uint8_t>& out, const uint8_t* p, size_t n);
void putTag(std::vector<uint8_t>& out, const char tag[4]);
Error putLen(std::vector<uint8_t>& out, uint64_t v, bool longLen);
size_t beginLen(std::vector<uint8_t>& out, bool longLen);
Error endLen(std::vector<uint8_t>& out, size_t at, bool longLen);

Error readPascal(Reader& r, size_t align, std::vector<uint8_t>& out);
void writePascal(std::vector<uint8_t>& out, const std::vector<uint8_t>& name, size_t align);
std::string decodeLegacyName(const std::vector<uint8_t>& bytes);
std::string decodeMacRoman(const uint8_t* bytes, size_t len);
std::vector<uint8_t> encodeLegacyName(const std::string& s);
std::vector<uint16_t> utf8ToUtf16(const std::string& s);
std::string utf16ToUtf8(const std::vector<uint16_t>& units, bool stripTrailingNul = true);
Error readUnicodeUnits(Reader& r, std::vector<uint16_t>& out);
void writeUnicodeUnits(std::vector<uint8_t>& out, const std::vector<uint16_t>& units);

// ---- compression (after PhotoCraft crates/psd/src/compression.rs)
struct Compression {
    uint16_t raw = 0;
    enum Known : uint16_t { Raw = 0, Rle = 1, Zip = 2, ZipPrediction = 3 };
    Compression() = default;
    Compression(Known k) : raw(static_cast<uint16_t>(k)) {}
    explicit Compression(uint16_t v) : raw(v) {}
    bool operator==(const Compression& o) const { return raw == o.raw; }
    bool operator!=(const Compression& o) const { return raw != o.raw; }
    bool operator==(Known k) const { return raw == static_cast<uint16_t>(k); }
    bool operator!=(Known k) const { return raw != static_cast<uint16_t>(k); }
};

struct PlaneLayout {
    size_t planes = 1;
    size_t width = 0;
    size_t height = 0;
    uint16_t depth = 8;
    Version version = Version::Psd;

    size_t rowBytes() const { return Psd::rowBytes(width, depth); }
    size_t countSize() const { return isPsb(version) ? 4 : 2; }
    Error rows(size_t& out) const;
    Error totalBytes(uint64_t& out) const;
    Error decodedLen(size_t& out) const;
};

void packbitsEncode(const uint8_t* src, size_t len, std::vector<uint8_t>& out);
std::vector<uint8_t> packbitsEncodeVec(const uint8_t* src, size_t len);
Error packbitsDecodeInto(const uint8_t* src, size_t len, size_t expected, std::vector<uint8_t>& out);
Error packbitsDecode(const uint8_t* src, size_t len, size_t expected, std::vector<uint8_t>& out);

std::vector<uint8_t> zipCompress(const uint8_t* data, size_t len);
Error zipDecompress(const uint8_t* data, size_t len, size_t expected, std::vector<uint8_t>& out);
Error inflateChecked(const uint8_t* data, size_t len, uint64_t expected, bool keep, std::vector<uint8_t>& out);

Error predict(std::vector<uint8_t>& buf, const PlaneLayout& layout);
Error unpredict(std::vector<uint8_t>& buf, const PlaneLayout& layout);

Error decodePlanes(Compression compression, const uint8_t* data, size_t len, const PlaneLayout& layout, std::vector<uint8_t>& out);
Error encodePlanes(Compression compression, const uint8_t* decoded, size_t len, const PlaneLayout& layout, std::vector<uint8_t>& out);
Error validatePlanes(Compression compression, const uint8_t* data, size_t len, const PlaneLayout& layout);

// ---- ActionDescriptor (after PhotoCraft crates/psd/src/descriptor.rs)
struct UnicodeString {
    std::vector<uint16_t> units;

    static UnicodeString fromUtf8(const std::string& s);
    static UnicodeString fromUtf8Nul(const std::string& s);
    std::string toStringLossy() const { return utf16ToUtf8(units, true); }
    Error read(Reader& r);
    void write(std::vector<uint8_t>& out) const;
    bool operator==(const UnicodeString& o) const { return units == o.units; }
    bool operator!=(const UnicodeString& o) const { return units != o.units; }
};

struct Id {
    bool isCode = true;
    std::array<uint8_t, 4> code = {'n', 'u', 'l', 'l'};
    std::vector<uint8_t> str;

    static Id make(const std::string& s);
    bool is(const char* s) const;
    std::string asString() const;
    Error read(Reader& r);
    void write(std::vector<uint8_t>& out) const;
    bool operator==(const Id& o) const {
        if (isCode != o.isCode) return false;
        return isCode ? (code == o.code) : (str == o.str);
    }
    bool operator!=(const Id& o) const { return !(*this == o); }
};

struct Class {
    UnicodeString name;
    Id classId;

    Error read(Reader& r);
    void write(std::vector<uint8_t>& out) const;
    bool operator==(const Class& o) const { return name == o.name && classId == o.classId; }
    bool operator!=(const Class& o) const { return !(*this == o); }
};

struct ReferenceItem {
    enum Kind { Property, ClassRef, Enumerated, Offset, Identifier, Index, Name } kind = ClassRef;
    Class cls;
    Id key;
    Id typeId;
    Id value;
    int32_t offset = 0;
    uint32_t id = 0;
    uint32_t index = 0;
    UnicodeString name;

    bool operator==(const ReferenceItem& o) const;
    bool operator!=(const ReferenceItem& o) const { return !(*this == o); }
};

struct Descriptor;

struct Value {
    enum Kind {
        Reference,
        DescriptorObj,
        GlobalObject,
        List,
        Double,
        UnitFloat,
        UnitFloats,
        Text,
        Enumerated,
        Integer,
        LargeInteger,
        Boolean,
        ClassVal,
        GlobalClass,
        Alias,
        Path,
        RawData,
        ObjectArray,
    } kind = Boolean;

    std::vector<ReferenceItem> refs;
    std::shared_ptr<Descriptor> desc;
    std::vector<Value> list;
    double dbl = 0.0;
    std::array<uint8_t, 4> unit = {'#', 'N', 'n', 'e'};
    std::vector<double> floats;
    UnicodeString text;
    Id enumType;
    Id enumValue;
    int32_t i32 = 0;
    int64_t i64 = 0;
    bool boolean = false;
    Class cls;
    std::vector<uint8_t> bytes;
    uint32_t obArPrefix = 0;

    static Value makeDouble(double v);
    static Value makeUnitFloat(const char unit[4], double v);
    static Value makeText(const UnicodeString& s);
    static Value makeEnum(const std::string& typeId, const std::string& val);
    static Value makeInt(int32_t v);
    static Value makeLargeInt(int64_t v);
    static Value makeBool(bool v);
    static Value makeDesc(const Descriptor& d);
    static Value makeList(std::vector<Value> items);
    static Value makeRawData(std::vector<uint8_t> raw);

    bool operator==(const Value& o) const;
    bool operator!=(const Value& o) const { return !(*this == o); }
};

struct Descriptor {
    UnicodeString name;
    Id classId = Id::make("null");
    std::vector<std::pair<Id, Value>> items;

    static Descriptor make(const std::string& cid) {
        Descriptor d;
        d.classId = Id::make(cid);
        return d;
    }
    Descriptor& with(const std::string& key, Value v) {
        items.emplace_back(Id::make(key), std::move(v));
        return *this;
    }
    const Value* get(const char* key) const;
    Error read(Reader& r, size_t depth = 0);
    void write(std::vector<uint8_t>& out) const;
    static Error fromBytes(const uint8_t* data, size_t len, Descriptor& out);
    std::vector<uint8_t> toBytes() const;
    bool operator==(const Descriptor& o) const {
        return name == o.name && classId == o.classId && items == o.items;
    }
    bool operator!=(const Descriptor& o) const { return !(*this == o); }
};

struct VersionedDescriptor {
    uint32_t version = 16;
    Descriptor descriptor;

    static VersionedDescriptor make(Descriptor d) { return {16, std::move(d)}; }
    Error read(Reader& r);
    void write(std::vector<uint8_t>& out) const;
    static Error fromBytes(const uint8_t* data, size_t len, VersionedDescriptor& out);
    static Error parsePrefix(const uint8_t* data, size_t len, VersionedDescriptor& out, size_t& consumed);
    std::vector<uint8_t> toBytes() const;
    bool operator==(const VersionedDescriptor& o) const { return version == o.version && descriptor == o.descriptor; }
    bool operator!=(const VersionedDescriptor& o) const { return !(*this == o); }
};

// ---- tagged blocks (after PhotoCraft crates/psd/src/tagged.rs)
bool usesLongLength(Version v, const std::array<uint8_t, 4>& key);

enum class SectionType : uint32_t {
    Other = 0,
    OpenFolder = 1,
    ClosedFolder = 2,
    BoundingDivider = 3,
};

struct SectionDivider {
    uint32_t rawKind = 0;
    std::optional<PsdBlendMode> blendMode;
    std::optional<uint32_t> subType;

    bool isFolder() const { return rawKind == 1 || rawKind == 2; }
    bool isOpenFolder() const { return rawKind == 1; }
    bool isClosedFolder() const { return rawKind == 2; }
    bool isBoundingDivider() const { return rawKind == 3; }
    bool operator==(const SectionDivider& o) const {
        return rawKind == o.rawKind && blendMode == o.blendMode && subType == o.subType;
    }
};

struct TaggedBlock {
    std::array<uint8_t, 4> signature = {'8', 'B', 'I', 'M'};
    std::array<uint8_t, 4> key = {0, 0, 0, 0};
    std::vector<uint8_t> data;
    std::optional<std::vector<uint8_t>> padding;

    static TaggedBlock make(const char k[4], std::vector<uint8_t> d);
    static TaggedBlock unicodeName(const std::string& name);
    static TaggedBlock sectionDivider(uint32_t kind, std::optional<PsdBlendMode> bm = std::nullopt, std::optional<uint32_t> subType = std::nullopt);
    static TaggedBlock layerId(uint32_t id);
    static TaggedBlock fillOpacity(uint8_t v);
    static TaggedBlock protection(uint32_t flags);
    static TaggedBlock sheetColor(uint16_t color);
    static TaggedBlock flagBlock(const char k[4], uint8_t v);

    bool isKey(const char k[4]) const {
        return key[0] == (uint8_t)k[0] && key[1] == (uint8_t)k[1] && key[2] == (uint8_t)k[2] && key[3] == (uint8_t)k[3];
    }
    bool isForeignOrder() const;
    bool isMergedTransparencyMarker() const;
    std::string keyStr() const { return std::string(reinterpret_cast<const char*>(key.data()), 4); }
    static size_t defaultPadding(size_t len, size_t alignment) {
        return (alignment - (len % alignment)) % alignment;
    }
    size_t encodedLenAligned(Version v, size_t alignment) const;
    Error write(std::vector<uint8_t>& out, Version v, size_t alignment) const;

    // Typed parsers for simple blocks
    std::optional<std::string> parseUnicodeName() const;
    std::optional<SectionDivider> parseSectionDivider() const;
    std::optional<uint32_t> parseLayerId() const;
    std::optional<uint8_t> parseFillOpacity() const;
    std::optional<uint32_t> parseProtection() const;
    std::optional<uint16_t> parseSheetColor() const;
    std::optional<uint8_t> parseFlagByte() const;

    bool operator==(const TaggedBlock& o) const {
        return signature == o.signature && key == o.key && data == o.data && padding == o.padding;
    }
    bool operator!=(const TaggedBlock& o) const { return !(*this == o); }
};

Error readBlocks(Reader& r, Version v, size_t alignment, std::vector<TaggedBlock>& outBlocks, std::vector<uint8_t>& outTrailing);
Error writeBlocks(std::vector<uint8_t>& out, const std::vector<TaggedBlock>& blocks, Version v, size_t alignment);

// ---- image resources (after PhotoCraft crates/psd/src/resources.rs)
namespace ResId {
    constexpr uint16_t RESOLUTION_INFO = 1005;
    constexpr uint16_t ALPHA_NAMES_PASCAL = 1006;
    constexpr uint16_t LAYER_STATE = 1024;
    constexpr uint16_t WORK_PATH = 1025;
    constexpr uint16_t LAYER_GROUP_INFO = 1026;
    constexpr uint16_t GRID_AND_GUIDES = 1032;
    constexpr uint16_t THUMBNAIL_PS4 = 1033;
    constexpr uint16_t THUMBNAIL = 1036;
    constexpr uint16_t GLOBAL_ANGLE = 1037;
    constexpr uint16_t ICC_PROFILE = 1039;
    constexpr uint16_t ALPHA_NAMES_UNICODE = 1045;
    constexpr uint16_t COLOR_TABLE_COUNT = 1046;
    constexpr uint16_t TRANSPARENCY_INDEX = 1047;
    constexpr uint16_t GLOBAL_ALTITUDE = 1049;
    constexpr uint16_t SLICES = 1050;
    constexpr uint16_t VERSION_INFO = 1057;
    constexpr uint16_t EXIF = 1058;
    constexpr uint16_t XMP = 1060;
    constexpr uint16_t LAYER_COMPS = 1065;
    constexpr uint16_t SAVED_PATH_FIRST = 2000;
    constexpr uint16_t SAVED_PATH_LAST = 2997;
    constexpr uint16_t CLIPPING_PATH = 2999;
}

struct ResolutionInfo {
    uint32_t hResFixed = 72u << 16;
    uint16_t hResUnit = 1;
    uint16_t widthUnit = 1;
    uint32_t vResFixed = 72u << 16;
    uint16_t vResUnit = 1;
    uint16_t heightUnit = 1;

    static ResolutionInfo fromDpi(double dpi);
    double hRes() const { return double(hResFixed) / 65536.0; }
    double vRes() const { return double(vResFixed) / 65536.0; }
    static Error fromBytes(const uint8_t* data, size_t len, ResolutionInfo& out);
    std::vector<uint8_t> toBytes() const;
    bool operator==(const ResolutionInfo& o) const {
        return hResFixed == o.hResFixed && hResUnit == o.hResUnit && widthUnit == o.widthUnit &&
               vResFixed == o.vResFixed && vResUnit == o.vResUnit && heightUnit == o.heightUnit;
    }
};

struct VersionInfo {
    uint32_t version = 1;
    bool hasRealMergedData = true;
    UnicodeString writer;
    UnicodeString reader;
    uint32_t fileVersion = 1;

    static Error fromBytes(const uint8_t* data, size_t len, VersionInfo& out);
    std::vector<uint8_t> toBytes() const;
    bool operator==(const VersionInfo& o) const {
        return version == o.version && hasRealMergedData == o.hasRealMergedData &&
               writer == o.writer && reader == o.reader && fileVersion == o.fileVersion;
    }
};

struct ImageResource {
    std::array<uint8_t, 4> signature = {'8', 'B', 'I', 'M'};
    uint16_t id = 0;
    std::vector<uint8_t> name;
    std::vector<uint8_t> data;

    static ImageResource make(uint16_t id, std::vector<uint8_t> data, std::vector<uint8_t> name = {});
    static ImageResource versionInfoResource(bool hasRealMergedData);
    Error read(Reader& r);
    Error write(std::vector<uint8_t>& out) const;
    bool operator==(const ImageResource& o) const {
        return signature == o.signature && id == o.id && name == o.name && data == o.data;
    }
};

Error readResourceSection(Reader& r, std::vector<ImageResource>& out);
Error writeResourceSection(std::vector<uint8_t>& out, const std::vector<ImageResource>& resources);

// ---- layers, masks & channels (after PhotoCraft crates/psd/src/layer.rs, rows.rs)
struct PsdRect {
    int32_t top = 0;
    int32_t left = 0;
    int32_t bottom = 0;
    int32_t right = 0;

    static PsdRect fromXYWH(int32_t left, int32_t top, uint32_t w, uint32_t h);
    int64_t width() const { return int64_t(right) - int64_t(left); }
    int64_t height() const { return int64_t(bottom) - int64_t(top); }
    bool isEmpty() const { return width() <= 0 || height() <= 0; }
    Error size(size_t& outW, size_t& outH) const;
    Error read(Reader& r);
    void write(std::vector<uint8_t>& out) const;
    bool operator==(const PsdRect& o) const {
        return top == o.top && left == o.left && bottom == o.bottom && right == o.right;
    }
    bool operator!=(const PsdRect& o) const { return !(*this == o); }
};

struct LayerFlags {
    static constexpr uint8_t TRANSPARENCY_PROTECTED = 1 << 0;
    static constexpr uint8_t HIDDEN = 1 << 1;
    static constexpr uint8_t OBSOLETE = 1 << 2;
    static constexpr uint8_t BIT4_USEFUL = 1 << 3;
    static constexpr uint8_t PIXEL_DATA_IRRELEVANT = 1 << 4;

    uint8_t raw = 0;
    bool transparencyProtected() const { return (raw & TRANSPARENCY_PROTECTED) != 0; }
    bool hidden() const { return (raw & HIDDEN) != 0; }
    bool bit4Useful() const { return (raw & BIT4_USEFUL) != 0; }
    bool pixelDataIrrelevant() const { return (raw & PIXEL_DATA_IRRELEVANT) != 0; }
    void setHidden(bool v) { if (v) raw |= HIDDEN; else raw &= ~HIDDEN; }
    void setTransparencyProtected(bool v) { if (v) raw |= TRANSPARENCY_PROTECTED; else raw &= ~TRANSPARENCY_PROTECTED; }
    void setPixelDataIrrelevant(bool v) {
        raw |= BIT4_USEFUL;
        if (v) raw |= PIXEL_DATA_IRRELEVANT; else raw &= ~PIXEL_DATA_IRRELEVANT;
    }
    bool operator==(const LayerFlags& o) const { return raw == o.raw; }
};

struct MaskParameters {
    uint8_t flags = 0;
    std::optional<uint8_t> userDensity;
    std::optional<double> userFeather;
    std::optional<uint8_t> vectorDensity;
    std::optional<double> vectorFeather;

    bool operator==(const MaskParameters& o) const {
        return flags == o.flags && userDensity == o.userDensity && userFeather == o.userFeather &&
               vectorDensity == o.vectorDensity && vectorFeather == o.vectorFeather;
    }
};

struct RealMask {
    uint8_t flags = 0;
    uint8_t background = 0;
    PsdRect rect;
    bool operator==(const RealMask& o) const { return flags == o.flags && background == o.background && rect == o.rect; }
};

struct LayerMask {
    static constexpr uint8_t FLAG_RELATIVE = 1 << 0;
    static constexpr uint8_t FLAG_DISABLED = 1 << 1;
    static constexpr uint8_t FLAG_INVERT = 1 << 2;
    static constexpr uint8_t FLAG_FROM_RENDER = 1 << 3;
    static constexpr uint8_t FLAG_PARAMETERS = 1 << 4;

    PsdRect rect;
    uint8_t defaultColor = 0;
    uint8_t flags = 0;
    std::optional<MaskParameters> parameters;
    std::optional<RealMask> real;
    std::vector<uint8_t> trailing;
    bool realFirst = true;

    static LayerMask make(PsdRect r, uint8_t defColor, uint8_t f);
    bool disabled() const { return (flags & FLAG_DISABLED) != 0; }
    static bool realBeforeParameters(const uint8_t* d, size_t len);
    static Error parse(const uint8_t* d, size_t len, LayerMask& out);
    void write(std::vector<uint8_t>& out) const;
    bool operator==(const LayerMask& o) const {
        return rect == o.rect && defaultColor == o.defaultColor && flags == o.flags &&
               parameters == o.parameters && real == o.real && trailing == o.trailing && realFirst == o.realFirst;
    }
};

struct MaskData {
    enum Kind { None, Parsed, Raw } kind = None;
    LayerMask mask;
    std::vector<uint8_t> raw;

    bool operator==(const MaskData& o) const {
        if (kind != o.kind) return false;
        if (kind == Parsed) return mask == o.mask;
        if (kind == Raw) return raw == o.raw;
        return true;
    }
};

struct BlendRange {
    std::array<uint8_t, 4> source = {0, 0, 255, 255};
    std::array<uint8_t, 4> dest = {0, 0, 255, 255};
    bool operator==(const BlendRange& o) const { return source == o.source && dest == o.dest; }
};

struct BlendingRanges {
    std::vector<uint8_t> data;
    static BlendingRanges full(size_t channels);
    std::vector<BlendRange> ranges() const;
    bool operator==(const BlendingRanges& o) const { return data == o.data; }
};

class RowDecoder {
public:
    enum class Kind { Empty, Raw, Rle, Decoded };
    size_t rowBytes() const { return rowBytes_; }
    size_t height() const { return height_; }
    Error rows(size_t r0, size_t r1, std::vector<uint8_t>& out) const;

private:
    friend struct ChannelData;
    Kind kind_ = Kind::Empty;
    const uint8_t* rawBytes_ = nullptr;
    size_t rawLen_ = 0;
    std::vector<uint64_t> rleOffsets_;
    std::vector<uint8_t> decoded_;
    size_t rowBytes_ = 0;
    size_t height_ = 0;
};

struct ChannelData {
    int16_t id = 0;
    std::optional<Compression> compression;
    std::vector<uint8_t> data;

    static Error encode(int16_t id, Compression comp, const uint8_t* decoded, size_t len,
                        size_t width, size_t height, uint16_t depth, Version version, ChannelData& out);
    Error decode(size_t width, size_t height, uint16_t depth, Version version, std::vector<uint8_t>& out) const;
    Error rowDecoder(size_t width, size_t height, uint16_t depth, Version version, RowDecoder& out) const;
    uint64_t storedLen() const { return compression.has_value() ? (2 + uint64_t(data.size())) : 0; }
    bool operator==(const ChannelData& o) const {
        return id == o.id && compression == o.compression && data == o.data;
    }
};

struct LayerRecord {
    PsdRect rect;
    std::vector<ChannelData> channels;
    PsdBlendMode blendMode;
    uint8_t opacity = 255;
    uint8_t clipping = 0;
    LayerFlags flags;
    uint8_t filler = 0;
    MaskData mask;
    BlendingRanges blendingRanges;
    std::vector<uint8_t> name;
    std::vector<TaggedBlock> blocks;
    std::vector<uint8_t> extraTrailing;

    std::string displayName() const;
    const TaggedBlock* block(const char key[4]) const;
    TaggedBlock* blockMut(const char key[4]);
    std::optional<SectionDivider> sectionDivider() const;
    uint32_t sectionType() const;
    bool isVisible() const { return !flags.hidden(); }
    std::optional<uint32_t> layerId() const;
    uint8_t fillOpacity() const;
    const LayerMask* layerMask() const { return mask.kind == MaskData::Parsed ? &mask.mask : nullptr; }
    const ChannelData* channel(int16_t id) const;
    PsdRect channelRect(int16_t id) const;
    Error decodeChannel(int16_t id, uint16_t depth, Version version, std::vector<uint8_t>& out) const;

    bool operator==(const LayerRecord& o) const {
        return rect == o.rect && channels == o.channels && blendMode == o.blendMode &&
               opacity == o.opacity && clipping == o.clipping && flags == o.flags &&
               filler == o.filler && mask == o.mask && blendingRanges == o.blendingRanges &&
               name == o.name && blocks == o.blocks && extraTrailing == o.extraTrailing;
    }
    bool operator!=(const LayerRecord& o) const { return !(*this == o); }
};

struct LayerInfo {
    bool mergedAlpha = false;
    std::vector<LayerRecord> layers;
    std::optional<std::vector<uint8_t>> padding;

    static Error readBody(const uint8_t* data, size_t len, Version v, LayerInfo& out);
    Error writeBody(std::vector<uint8_t>& out, Version v) const;
    Error padTo(Version v, uint64_t align);
    bool operator==(const LayerInfo& o) const {
        return mergedAlpha == o.mergedAlpha && layers == o.layers && padding == o.padding;
    }
    bool operator!=(const LayerInfo& o) const { return !(*this == o); }
};

// ---- merged image & top-level PsdFile (after PhotoCraft crates/psd/src/image_data.rs, tree.rs, pixels.rs, file.rs)
struct ImageData {
    Compression compression = Compression::Raw;
    std::vector<uint8_t> data;

    static PlaneLayout layout(const Header& h);
    static Error encode(Compression comp, const uint8_t* decoded, size_t len, const Header& h, ImageData& out);
    Error decode(const Header& h, std::vector<uint8_t>& out) const;
    Error read(Reader& r, const Header& h);
    bool operator==(const ImageData& o) const { return compression == o.compression && data == o.data; }
};

struct GlobalLayerMask {
    std::vector<uint8_t> data;
    static GlobalLayerMask photoshopDefault();
    bool operator==(const GlobalLayerMask& o) const { return data == o.data; }
};

struct LayerInfoPlacement {
    bool isGlobalBlock = false;
    size_t index = 0;
    std::array<uint8_t, 4> signature = {'8', 'B', 'I', 'M'};
    std::array<uint8_t, 4> key = {'L', 'r', '1', '6'};
    std::optional<std::vector<uint8_t>> padding;
    bool operator==(const LayerInfoPlacement& o) const {
        if (isGlobalBlock != o.isGlobalBlock) return false;
        if (!isGlobalBlock) return true;
        return index == o.index && signature == o.signature && key == o.key && padding == o.padding;
    }
};

struct LayerNode {
    bool isGroup = false;
    size_t index = 0;
    std::optional<size_t> divider;
    std::vector<LayerNode> children;
    size_t count() const;
    bool operator==(const LayerNode& o) const {
        return isGroup == o.isGroup && index == o.index && divider == o.divider && children == o.children;
    }
};

struct RgbaImage {
    int32_t left = 0;
    int32_t top = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> data;
};

struct GrayImage {
    int32_t left = 0;
    int32_t top = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> data;
    uint8_t defaultValue = 0;
};

// Pixel conversion helpers (after PhotoCraft crates/psd/src/pixels.rs, crates/codecs/src/lab.rs, crates/io/src/pixels.rs)
Error unpackBits(const uint8_t* bytes, size_t len, size_t width, size_t height, std::vector<uint8_t>& out);
Error planeToU8(const uint8_t* bytes, size_t len, uint16_t depth, size_t width, size_t height, std::vector<uint8_t>& out);
uint8_t unmatteU8(uint8_t c, uint8_t a);
float unmatteF(float m, float a, float white);
float matteF(float c, float a, float white);
std::array<float, 3> labToSrgb(const std::array<float, 3>& normLab);
std::array<float, 3> srgbToLab(const std::array<float, 3>& srgb);
uint16_t lab16ChromaToDoc(uint16_t psdVal);
uint16_t lab16ChromaToPsd(uint16_t docVal);

struct PsdFile {
    Header header;
    std::vector<uint8_t> colorModeData;
    std::vector<ImageResource> resources;
    std::optional<LayerInfo> layerInfo;
    LayerInfoPlacement layerInfoPlacement;
    std::optional<GlobalLayerMask> globalLayerMask;
    std::vector<TaggedBlock> globalBlocks;
    std::vector<uint8_t> layerMaskTrailing;
    ImageData imageData;

    static Error fromBytes(const uint8_t* data, size_t len, PsdFile& out);
    static Error fromBytesRecovering(const uint8_t* data, size_t len, PsdFile& out, bool& mergedDamaged, std::string& mergedErr);
    Error toBytes(std::vector<uint8_t>& out) const;
    Error validate() const;

    const std::vector<LayerRecord>& layers() const;
    std::vector<LayerRecord>& layersMut();
    const ImageResource* resource(uint16_t id) const;
    const TaggedBlock* globalBlock(const char key[4]) const;
    std::optional<ResolutionInfo> resolution() const;
    std::optional<bool> hasRealMergedData() const;
    bool mergedHasAlpha() const;
    std::vector<std::string> alphaChannelNames() const;
    Error decodeMerged(std::vector<uint8_t>& out) const;

    std::vector<LayerNode> layerTree() const;
    std::vector<LayerNode> layerTreeMaxDepth(size_t maxDepth) const;
    size_t groupDepth() const;

    Error layerRgba8(size_t index, RgbaImage& out) const;
    std::optional<Error> layerUserMask(size_t index, GrayImage& out) const;
    Error compositeRgba8(RgbaImage& out) const;

    bool operator==(const PsdFile& o) const {
        return header == o.header && colorModeData == o.colorModeData && resources == o.resources &&
               layerInfo == o.layerInfo && layerInfoPlacement == o.layerInfoPlacement &&
               globalLayerMask == o.globalLayerMask && globalBlocks == o.globalBlocks &&
               layerMaskTrailing == o.layerMaskTrailing && imageData == o.imageData;
    }
    bool operator!=(const PsdFile& o) const { return !(*this == o); }
};

// ---- Chimera document import (after PhotoCraft crates/io/src/psd_import.rs)
// Returns true if a valid Chimera Doc was produced. Non-fatal issues are appended to warnings.
bool importPsdFile(const PsdFile& file, Doc& out, std::string& err, std::vector<std::string>* warnings = nullptr, bool* damaged = nullptr);
bool importPsdBytes(const std::vector<uint8_t>& bytes, Doc& out, std::string& err, std::vector<std::string>* warnings = nullptr, bool* damaged = nullptr);
bool loadPsdDoc(const std::string& path, Doc& out, std::string& err, std::vector<std::string>* warnings = nullptr);
bool loadPsdFlatImage(const std::string& path, Image& out, std::string& err);

// Label index mapping between Photoshop lclr and Chimera's LABELS[] menu order.
int psdLabelToChimera(uint16_t lclr);
uint16_t chimeraLabelToPsd(int label);

// ---- Step B: tagged blocks, resources, paths, metadata, effects, adjustments, comps, text, slices ----

// Color & gradient descriptor helpers (after PhotoCraft crates/io/src/blocks.rs, channel_map.rs)
std::array<float, 3> hsbToRgb(float hDeg, float s, float v);
std::optional<std::array<float, 3>> decodeKnownColor(uint16_t space, const std::array<uint16_t, 4>& comps);
std::optional<std::array<float, 3>> colorFromDesc(const Descriptor& d);
Descriptor colorToDesc(const float rgb[3]);

// Blend If (after PhotoCraft crates/io/src/blocks.rs blend_if_from_ranges / ranges_from_blend_if)
void applyBlendIfFromRanges(const BlendingRanges& br, Layer& l);
BlendingRanges rangesFromLayerBlendIf(const Layer& l, size_t channels = 3);

// Layer effects (after PhotoCraft crates/io/src/effects_map.rs)
std::optional<std::pair<bool, std::vector<LayerEffect>>> parseLfx2(const uint8_t* data, size_t len);
std::optional<std::pair<bool, std::vector<LayerEffect>>> parseLrfx(const uint8_t* data, size_t len);
std::vector<uint8_t> writeLfx2(bool masterSwitch, const std::vector<LayerEffect>& effects);

// Adjustment layers (after PhotoCraft crates/io/src/adjust_map.rs & encode.rs)
bool isAdjustmentKey(const std::array<uint8_t, 4>& key);
bool isExtendedBrit(const uint8_t* cged, size_t cgedLen);
std::optional<Adjustment> parseAdjustment(const std::array<uint8_t, 4>& key, const uint8_t* data, size_t len,
                                          const uint8_t* cged, size_t cgedLen, ColorModeValue docMode);
std::vector<std::pair<std::array<uint8_t, 4>, std::vector<uint8_t>>> writeAdjustment(const Adjustment& adj);

// Fill layers (after PhotoCraft crates/io/src/blocks.rs parse_fill / write_fill)
std::optional<Fill> parseFillBlock(const std::array<uint8_t, 4>& key, const uint8_t* data, size_t len);
std::pair<std::array<uint8_t, 4>, std::vector<uint8_t>> writeFillBlock(const Fill& fill);

// Paths & vector masks (after PhotoCraft crates/psd/src/path.rs, crates/io/src/vector_map.rs)
struct PathRecord {
    uint16_t selector = 0;
    std::array<uint8_t, 24> data = {};
    bool isLength() const { return selector == 0 || selector == 3; }
    bool isKnot() const { return selector == 1 || selector == 2 || selector == 4 || selector == 5; }
    bool operator==(const PathRecord& o) const { return selector == o.selector && data == o.data; }
};

struct PsdKnot {
    bool linked = false;
    std::pair<double, double> pre = {0, 0};
    std::pair<double, double> anchor = {0, 0};
    std::pair<double, double> post = {0, 0};
    bool operator==(const PsdKnot& o) const {
        return linked == o.linked && pre == o.pre && anchor == o.anchor && post == o.post;
    }
};

struct PsdSubpath {
    bool closed = true;
    int16_t operation = 1;
    std::vector<PsdKnot> knots;
    bool operator==(const PsdSubpath& o) const {
        return closed == o.closed && operation == o.operation && knots == o.knots;
    }
};

struct PathData {
    std::vector<PathRecord> records;
    static Error fromBytes(const uint8_t* data, size_t len, PathData& out);
    std::vector<uint8_t> toBytes() const;
    bool initialFill() const;
    std::vector<PsdSubpath> subpaths() const;
    static PathData fromSubpaths(const std::vector<PsdSubpath>& subs, bool initialFill);
    bool operator==(const PathData& o) const { return records == o.records; }
};

struct VectorMaskBlock {
    static constexpr uint32_t FLAG_INVERT = 1;
    static constexpr uint32_t FLAG_NOT_LINKED = 2;
    static constexpr uint32_t FLAG_DISABLED = 4;
    uint32_t version = 3;
    uint32_t flags = 0;
    PathData path;
    static Error fromBytes(const uint8_t* data, size_t len, VectorMaskBlock& out);
    std::vector<uint8_t> toBytes() const;
    bool operator==(const VectorMaskBlock& o) const { return version == o.version && flags == o.flags && path == o.path; }
};

double pathFixedToF64(int32_t v);
int32_t pathF64ToFixed(double v);
BezierPath pathFromRecords(const PathData& p, uint32_t w, uint32_t h, bool* outInitialFill = nullptr);
PathData pathToRecords(const BezierPath& p, uint32_t w, uint32_t h, bool initialFill = false);
std::optional<BezierPath> pathFromResource(const uint8_t* data, size_t len, uint32_t w, uint32_t h);
std::optional<BezierPath> pathFromVmsk(const uint8_t* data, size_t len, uint32_t w, uint32_t h, bool& outInverted, uint32_t& outFlags);
std::vector<uint8_t> vmskBytes(const BezierPath& path, bool inverted, uint32_t flags, uint32_t w, uint32_t h);

struct ShapeStrokeInfo {
    bool fillEnabled = true;
    bool strokeEnabled = false;
    float width = 3.0f;
    float color[3] = {0, 0, 0};
};
std::optional<ShapeStrokeInfo> parseVstk(const uint8_t* data, size_t len, float dpi);
std::vector<uint8_t> writeVstk(bool fillEnabled, bool strokeEnabled, const float color[3], float width);

// Metadata shmd (after PhotoCraft crates/psd/src/metadata.rs)
struct MetadataItem {
    std::array<uint8_t, 4> signature = {'8', 'B', 'I', 'M'};
    std::array<uint8_t, 4> key = {0, 0, 0, 0};
    bool copy = false;
    std::array<uint8_t, 3> reserved = {0, 0, 0};
    std::vector<uint8_t> data;
    static MetadataItem make(const char k[4], std::vector<uint8_t> d);
    bool operator==(const MetadataItem& o) const {
        return signature == o.signature && key == o.key && copy == o.copy && reserved == o.reserved && data == o.data;
    }
};
Error parseShmd(const uint8_t* data, size_t len, std::vector<MetadataItem>& out);
std::vector<uint8_t> writeShmd(const std::vector<MetadataItem>& items);

// Artboards & Layer Comps (after PhotoCraft crates/io/src/comps_map.rs)
struct PsdArtboard {
    Rect rect;
    int background = ARTBOARD_WHITE;
    std::string preset;
    bool operator==(const PsdArtboard& o) const {
        return rect.x0 == o.rect.x0 && rect.y0 == o.rect.y0 && rect.x1 == o.rect.x1 && rect.y1 == o.rect.y1 &&
               background == o.background && preset == o.preset;
    }
};
std::optional<PsdArtboard> parseArtboardBlock(const uint8_t* data, size_t len);
std::vector<uint8_t> writeArtboardBlock(const Artboard& a);

struct CmlsSetting {
    std::vector<uint32_t> comps;
    std::optional<bool> visible;
    std::optional<std::pair<int64_t, int64_t>> offset;
};
std::optional<std::vector<CmlsSetting>> parseCmls(const uint8_t* data, size_t len);
void importCompsFromPsd(const PsdFile& file, const std::vector<std::pair<uint32_t, std::pair<bool, const LayerRecord*>>>& recordsByKey,
                        Doc& doc, std::vector<std::string>* warnings);
std::optional<std::vector<uint8_t>> writeCompsResource(const Doc& doc);
std::optional<std::vector<uint8_t>> writeCmlsBlock(const Doc& doc, uint32_t key, bool isGroup, int curX, int curY, uint32_t psdLayerId);

// Text TySh & Txt2 (after PhotoCraft crates/io/src/blocks.rs parse_tysh, crates/text/src/psd/{import,build}.rs & psd_path.rs)
bool parseTyshText(const uint8_t* data, size_t len, float dpi, Text& outText, Fill& outFill);
bool parseTyshText(const uint8_t* data, size_t len, float dpi,
                   const uint8_t* txt2Data, size_t txt2Len,
                   Text& outText, Fill& outFill, std::string* warningOut = nullptr);
std::vector<uint8_t> writeTyshBlock(const Text& text, const Fill& fill, float dpi);

// Slices resource 1050 (after PhotoCraft crates/psd/src/slices.rs, crates/io/src/slices_map.rs)
struct SliceRecord {
    uint32_t id = 0;
    uint32_t groupId = 0;
    uint32_t origin = 2; // 0 auto, 1 layer, 2 user
    std::optional<uint32_t> layerId;
    std::string name;
    uint32_t kind = 1;
    Rect rect;
};
bool parseSlicesResource(const uint8_t* data, size_t len, std::vector<SliceRecord>& out);
std::vector<uint8_t> writeSlicesResource(const Doc& doc);

// ---- Step C: Chimera Doc -> PSD/PSB export (after PhotoCraft crates/io/src/psd_export.rs) ----
struct PsdExportOptions {
    bool forcePsb = false;
    bool sizeLimitPsb = true;
    bool mergedMatte = true;
    Compression mergedCompression = Compression::Rle;
    bool maximizeCompatibility = true;
    uint64_t psdSizeLimit = (2ull * 1024ull * 1024ull * 1024ull) - (1024ull * 1024ull); // 2 GiB - 1 MiB headroom
};
Error exportDocToPsd(const Doc& doc, PsdFile& out, const PsdExportOptions& opts = {}, std::vector<std::string>* warnings = nullptr);
Error exportPsdBytes(const Doc& doc, std::vector<uint8_t>& out, const PsdExportOptions& opts = {}, std::vector<std::string>* warnings = nullptr);
bool savePsdDoc(const Doc& doc, const std::string& path, std::string& err, std::vector<std::string>* warnings = nullptr);

} // namespace Psd
