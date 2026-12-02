// Chimera - PSD/PSB document exporter.
// Ported from PhotoCraft (github.com/storytold/photocraft, crates/io/src/psd_export.rs and
// crates/io/src/psd_export/{document,merged,resources,estimate}.rs, MIT OR Apache-2.0).

#include "psd.h"
#include "blend.h"
#include "util.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <unordered_map>
#include <unordered_set>

namespace Psd {

namespace {

inline uint8_t q255(float v) {
    v = std::clamp(v, 0.0f, 1.0f);
    return uint8_t(int(v * 255.0f + 0.5f));
}

inline std::vector<uint8_t> be16Bytes(uint16_t v) {
    return {uint8_t(v >> 8), uint8_t(v)};
}

inline std::vector<uint8_t> be32Bytes(uint32_t v) {
    return {uint8_t(v >> 24), uint8_t(v >> 16), uint8_t(v >> 8), uint8_t(v)};
}

// Legacy ASCII layer/resource name (after PhotoCraft crates/io/src/psd_export/resources.rs legacy_name)
std::vector<uint8_t> legacyName(const std::string& s) {
    std::vector<uint8_t> out;
    out.reserve((std::min)(s.size(), size_t(255)));
    for (unsigned char c : s) {
        if (out.size() >= 255) break;
        out.push_back((c >= 0x20 && c < 0x7F) ? c : uint8_t('?'));
    }
    return out;
}

// Compute tight non-transparent bounding box inside img (local coordinates [x0, x1) x [y0, y1)).
bool tightPixelBounds(const Image& img, int& x0, int& y0, int& x1, int& y1) {
    if (img.w <= 0 || img.h <= 0 || img.px.size() < size_t(img.w) * size_t(img.h) * 4) return false;
    int minX = img.w, minY = img.h, maxX = -1, maxY = -1;
    for (int y = 0; y < img.h; ++y) {
        const uint8_t* row = img.px.data() + size_t(y) * size_t(img.w) * 4;
        for (int x = 0; x < img.w; ++x) {
            if (row[x * 4 + 3] != 0) {
                if (x < minX) minX = x;
                if (x > maxX) maxX = x;
                if (y < minY) minY = y;
                if (y > maxY) maxY = y;
            }
        }
    }
    if (maxX < minX || maxY < minY) return false;
    x0 = minX;
    y0 = minY;
    x1 = maxX + 1;
    y1 = maxY + 1;
    return true;
}

// after PhotoCraft (crates/io/src/psd_export/resources.rs path_resources)
std::vector<ImageResource> buildPathResources(const Doc& doc, std::vector<std::string>* warnings) {
    std::vector<ImageResource> out;
    const uint32_t w = uint32_t(doc.w);
    const uint32_t h = uint32_t(doc.h);
    const size_t maxSaved = size_t(ResId::SAVED_PATH_LAST - ResId::SAVED_PATH_FIRST + 1);
    if (doc.paths.size() > maxSaved && warnings) {
        warnings->push_back("only " + std::to_string(maxSaved) + " saved paths fit in PSD; the rest were dropped");
    }
    const size_t count = (std::min)(doc.paths.size(), maxSaved);
    for (size_t i = 0; i < count; ++i) {
        auto data = pathToRecords(doc.paths[i].path, w, h, false).toBytes();
        ImageResource r = ImageResource::make(uint16_t(ResId::SAVED_PATH_FIRST + i), std::move(data));
        r.name = legacyName(doc.paths[i].name);
        out.push_back(std::move(r));
    }
    if (!doc.workPath.empty()) {
        auto data = pathToRecords(doc.workPath, w, h, false).toBytes();
        out.push_back(ImageResource::make(ResId::WORK_PATH, std::move(data)));
    }
    if (!doc.clippingPath.name.empty()) {
        std::vector<uint8_t> data;
        auto nm = legacyName(doc.clippingPath.name);
        data.push_back(uint8_t(nm.size()));
        data.insert(data.end(), nm.begin(), nm.end());
        const uint32_t flatFixed = uint32_t(std::llround((std::max)(0.0f, doc.clippingPath.flatness) * 65536.0f));
        auto fb = be32Bytes(flatFixed);
        data.insert(data.end(), fb.begin(), fb.end());
        out.push_back(ImageResource::make(ResId::CLIPPING_PATH, std::move(data)));
    }
    return out;
}

// Pad a layer-level tagged block to an even length inside data (after PhotoCraft psd_export.rs #200).
void padLayerBlocks(std::vector<TaggedBlock>& blocks) {
    for (auto& b : blocks) {
        if ((b.data.size() & 1u) != 0 && !b.padding.has_value()) {
            b.data.push_back(0);
        }
    }
}

struct ExportCtx {
    const Doc& doc;
    Version version = Version::Psd;
    std::vector<std::string>* warnings = nullptr;
    uint32_t nextId = 1;
    std::unordered_set<uint32_t> usedIds;
    std::unordered_map<int, uint32_t> leafPsdIds;   // layer index -> PSD lyid
    std::unordered_map<int, uint32_t> groupPsdIds;  // group id -> PSD lyid
    std::vector<LayerRecord> records;

    void warn(const std::string& msg) {
        if (warnings) warnings->push_back(msg);
    }

    uint32_t freshId() {
        for (;;) {
            uint32_t cand = nextId;
            nextId = (nextId == 0xFFFFFFFFu) ? 1u : (nextId + 1u);
            if (cand != 0 && usedIds.insert(cand).second) return cand;
        }
    }

    // Reserve existing layer uids first so they survive round-trips intact.
    void assignIds() {
        for (size_t i = 0; i < doc.layers.size(); ++i) {
            const uint32_t uid = doc.layers[i].uid;
            if (uid != 0 && usedIds.insert(uid).second) {
                leafPsdIds[int(i)] = uid;
                if (uid >= nextId && uid < 0xFFFFFFFFu) nextId = uid + 1;
            }
        }
        for (size_t i = 0; i < doc.layers.size(); ++i) {
            if (!leafPsdIds.count(int(i))) leafPsdIds[int(i)] = freshId();
        }
        for (const auto& g : doc.groups) {
            groupPsdIds[g.id] = freshId();
        }
    }

    ChannelData encodeChannel(int16_t id, const uint8_t* plane, size_t len, size_t w, size_t h) const {
        const Compression comp = (w == 0 || h == 0) ? Compression::Raw : Compression::Rle;
        ChannelData cd;
        if (!ChannelData::encode(id, comp, plane, len, w, h, 8, version, cd)) return cd;
        if (!ChannelData::encode(id, Compression::Raw, plane, len, w, h, 8, version, cd)) return cd;
        cd.id = id;
        cd.compression = Compression::Raw;
        cd.data.assign(plane, plane + len);
        return cd;
    }

    std::vector<ChannelData> emptyChannels() const {
        std::vector<ChannelData> ch;
        ch.reserve(4);
        for (int16_t id : {int16_t(-1), int16_t(0), int16_t(1), int16_t(2)}) {
            ch.push_back(encodeChannel(id, nullptr, 0, 0, 0));
        }
        return ch;
    }

    // Encode RGBA8 pixels from img (cropped to tight non-transparent rect), returning (PsdRect, channels).
    std::pair<PsdRect, std::vector<ChannelData>> encodePixelChannels(const Image& img, int baseX, int baseY) const {
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        if (!tightPixelBounds(img, x0, y0, x1, y1)) {
            return {PsdRect{}, emptyChannels()};
        }
        const size_t w = size_t(x1 - x0);
        const size_t h = size_t(y1 - y0);
        const size_t n = w * h;
        std::vector<uint8_t> aPlane(n), rPlane(n), gPlane(n), bPlane(n);
        for (size_t y = 0; y < h; ++y) {
            const uint8_t* src = img.at(x0, y0 + int(y));
            const size_t rowOff = y * w;
            for (size_t x = 0; x < w; ++x) {
                rPlane[rowOff + x] = src[x * 4 + 0];
                gPlane[rowOff + x] = src[x * 4 + 1];
                bPlane[rowOff + x] = src[x * 4 + 2];
                aPlane[rowOff + x] = src[x * 4 + 3];
            }
        }
        PsdRect rect{baseY + y0, baseX + x0, baseY + y1, baseX + x1};
        std::vector<ChannelData> ch;
        ch.reserve(4);
        ch.push_back(encodeChannel(CHANNEL_TRANSPARENCY, aPlane.data(), aPlane.size(), w, h));
        ch.push_back(encodeChannel(0, rPlane.data(), rPlane.size(), w, h));
        ch.push_back(encodeChannel(1, gPlane.data(), gPlane.size(), w, h));
        ch.push_back(encodeChannel(2, bPlane.data(), bPlane.size(), w, h));
        return {rect, std::move(ch)};
    }

    // Encode an 8-bit mask covering [mx, mx + mw) x [my, my + mh).
    std::pair<MaskData, ChannelData> encodeMask(const std::vector<uint8_t>& mask, int mx, int my, int mw, int mh, bool maskOn) const {
        const bool valid = (mw > 0 && mh > 0 && mask.size() >= size_t(mw) * size_t(mh));
        uint8_t flags = maskOn ? 0 : LayerMask::FLAG_DISABLED;
        PsdRect rect = valid ? PsdRect{my, mx, my + mh, mx + mw} : PsdRect{};
        uint8_t defaultColor = 255;
        if (valid) {
            const uint8_t c00 = mask[0];
            const uint8_t c10 = mask[size_t(mw - 1)];
            const uint8_t c01 = mask[size_t(mh - 1) * size_t(mw)];
            const uint8_t c11 = mask[size_t(mh - 1) * size_t(mw) + size_t(mw - 1)];
            if (c00 == 0 && c10 == 0 && c01 == 0 && c11 == 0) defaultColor = 0;
        }
        LayerMask lm = LayerMask::make(rect, defaultColor, flags);
        lm.trailing = {0, 0};
        MaskData md;
        md.kind = MaskData::Parsed;
        md.mask = std::move(lm);
        ChannelData cd = valid
            ? encodeChannel(CHANNEL_USER_MASK, mask.data(), size_t(mw) * size_t(mh), size_t(mw), size_t(mh))
            : encodeChannel(CHANNEL_USER_MASK, nullptr, 0, 0, 0);
        return {std::move(md), std::move(cd)};
    }

    // Emit one leaf LayerRecord (after PhotoCraft psd_export.rs Ex::record & content_blocks).
    void emitLeaf(int layerIdx) {
        const Layer& l = doc.layers[layerIdx];
        const uint32_t psdId = leafPsdIds[layerIdx];

        PsdRect rect;
        std::vector<ChannelData> channels;
        if (l.isAdjust()) {
            rect = PsdRect{};
            channels = emptyChannels();
        } else {
            auto pc = encodePixelChannels(l.img, l.x, l.y);
            rect = pc.first;
            channels = std::move(pc.second);
        }

        MaskData mask;
        if (l.hasMask && l.img.w > 0 && l.img.h > 0 && l.mask.size() >= size_t(l.img.w) * size_t(l.img.h)) {
            auto mk = encodeMask(l.mask, l.x, l.y, l.img.w, l.img.h, l.maskOn);
            mask = std::move(mk.first);
            channels.push_back(std::move(mk.second));
        }

        LayerFlags flags{LayerFlags::BIT4_USEFUL};
        if (l.isAdjust()) flags.raw |= LayerFlags::PIXEL_DATA_IRRELEVANT;
        flags.setHidden(!l.visible);

        std::vector<TaggedBlock> blocks;
        blocks.push_back(TaggedBlock::unicodeName(l.name));
        blocks.push_back(TaggedBlock::layerId(psdId));
        if (l.label != 0) blocks.push_back(TaggedBlock::sheetColor(chimeraLabelToPsd(l.label)));
        blocks.push_back(TaggedBlock::fillOpacity(q255(l.fillOpacity)));
        if (l.knockout != KNOCKOUT_NONE) blocks.push_back(TaggedBlock::flagBlock("knko", uint8_t(l.knockout)));
        if (l.blendInterior) blocks.push_back(TaggedBlock::flagBlock("infx", 1));
        if (!l.transparencyShapes) blocks.push_back(TaggedBlock::flagBlock("tsly", 0));

        // Layer effects (lfx2)
        if (!l.effects.empty()) {
            blocks.push_back(TaggedBlock::make("lfx2", writeLfx2(l.effectsOn, l.effects)));
        }

        // Content blocks: adjustment / text / shape / fill
        if (l.isAdjust()) {
            auto adjBlocks = writeAdjustment(l.adj);
            if (adjBlocks.empty()) {
                warn("layer \"" + l.name + "\": adjustment could not be written to PSD");
            }
            if (l.adj.kind == ADJ_COLOR_LOOKUP && l.adj.flag) {
                warn("layer \"" + l.name + "\": Color Lookup tetrahedral interpolation is saved as trilinear (PSD has no interpolation setting)");
            }
            for (auto& kv : adjBlocks) {
                TaggedBlock tb;
                tb.key = kv.first;
                tb.data = std::move(kv.second);
                blocks.push_back(std::move(tb));
            }
        } else if (l.isText()) {
            blocks.push_back(TaggedBlock::make("TySh", writeTyshBlock(l.text, l.fill, doc.dpi)));
        } else if (l.isShape()) {
            if (l.fill.kind != FILL_NONE) {
                auto [fk, fd] = writeFillBlock(l.fill);
                while (fd.size() % 4 != 0) fd.push_back(0);
                TaggedBlock tb;
                tb.key = fk;
                tb.data = std::move(fd);
                blocks.push_back(std::move(tb));
            }
            BezierPath bp = shapeToBezierPath(l.shape);
            blocks.push_back(TaggedBlock::make("vmsk", vmskBytes(bp, false, 0, uint32_t(doc.w), uint32_t(doc.h))));
            blocks.push_back(TaggedBlock::make("vstk", writeVstk(l.shape.fillOn, l.shape.strokeOn, l.shape.stroke, l.shape.strokeWidth)));
        } else if (l.isFill()) {
            auto [fk, fd] = writeFillBlock(l.fill);
            while (fd.size() % 4 != 0) fd.push_back(0);
            TaggedBlock tb;
            tb.key = fk;
            tb.data = std::move(fd);
            blocks.push_back(std::move(tb));
        }

        // Layer Comps per-layer cmls inside shmd
        if (!doc.comps.empty()) {
            const uint32_t compKey = l.uid != 0 ? l.uid : psdId;
            if (auto cmls = writeCmlsBlock(doc, compKey, false, l.x, l.y, psdId)) {
                blocks.push_back(TaggedBlock::make("shmd", writeShmd({MetadataItem::make("cmls", std::move(*cmls))})));
            }
        }

        padLayerBlocks(blocks);

        LayerRecord rec;
        rec.rect = rect;
        rec.channels = std::move(channels);
        rec.blendMode = chimeraBlendToPsd(l.blend);
        rec.opacity = q255(l.opacity);
        rec.clipping = l.clip ? 1 : 0;
        rec.flags = flags;
        rec.filler = 0;
        rec.mask = std::move(mask);
        rec.blendingRanges = rangesFromLayerBlendIf(l, 3);
        rec.name = legacyName(l.name);
        rec.blocks = std::move(blocks);
        records.push_back(std::move(rec));
    }

    // Emit a group (BoundingDivider, then children bottom-to-top, then Group Folder).
    void emitGroup(const LayerGroup& grp) {
        // 1. Bounding divider (bottom of group)
        {
            LayerRecord div;
            div.channels = emptyChannels();
            div.blendMode = PsdBlendMode(BlendModeKind::Normal);
            div.opacity = 255;
            div.flags = LayerFlags{uint8_t(LayerFlags::BIT4_USEFUL | LayerFlags::PIXEL_DATA_IRRELEVANT)};
            div.blendingRanges = BlendingRanges::full(3);
            div.name = legacyName("</Layer group>");
            div.blocks.push_back(TaggedBlock::unicodeName("</Layer group>"));
            div.blocks.push_back(TaggedBlock::layerId(freshId()));
            div.blocks.push_back(TaggedBlock::sectionDivider(uint32_t(SectionType::BoundingDivider), std::nullopt));
            padLayerBlocks(div.blocks);
            records.push_back(std::move(div));
        }

        // 2. Children bottom-to-top
        emitChildren(grp.id);

        // 3. Group folder record (top of group)
        const uint32_t psdId = groupPsdIds[grp.id];
        LayerRecord folder;
        folder.channels = emptyChannels();
        const PsdBlendMode grpBm = grp.passThrough ? PsdBlendMode(BlendModeKind::PassThrough) : chimeraBlendToPsd(grp.blend);
        folder.blendMode = grp.passThrough ? PsdBlendMode(BlendModeKind::Normal) : grpBm;
        folder.opacity = q255(grp.opacity);
        folder.flags = LayerFlags{uint8_t(LayerFlags::BIT4_USEFUL | LayerFlags::PIXEL_DATA_IRRELEVANT)};
        folder.flags.setHidden(!grp.visible);
        Layer styleOf; groupStyleToLayer(grp, styleOf);
        folder.blendingRanges = rangesFromLayerBlendIf(styleOf, 3);
        folder.name = legacyName(grp.name);

        if (grp.hasMask && doc.w > 0 && doc.h > 0 && grp.mask.size() >= size_t(doc.w) * size_t(doc.h)) {
            auto mk = encodeMask(grp.mask, 0, 0, doc.w, doc.h, grp.maskOn);
            folder.mask = std::move(mk.first);
            folder.channels.push_back(std::move(mk.second));
        }

        folder.blocks.push_back(TaggedBlock::unicodeName(grp.name));
        folder.blocks.push_back(TaggedBlock::layerId(psdId));
        const uint32_t divKind = grp.expanded ? uint32_t(SectionType::OpenFolder) : uint32_t(SectionType::ClosedFolder);
        folder.blocks.push_back(TaggedBlock::sectionDivider(divKind, grpBm));
        if (grp.locked) folder.blocks.push_back(TaggedBlock::protection(0x80000000u)); // all locked
        if (grp.knockout != KNOCKOUT_NONE) folder.blocks.push_back(TaggedBlock::flagBlock("knko", uint8_t(grp.knockout)));
        if (grp.fillOpacity < 1.0f) folder.blocks.push_back(TaggedBlock::fillOpacity(q255(grp.fillOpacity)));
        if (!grp.effects.empty()) folder.blocks.push_back(TaggedBlock::make("lfx2", writeLfx2(grp.effectsOn, grp.effects)));

        // Artboard block if this group owns an artboard
        const Artboard* board = nullptr;
        for (const auto& ab : doc.artboards) {
            if (ab.groupId == grp.id) { board = &ab; break; }
        }
        if (board) {
            folder.blocks.push_back(TaggedBlock::make("artb", writeArtboardBlock(*board)));
        }

        // Layer Comps per-group cmls inside shmd
        if (!doc.comps.empty()) {
            const int curX = board ? board->rect.x0 : 0;
            const int curY = board ? board->rect.y0 : 0;
            if (auto cmls = writeCmlsBlock(doc, uint32_t(grp.id), true, curX, curY, psdId)) {
                folder.blocks.push_back(TaggedBlock::make("shmd", writeShmd({MetadataItem::make("cmls", std::move(*cmls))})));
            }
        }

        padLayerBlocks(folder.blocks);
        records.push_back(std::move(folder));
    }

    // Walk children of parentId in Chimera's exact layerTreeWalk bottom-to-top order.
    void emitChildren(int parentId) {
        struct Node { bool isGroup; int id; int order; };
        std::vector<Node> nodes;
        for (int i = 0; i < int(doc.layers.size()); ++i) {
            if (doc.layers[i].groupId == parentId) nodes.push_back({false, i, i});
        }
        for (const LayerGroup& g : doc.groups) {
            if (g.parentId == parentId) nodes.push_back({true, g.id, g.stackIndex});
        }
        std::stable_sort(nodes.begin(), nodes.end(), [](const Node& a, const Node& b) { return a.order < b.order; });
        for (const auto& n : nodes) {
            if (!n.isGroup) {
                emitLeaf(n.id);
            } else {
                for (const LayerGroup& g : doc.groups) {
                    if (g.id == n.id) { emitGroup(g); break; }
                }
            }
        }
    }
};

// Build PSD/PSB file for a chosen Version (after PhotoCraft crates/io/src/psd_export/document.rs).
Error exportDocWithVersion(const Doc& doc, Version version, const PsdExportOptions& opts,
                           PsdFile& out, std::vector<std::string>* warnings) {
    if (doc.w <= 0 || doc.h <= 0) {
        return Error::make(ErrorKind::Invalid, "document has empty dimensions");
    }

    ExportCtx ex{doc, version, warnings, 1, {}, {}, {}, {}};
    ex.assignIds();
    ex.emitChildren(0);

    // Render merged composite (or white placeholder if !maximizeCompatibility && has layers)
    const size_t w = size_t(doc.w);
    const size_t h = size_t(doc.h);
    const size_t n = w * h;
    const bool realMerged = opts.maximizeCompatibility || ex.records.empty();
    bool hasAlpha = false;
    std::vector<uint8_t> mergedPlanes;

    if (realMerged) {
        Image comp;
        composite(doc, comp, {0, 0, doc.w, doc.h}, false);
        for (size_t i = 0; i < n; ++i) {
            if (comp.px[i * 4 + 3] < 255) { hasAlpha = true; break; }
        }
        const size_t chCount = hasAlpha ? 4 : 3;
        mergedPlanes.resize(n * chCount);
        for (size_t i = 0; i < n; ++i) {
            const uint8_t* p = comp.px.data() + i * 4;
            const float a = float(p[3]) / 255.0f;
            if (hasAlpha && opts.mergedMatte) {
                mergedPlanes[0 * n + i] = to8(matteF(float(p[0]) / 255.0f, a, 1.0f));
                mergedPlanes[1 * n + i] = to8(matteF(float(p[1]) / 255.0f, a, 1.0f));
                mergedPlanes[2 * n + i] = to8(matteF(float(p[2]) / 255.0f, a, 1.0f));
                mergedPlanes[3 * n + i] = p[3];
            } else {
                mergedPlanes[0 * n + i] = p[0];
                mergedPlanes[1 * n + i] = p[1];
                mergedPlanes[2 * n + i] = p[2];
                if (hasAlpha) mergedPlanes[3 * n + i] = p[3];
            }
        }
    } else {
        mergedPlanes.assign(n * 3, 255);
        hasAlpha = false;
    }

    Header hdr = Header::make(version, uint32_t(doc.w), uint32_t(doc.h), uint16_t(hasAlpha ? 4 : 3), 8, ColorMode::Rgb);
    if (Error ve = hdr.validate()) return ve;

    ImageData imgData;
    if (Error ie = ImageData::encode(opts.mergedCompression, mergedPlanes.data(), mergedPlanes.size(), hdr, imgData)) {
        if (Error re = ImageData::encode(Compression::Raw, mergedPlanes.data(), mergedPlanes.size(), hdr, imgData)) return re;
    }

    // Image Resources
    std::vector<ImageResource> resources;
    const float dpi = (std::isfinite(doc.dpi) && doc.dpi > 0.0f) ? doc.dpi : 72.0f;
    resources.push_back(ImageResource::make(ResId::RESOLUTION_INFO, ResolutionInfo::fromDpi(double(dpi)).toBytes()));
    resources.push_back(ImageResource::make(ResId::GLOBAL_ANGLE, be32Bytes(uint32_t(int32_t(std::lround(doc.light.angle))))));
    resources.push_back(ImageResource::make(ResId::GLOBAL_ALTITUDE, be32Bytes(uint32_t(int32_t(std::lround(doc.light.altitude))))));
    if (doc.active >= 0 && doc.active < int(doc.layers.size())) {
        resources.push_back(ImageResource::make(ResId::LAYER_STATE, be16Bytes(uint16_t(doc.active))));
    }
    auto pathRes = buildPathResources(doc, warnings);
    for (auto& r : pathRes) resources.push_back(std::move(r));
    if (auto compRes = writeCompsResource(doc)) {
        resources.push_back(ImageResource::make(ResId::LAYER_COMPS, std::move(*compRes)));
    }
    if (!doc.slices.empty()) {
        resources.push_back(ImageResource::make(ResId::SLICES, writeSlicesResource(doc)));
    }
    resources.push_back(ImageResource::versionInfoResource(realMerged));

    // Global blocks & LayerInfo
    std::vector<TaggedBlock> globalBlocks;
    if (hasAlpha) {
        TaggedBlock mtrn = TaggedBlock::make("Mtrn", {});
        mtrn.padding = std::vector<uint8_t>{};
        globalBlocks.push_back(std::move(mtrn));
    }

    PsdFile file;
    file.header = hdr;
    file.resources = std::move(resources);
    if (!ex.records.empty()) {
        LayerInfo li;
        li.mergedAlpha = hasAlpha;
        li.layers = std::move(ex.records);
        if (li.padTo(version, 4)) li.padding = std::nullopt;
        file.layerInfo = std::move(li);
        file.globalLayerMask = GlobalLayerMask::photoshopDefault();
    } else if (!globalBlocks.empty()) {
        file.globalLayerMask = GlobalLayerMask::photoshopDefault();
    }
    file.globalBlocks = std::move(globalBlocks);
    file.imageData = std::move(imgData);

    out = std::move(file);
    return Error::none();
}

// Estimate encoded byte size for PSD->PSB promotion check (after PhotoCraft psd_export/estimate.rs).
uint64_t estimatePsdByteSize(const PsdFile& file) {
    uint64_t total = 26 + 4 + file.colorModeData.size() + 4;
    for (const auto& r : file.resources) {
        total += 4 + 2 + (1 + r.name.size() + ((1 + r.name.size()) & 1u)) + 4 + r.data.size() + (r.data.size() & 1u);
    }
    total += 8; // layer & mask section length + layer info length
    if (file.layerInfo.has_value()) {
        total += 2;
        for (const auto& l : file.layerInfo->layers) {
            total += 16 + 2 + l.channels.size() * 6 + 4 + 4 + 4 + 4 + 24 + l.blendingRanges.data.size() + l.name.size() + 4;
            for (const auto& b : l.blocks) total += 12 + b.data.size() + 2;
            for (const auto& c : l.channels) total += c.storedLen();
        }
    }
    if (file.globalLayerMask.has_value()) total += 4 + file.globalLayerMask->data.size();
    for (const auto& b : file.globalBlocks) total += 12 + b.data.size() + 4;
    total += 2 + file.imageData.data.size();
    return total;
}

} // namespace

// after PhotoCraft (crates/io/src/psd_export/document.rs document_to_psd_with)
Error exportDocToPsd(const Doc& doc, PsdFile& out, const PsdExportOptions& opts, std::vector<std::string>* warnings) {
    const bool big = (doc.w > 30000 || doc.h > 30000);
    if (big && !opts.forcePsb && warnings) {
        warnings->push_back("document exceeds 30000 px; written as PSB");
    }
    const Version initialVer = (opts.forcePsb || big) ? Version::Psb : Version::Psd;
    PsdFile file;
    if (Error e = exportDocWithVersion(doc, initialVer, opts, file, warnings)) return e;
    if (initialVer == Version::Psd && opts.sizeLimitPsb && estimatePsdByteSize(file) > opts.psdSizeLimit) {
        if (warnings) warnings->push_back("PSD exceeds size limit; promoted to PSB");
        if (Error e = exportDocWithVersion(doc, Version::Psb, opts, file, warnings)) return e;
    }
    out = std::move(file);
    return Error::none();
}

Error exportPsdBytes(const Doc& doc, std::vector<uint8_t>& out, const PsdExportOptions& opts, std::vector<std::string>* warnings) {
    PsdFile file;
    if (Error e = exportDocToPsd(doc, file, opts, warnings)) return e;
    return file.toBytes(out);
}

bool savePsdDoc(const Doc& doc, const std::string& path, std::string& err, std::vector<std::string>* warnings) {
    PsdExportOptions opts;
    // If the user explicitly chose .psb, force PSB format.
    if (path.size() >= 4) {
        std::string ext = path.substr(path.size() - 4);
        for (char& c : ext) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
        if (ext == ".psb") opts.forcePsb = true;
    }
    std::vector<uint8_t> bytes;
    if (Error e = exportPsdBytes(doc, bytes, opts, warnings)) {
        err = e.message.empty() ? "Can't encode PSD file" : ("Can't encode PSD: " + e.message);
        return false;
    }
    std::ofstream f(u8path(path), std::ios::binary);
    if (!f) { err = "Can't write " + path; return false; }
    if (!bytes.empty()) f.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
    if (!f.good()) { err = "Can't write " + path; return false; }
    return true;
}

} // namespace Psd
