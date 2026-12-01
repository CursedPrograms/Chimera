// Chimera - PSD/PSB document importer.
// Ported from PhotoCraft (github.com/storytold/photocraft, crates/io/src/psd_import.rs, MIT OR Apache-2.0).

#include "psd.h"
#include "blend.h"
#include "util.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>

namespace Psd {

namespace {

inline uint16_t readBe16(const uint8_t* p) {
    return uint16_t((uint16_t(p[0]) << 8) | uint16_t(p[1]));
}

inline uint32_t readBe32(const uint8_t* p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}

// after PhotoCraft (crates/io/src/psd_import.rs selected_real_mask)
std::optional<RealMask> selectedRealMask(const LayerRecord& rec) {
    if (!rec.channel(CHANNEL_REAL_USER_MASK)) return std::nullopt;
    const LayerMask* lm = rec.layerMask();
    if (!lm) return std::nullopt;
    return lm->real;
}

// Sample a decoded PSD mask plane (at mrect, with defaultVal outside) into a target rect (tx, ty, tw, th).
std::vector<uint8_t> sampleMaskToRect(const GrayImage& maskImg, int tx, int ty, int tw, int th, float density) {
    auto applyDensity = [&](uint8_t v) -> uint8_t {
        if (density >= 1.0f) return v;
        const float f = (float(v) / 255.0f) * density + (1.0f - density);
        return to8(f);
    };
    const uint8_t fillVal = applyDensity(maskImg.defaultValue);
    std::vector<uint8_t> out(size_t(tw) * size_t(th), fillVal);
    if (maskImg.width == 0 || maskImg.height == 0 || maskImg.data.empty()) return out;

    const int64_t mx0 = maskImg.left;
    const int64_t my0 = maskImg.top;
    const int64_t mx1 = mx0 + int64_t(maskImg.width);
    const int64_t my1 = my0 + int64_t(maskImg.height);

    const int64_t ix0 = (std::max)(int64_t(tx), mx0);
    const int64_t iy0 = (std::max)(int64_t(ty), my0);
    const int64_t ix1 = (std::min)(int64_t(tx) + int64_t(tw), mx1);
    const int64_t iy1 = (std::min)(int64_t(ty) + int64_t(th), my1);

    for (int64_t cy = iy0; cy < iy1; ++cy) {
        const size_t sy = size_t(cy - my0);
        const size_t dy = size_t(cy - ty);
        for (int64_t cx = ix0; cx < ix1; ++cx) {
            const size_t sx = size_t(cx - mx0);
            const size_t dx = size_t(cx - tx);
            out[dy * size_t(tw) + dx] = applyDensity(maskImg.data[sy * size_t(maskImg.width) + sx]);
        }
    }
    return out;
}

// after PhotoCraft (crates/io/src/psd_import.rs flat_composite)
Error flatComposite(const PsdFile& file, RgbaImage& out, uint64_t cap) {
    Error e = file.compositeRgba8(out);
    if (!e) return Error::none();
    if (e.kind == ErrorKind::LimitExceeded || e.kind == ErrorKind::OutOfMemory) return e;

    // Fallback for Multichannel / modes compositeRgba8 doesn't handle directly:
    // map first up to 3 channels to R, G, B.
    const Header& h = file.header;
    const size_t w = h.width;
    const size_t hh = h.height;
    const uint64_t outLen = uint64_t(w) * uint64_t(hh) * 4u;
    if (w == 0 || hh == 0 || outLen / 4u / uint64_t(w) != uint64_t(hh) || outLen > cap) {
        return Error::make(ErrorKind::LimitExceeded, "RGBA output exceeds MAX_DECODED_BYTES");
    }
    std::vector<uint8_t> all;
    if (Error de = file.decodeMerged(all)) return de;
    const size_t plane = h.rowBytes() * hh;
    out.left = 0;
    out.top = 0;
    out.width = h.width;
    out.height = h.height;
    out.data.assign(size_t(outLen), 255);
    const size_t chCount = (std::min)(size_t(3), size_t(h.channels));
    for (size_t c = 0; c < chCount; ++c) {
        if ((c + 1) * plane > all.size()) return Error::make(ErrorKind::Invalid, "channel size mismatch");
        std::vector<uint8_t> p;
        if (Error pe = planeToU8(all.data() + c * plane, plane, h.depth, w, hh, p)) return pe;
        const size_t n = (std::min)(p.size(), w * hh);
        for (size_t i = 0; i < n; ++i) out.data[i * 4 + c] = p[i];
    }
    return Error::none();
}

struct ImportCtx {
    const PsdFile& file;
    Doc& doc;
    std::vector<std::string>* warnings = nullptr;
    bool* damaged = nullptr;
    int nextGroupId = 1;

    void warn(const std::string& msg) {
        if (warnings) warnings->push_back(msg);
    }
    void warnDamaged(const std::string& msg) {
        if (damaged) *damaged = true;
        warn(msg);
    }

    // Decode a record's user mask (real mask -3 if present, else -2), sampling into (tx, ty, tw, th).
    bool extractMask(const LayerRecord& rec, const std::string& name, int tx, int ty, int tw, int th,
                     std::vector<uint8_t>& outMask, bool& outMaskOn) {
        const LayerMask* lm = rec.layerMask();
        if (!lm) return false;
        int16_t id = 0;
        PsdRect mrect;
        uint8_t defColor = 0;
        uint8_t mflags = 0;
        if (auto rm = selectedRealMask(rec)) {
            id = CHANNEL_REAL_USER_MASK;
            mrect = rm->rect;
            defColor = rm->background;
            mflags = rm->flags;
        } else if (rec.channel(CHANNEL_USER_MASK)) {
            id = CHANNEL_USER_MASK;
            mrect = lm->rect;
            defColor = lm->defaultColor;
            mflags = lm->flags;
        } else {
            return false;
        }

        GrayImage gray;
        gray.left = mrect.left;
        gray.top = mrect.top;
        gray.defaultValue = defColor;
        if (!mrect.isEmpty()) {
            size_t mw = 0, mh = 0;
            if (Error e = mrect.size(mw, mh)) {
                warnDamaged("layer \"" + name + "\": mask channel could not be decoded (" + e.message + ")");
            } else {
                std::vector<uint8_t> raw;
                if (Error e = rec.decodeChannel(id, file.header.depth, file.header.version, raw)) {
                    warnDamaged("layer \"" + name + "\": mask channel " + std::to_string(id) + " could not be decoded (" + e.message + ")");
                } else if (Error pe = planeToU8(raw.data(), raw.size(), file.header.depth, mw, mh, gray.data)) {
                    warnDamaged("layer \"" + name + "\": mask channel " + std::to_string(id) + " could not be decoded (" + pe.message + ")");
                    gray.data.clear();
                } else {
                    gray.width = uint32_t(mw);
                    gray.height = uint32_t(mh);
                }
            }
        }
        float density = 1.0f;
        if (lm->parameters.has_value() && lm->parameters->userDensity.has_value()) {
            density = float(*lm->parameters->userDensity) / 255.0f;
        }
        outMask = sampleMaskToRect(gray, tx, ty, tw, th, density);
        outMaskOn = ((mflags & LayerMask::FLAG_DISABLED) == 0);
        return true;
    }

    // after PhotoCraft (crates/io/src/psd_import.rs Ctx::layer_from_record)
    void importLeaf(size_t recIndex, int parentGroupId) {
        const LayerRecord& rec = file.layers()[recIndex];
        Layer l;
        l.name = rec.displayName();
        l.groupId = parentGroupId;
        l.visible = rec.isVisible();
        l.opacity = float(rec.opacity) / 255.0f;
        l.fillOpacity = float(rec.fillOpacity()) / 255.0f;
        l.clip = (rec.clipping != 0);

        bool unknownBlend = false;
        l.blend = psdBlendToChimera(rec.blendMode, nullptr, &unknownBlend);
        if (unknownBlend) {
            warn("layer \"" + l.name + "\": unknown blend mode; using Normal");
        }
        if (auto id = rec.layerId()) l.uid = *id;
        if (const auto* b = rec.block("lclr")) {
            if (auto v = b->parseSheetColor()) l.label = psdLabelToChimera(*v);
        }
        if (const auto* b = rec.block("knko")) {
            if (auto v = b->parseFlagByte()) l.knockout = std::clamp(int(*v), 0, 2);
        }
        if (const auto* b = rec.block("infx")) {
            if (auto v = b->parseFlagByte()) l.blendInterior = (*v != 0);
        }
        if (const auto* b = rec.block("tsly")) {
            if (auto v = b->parseFlagByte()) l.transparencyShapes = (*v != 0);
        }

        // Decode raster pixels if the layer has non-empty bounds.
        bool hasPixels = false;
        if (!rec.rect.isEmpty()) {
            size_t rw = 0, rh = 0;
            if (Error se = rec.rect.size(rw, rh)) {
                warnDamaged("layer \"" + l.name + "\": invalid layer bounds (" + se.message + ")");
            } else {
                // Check that at least one color or transparency channel is present (PhotoCraft #755).
                bool anyColorOrAlpha = (rec.channel(CHANNEL_TRANSPARENCY) != nullptr);
                const size_t cc = file.header.colorMode.colorChannels().value_or(3);
                for (size_t c = 0; c < cc; ++c) {
                    if (rec.channel(int16_t(c)) != nullptr) { anyColorOrAlpha = true; break; }
                }
                if (!anyColorOrAlpha) {
                    warnDamaged("layer \"" + l.name + "\": no channel data for its bounds; treated as empty");
                } else {
                    RgbaImage rgba;
                    if (Error e = file.layerRgba8(recIndex, rgba)) {
                        warnDamaged("layer \"" + l.name + "\": channel could not be decoded (" + e.message + "); treated as empty");
                    } else {
                        l.x = rgba.left;
                        l.y = rgba.top;
                        l.img = Image(int(rgba.width), int(rgba.height));
                        l.img.px = std::move(rgba.data);
                        hasPixels = true;
                    }
                }
            }
        }
        if (!hasPixels) {
            l.x = 0;
            l.y = 0;
            l.img = Image(doc.w, doc.h);
        }

        // Extract user mask onto the layer's pixel rect.
        std::vector<uint8_t> mask;
        bool maskOn = true;
        if (extractMask(rec, l.name, l.x, l.y, l.img.w, l.img.h, mask, maskOn)) {
            l.mask = std::move(mask);
            l.hasMask = true;
            l.maskOn = maskOn;
        }

        doc.layers.push_back(std::move(l));
    }

    // after PhotoCraft (crates/io/src/psd_import.rs Ctx::build)
    void importNodes(const std::vector<LayerNode>& nodes, int parentGroupId, size_t depth) {
        for (const auto& node : nodes) {
            if (!node.isGroup) {
                importLeaf(node.index, parentGroupId);
                continue;
            }
            const LayerRecord& rec = file.layers()[node.index];
            LayerGroup grp;
            grp.id = nextGroupId++;
            grp.parentId = parentGroupId;
            grp.stackIndex = int(doc.layers.size());
            grp.name = rec.displayName();
            grp.opacity = float(rec.opacity) / 255.0f;
            grp.visible = rec.isVisible();

            auto sd = rec.sectionDivider();
            grp.expanded = !sd.has_value() || !sd->isClosedFolder();
            const PsdBlendMode bm = (sd.has_value() && sd->blendMode.has_value()) ? *sd->blendMode : rec.blendMode;
            bool isPass = false;
            bool unknownBlend = false;
            grp.blend = psdBlendToChimera(bm, &isPass, &unknownBlend);
            grp.passThrough = isPass;
            if (unknownBlend) warn("group \"" + grp.name + "\": unknown blend mode; using Normal");

            if (const auto* b = rec.block("lspf")) {
                if (auto v = b->parseProtection()) grp.locked = (*v != 0);
            }
            if (const auto* b = rec.block("knko")) {
                if (auto v = b->parseFlagByte()) grp.knockout = std::clamp(int(*v), 0, 2);
            }
            std::vector<uint8_t> gmask;
            bool gmaskOn = true;
            if (extractMask(rec, grp.name, 0, 0, doc.w, doc.h, gmask, gmaskOn)) {
                grp.mask = std::move(gmask);
                grp.hasMask = true;
                grp.maskOn = gmaskOn;
            }

            const int thisGroupId = grp.id;
            doc.groups.push_back(std::move(grp));

            if (depth >= MAX_GROUP_DEPTH) {
                warn("group \"" + rec.displayName() + "\" nests deeper than " + std::to_string(MAX_GROUP_DEPTH) + "; its contents were not imported");
            } else {
                importNodes(node.children, thisGroupId, depth + 1);
            }
        }
    }
};

} // namespace

// after PhotoCraft (crates/io/src/psd_import.rs psd_to_document_global)
bool importPsdFile(const PsdFile& file, Doc& out, std::string& err, std::vector<std::string>* warnings, bool* damaged) {
    if (damaged) *damaged = false;
    if (Error e = file.header.validate()) {
        err = e.message;
        return false;
    }
    if (file.header.width > uint32_t((std::numeric_limits<int>::max)()) ||
        file.header.height > uint32_t((std::numeric_limits<int>::max)())) {
        err = "PSD dimensions exceed Chimera's canvas limit";
        return false;
    }

    Doc doc;
    doc.w = int(file.header.width);
    doc.h = int(file.header.height);
    doc.dpi = 72.0f;

    if (auto ri = file.resolution()) {
        const double hres = ri->hRes();
        if (std::isfinite(hres) && hres > 0.0) doc.dpi = float(hres);
    }
    if (const auto* r = file.resource(ResId::GLOBAL_ANGLE)) {
        if (r->data.size() >= 4) doc.light.angle = float(int32_t(readBe32(r->data.data())));
    }
    if (const auto* r = file.resource(ResId::GLOBAL_ALTITUDE)) {
        if (r->data.size() >= 4) doc.light.altitude = float(int32_t(readBe32(r->data.data())));
    }

    const ColorModeValue cm = file.header.colorMode;
    const bool layeredMode = (cm == ColorMode::Rgb || cm == ColorMode::Grayscale ||
                              cm == ColorMode::Cmyk || cm == ColorMode::Lab) && file.header.depth != 1;
    if (!cm.isKnown() && warnings) {
        warnings->push_back("unknown color mode " + std::to_string(cm.raw) + "; importing as RGB");
    }

    ImportCtx cx{file, doc, warnings, damaged, 1};

    if (layeredMode && !file.layers().empty()) {
        auto tree = file.layerTreeMaxDepth(MAX_GROUP_DEPTH);
        cx.importNodes(tree, 0, 0);
    }

    // Fallback to merged image when flat, non-layered mode, or no leaf layers exist.
    if (doc.layers.empty()) {
        if (!layeredMode && !file.layers().empty()) {
            cx.warn("non-layered color mode imported flattened");
        }
        RgbaImage merged;
        if (Error e = flatComposite(file, merged, MAX_DECODED_BYTES)) {
            if (e.kind == ErrorKind::LimitExceeded || e.kind == ErrorKind::OutOfMemory) {
                err = e.message;
                return false;
            }
            cx.warnDamaged("merged image could not be decoded: " + e.message);
            Layer bg = emptyLayer(doc, "Background");
            doc.layers.push_back(std::move(bg));
        } else {
            // Apply indexed transparency index (resource 1047) if present.
            if (cm == ColorMode::Indexed) {
                const auto* tr = file.resource(ResId::TRANSPARENCY_INDEX);
                if (tr && tr->data.size() >= 2) {
                    const uint16_t tidx = readBe16(tr->data.data());
                    uint16_t count = 256;
                    if (const auto* cnt = file.resource(ResId::COLOR_TABLE_COUNT)) {
                        if (cnt->data.size() >= 2) count = std::clamp<uint16_t>(readBe16(cnt->data.data()), 1, 256);
                    }
                    if (tidx < count) {
                        std::vector<uint8_t> all;
                        if (!file.decodeMerged(all)) {
                            const size_t n = (std::min)(all.size(), size_t(doc.w) * size_t(doc.h));
                            for (size_t i = 0; i < n; ++i) {
                                if (all[i] == uint8_t(tidx)) merged.data[i * 4 + 3] = 0;
                            }
                        }
                    }
                }
            }
            Layer bg;
            bg.name = "Background";
            bg.x = 0;
            bg.y = 0;
            bg.img = Image(int(merged.width), int(merged.height));
            bg.img.px = std::move(merged.data);
            doc.layers.push_back(std::move(bg));
        }
    }

    // Active layer from resource 1024 (LAYER_STATE) if valid, else top layer.
    doc.active = int(doc.layers.size()) - 1;
    if (const auto* r = file.resource(ResId::LAYER_STATE)) {
        if (r->data.size() >= 2) {
            const int target = int(readBe16(r->data.data()));
            if (target >= 0 && target < int(doc.layers.size())) doc.active = target;
        }
    }
    ensureLayerUids(doc);
    out = std::move(doc);
    return true;
}

bool importPsdBytes(const std::vector<uint8_t>& bytes, Doc& out, std::string& err, std::vector<std::string>* warnings, bool* damaged) {
    PsdFile file;
    bool mergedDmg = false;
    std::string mergedErr;
    if (Error e = PsdFile::fromBytesRecovering(bytes.data(), bytes.size(), file, mergedDmg, mergedErr)) {
        err = e.message.empty() ? "Can't read PSD file" : ("Can't read PSD: " + e.message);
        return false;
    }
    bool localDamaged = mergedDmg;
    if (mergedDmg && warnings) {
        warnings->push_back("merged image could not be decoded; opened the available layers instead: " + mergedErr);
    }
    bool importDamaged = false;
    if (!importPsdFile(file, out, err, warnings, &importDamaged)) return false;
    if (damaged) *damaged = localDamaged || importDamaged;
    return true;
}

bool loadPsdDoc(const std::string& path, Doc& out, std::string& err, std::vector<std::string>* warnings) {
    std::ifstream f(u8path(path), std::ios::binary);
    if (!f) { err = "Can't open " + path; return false; }
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), {});
    if (!importPsdBytes(bytes, out, err, warnings)) return false;
    out.path = path;
    return true;
}

bool loadPsdFlatImage(const std::string& path, Image& out, std::string& err) {
    Doc d;
    if (!loadPsdDoc(path, d, err)) return false;
    composite(d, out, {0, 0, d.w, d.h}, false);
    return true;
}

} // namespace Psd
