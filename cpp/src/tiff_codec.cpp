// Chimera - TIFF & Layered TIFF codec (read/write, Big/Little-Endian, Uncompressed/LZW/PackBits/Deflate,
// Horizontal & Floating-Point Predictors, Strips & Tiles, RGB/Gray/Palette/CMYK/Lab 1/8/16/32-bit,
// plus Photoshop Tag 37724 ImageSourceData & Tag 34377 ImageResources with byte-order transcoding).
// Ported from PhotoCraft (github.com/storytold/photocraft, crates/psd/src/tiff.rs,
// crates/psd/src/tiff/transcode.rs, crates/io/src/tiff_layers.rs, crates/codecs/src/codecs/tiff.rs,
// MIT OR Apache-2.0).

#include "codecs_ext.h"
#include "util.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <unordered_map>

namespace Codecs {

using namespace Psd;

namespace {

static constexpr char kIsdSigPsd[36] = "Adobe Photoshop Document Data Block";
static constexpr char kIsdSigPsb[36] = "Adobe Photoshop Document Data V0002";

inline bool isLittle(TiffByteOrder o) { return o == TiffByteOrder::Little; }

inline uint16_t rdU16(const uint8_t* p, bool le) {
    return le ? uint16_t(uint16_t(p[0]) | (uint16_t(p[1]) << 8))
              : uint16_t((uint16_t(p[0]) << 8) | uint16_t(p[1]));
}
inline uint32_t rdU32(const uint8_t* p, bool le) {
    return le ? (uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24))
              : ((uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]));
}
inline uint64_t rdU64(const uint8_t* p, bool le) {
    if (le) return uint64_t(rdU32(p, true)) | (uint64_t(rdU32(p + 4, true)) << 32);
    return (uint64_t(rdU32(p, false)) << 32) | uint64_t(rdU32(p + 4, false));
}
inline void wrU16(std::vector<uint8_t>& out, uint16_t v, bool le) {
    if (le) { out.push_back(uint8_t(v)); out.push_back(uint8_t(v >> 8)); }
    else { out.push_back(uint8_t(v >> 8)); out.push_back(uint8_t(v)); }
}
inline void wrU32(std::vector<uint8_t>& out, uint32_t v, bool le) {
    if (le) {
        out.push_back(uint8_t(v)); out.push_back(uint8_t(v >> 8));
        out.push_back(uint8_t(v >> 16)); out.push_back(uint8_t(v >> 24));
    } else {
        out.push_back(uint8_t(v >> 24)); out.push_back(uint8_t(v >> 16));
        out.push_back(uint8_t(v >> 8)); out.push_back(uint8_t(v));
    }
}
inline void wrU64(std::vector<uint8_t>& out, uint64_t v, bool le) {
    if (le) { wrU32(out, uint32_t(v), true); wrU32(out, uint32_t(v >> 32), true); }
    else { wrU32(out, uint32_t(v >> 32), false); wrU32(out, uint32_t(v), false); }
}

// IEEE 754 binary16 -> float32
inline float halfToFloat(uint16_t h) {
    const uint32_t sign = uint32_t(h & 0x8000u) << 16;
    const uint32_t exp = (h >> 10) & 0x1Fu;
    const uint32_t mant = h & 0x03FFu;
    uint32_t bits = 0;
    if (exp == 0) {
        if (mant == 0) {
            bits = sign;
        } else {
            uint32_t m = mant;
            int e = -14;
            while ((m & 0x0400u) == 0) { m <<= 1; --e; }
            m &= 0x03FFu;
            bits = sign | (uint32_t(e + 127) << 23) | (m << 13);
        }
    } else if (exp == 31) {
        bits = sign | 0x7F800000u | (mant << 13);
    } else {
        bits = sign | ((exp + 112u) << 23) | (mant << 13);
    }
    float f = 0.0f;
    std::memcpy(&f, &bits, 4);
    return f;
}

inline uint8_t linearF32ToSrgb8(float v) {
    if (!std::isfinite(v) || v <= 0.0f) return 0;
    if (v >= 1.0f) return 255;
    // TIFF 32-bit float images from Photoshop are linear or sRGB; clamp 0..1 directly for consistent preview
    return to8(v);
}

// ============================================================================
// Part 1: Photoshop ImageSourceData / Resources Byte-Order Transcoder
// after PhotoCraft (crates/psd/src/tiff.rs & crates/psd/src/tiff/transcode.rs)
// ============================================================================

static bool isForeignSig(const uint8_t* p, size_t n) {
    if (n < 4) return false;
    return std::memcmp(p, "MIB8", 4) == 0 || std::memcmp(p, "46B8", 4) == 0;
}

static bool isBlockSig(const uint8_t* p, size_t n, bool little) {
    if (n < 4) return false;
    if (little) return std::memcmp(p, "MIB8", 4) == 0 || std::memcmp(p, "46B8", 4) == 0;
    return std::memcmp(p, "8BIM", 4) == 0 || std::memcmp(p, "8B64", 4) == 0 || isForeignSig(p, n);
}

static Error detectBlockOrder(const uint8_t* p, size_t n, TiffByteOrder& out) {
    if (n < 4) { out = TiffByteOrder::Big; return Error::none(); }
    if (std::memcmp(p, "8BIM", 4) == 0 || std::memcmp(p, "8B64", 4) == 0) { out = TiffByteOrder::Big; return Error::none(); }
    if (std::memcmp(p, "MIB8", 4) == 0 || std::memcmp(p, "46B8", 4) == 0) { out = TiffByteOrder::Little; return Error::none(); }
    return Error::make(ErrorKind::InvalidSignature, "not a Photoshop image source data block (expected 8BIM or MIB8)");
}

static size_t rectHeight(int32_t top, int32_t bottom) {
    if (bottom <= top) return 0;
    return size_t(int64_t(bottom) - int64_t(top));
}

static size_t maskParamBytes(uint8_t flags) {
    size_t n = 0;
    if (flags & 1) n += 1;
    if (flags & 2) n += 8;
    if (flags & 4) n += 1;
    if (flags & 8) n += 8;
    return n;
}

static bool isPsbLongKey(Version v, const std::array<uint8_t, 4>& k) {
    if (!isPsb(v)) return false;
    static const char* kLong[] = {
        "LMsk", "Lr16", "Lr32", "Layr", "Mt16", "Mt32", "Mtrn", "Alph",
        "FMsk", "lnk2", "FEid", "FXid", "PxSD", "cinf", "lnkE", "lnk3", "lnkD", "Txt2"
    };
    for (const char* s : kLong) {
        if (std::memcmp(k.data(), s, 4) == 0) return true;
    }
    return false;
}

struct Tx {
    Reader r;
    std::vector<uint8_t> out;
    TiffByteOrder from = TiffByteOrder::Big;
    TiffByteOrder to = TiffByteOrder::Big;
    Version version = Version::Psd;
    std::vector<std::string> warnings;
    size_t depth = 0;

    Tx(const uint8_t* data, size_t len, Version v, TiffByteOrder f, TiffByteOrder t)
        : r(data, len, isLittle(f)),
          from(f), to(t), version(v) {
        out.reserve(len);
    }

    bool sameOrder() const { return from == to; }
    size_t remaining() const { return r.remaining(); }

    Error u8(uint8_t& v) { if (Error e = r.u8(v)) return e; out.push_back(v); return Error::none(); }
    Error u16(uint16_t& v) { if (Error e = r.u16(v)) return e; wrU16(out, v, isLittle(to)); return Error::none(); }
    Error i16(int16_t& v) { uint16_t u = 0; if (Error e = u16(u)) return e; v = int16_t(u); return Error::none(); }
    Error u32(uint32_t& v) { if (Error e = r.u32(v)) return e; wrU32(out, v, isLittle(to)); return Error::none(); }
    Error i32(int32_t& v) { uint32_t u = 0; if (Error e = u32(u)) return e; v = int32_t(u); return Error::none(); }
    Error u64(uint64_t& v) { if (Error e = r.u64(v)) return e; wrU64(out, v, isLittle(to)); return Error::none(); }
    Error i64(int64_t& v) { uint64_t u = 0; if (Error e = u64(u)) return e; v = int64_t(u); return Error::none(); }
    Error f32() { uint32_t v = 0; return u32(v); }
    Error f64() { uint64_t v = 0; return u64(v); }

    Error raw(size_t n) {
        const uint8_t* p = nullptr;
        if (Error e = r.bytes(n, p)) return e;
        out.insert(out.end(), p, p + n);
        return Error::none();
    }
    Error rest() { return raw(remaining()); }

    Error key(std::array<uint8_t, 4>& k) {
        if (Error e = r.arr4(k)) return e;
        if (isLittle(from)) std::reverse(k.begin(), k.end());
        auto w = k;
        if (isLittle(to)) std::reverse(w.begin(), w.end());
        out.insert(out.end(), w.begin(), w.end());
        return Error::none();
    }

    Error lenField(bool longLen, uint64_t& v) {
        if (longLen) return u64(v);
        uint32_t v32 = 0;
        if (Error e = u32(v32)) return e;
        v = v32;
        return Error::none();
    }

    Error patchLen(size_t at, bool longLen, uint64_t n) {
        if (longLen) {
            std::vector<uint8_t> b; wrU64(b, n, isLittle(to));
            if (at + 8 <= out.size()) std::memcpy(out.data() + at, b.data(), 8);
        } else {
            if (n > 0xFFFFFFFFull) return Error::make(ErrorKind::LimitExceeded, "structure too large for 32-bit length");
            std::vector<uint8_t> b; wrU32(b, uint32_t(n), isLittle(to));
            if (at + 4 <= out.size()) std::memcpy(out.data() + at, b.data(), 4);
        }
        return Error::none();
    }

    Error u16s(size_t n) { for (size_t i = 0; i < n; ++i) { uint16_t v = 0; if (Error e = u16(v)) return e; } return Error::none(); }
    Error u16sUpto(size_t n) { for (size_t i = 0; i < n && remaining() >= 2; ++i) { uint16_t v = 0; if (Error e = u16(v)) return e; } return Error::none(); }
    Error i32s(size_t n) { for (size_t i = 0; i < n; ++i) { int32_t v = 0; if (Error e = i32(v)) return e; } return Error::none(); }
    Error f64s(size_t n) { for (size_t i = 0; i < n; ++i) { if (Error e = f64()) return e; } return Error::none(); }
    Error u16sToEnd() { while (remaining() >= 2) { uint16_t v = 0; if (Error e = u16(v)) return e; } return rest(); }
    Error u32sToEnd() { while (remaining() >= 4) { uint32_t v = 0; if (Error e = u32(v)) return e; } return rest(); }

    Error unicode() {
        uint32_t n = 0;
        if (Error e = u32(n)) return e;
        if (Error e = r.checkCount(n, 2)) return e;
        return u16s(n);
    }

    Error pascal(size_t align) {
        uint8_t n = 0;
        if (Error e = u8(n)) return e;
        if (Error e = raw(n)) return e;
        const size_t total = 1 + size_t(n);
        const size_t pad = (align - (total % align)) % align;
        return raw((std::min)(pad, remaining()));
    }

    template <typename Fn>
    Error region(uint64_t len, Fn&& fn) {
        const uint8_t* p = nullptr;
        if (len > remaining()) return Error::eof(r.pos(), size_t(len - remaining()));
        if (Error e = r.bytes(size_t(len), p)) return e;
        Tx child(p, size_t(len), version, from, to);
        child.depth = depth;
        if (Error e = fn(child)) return e;
        if (Error e = child.rest()) return e;
        if (child.out.size() != size_t(len)) return Error::make(ErrorKind::Invalid, "byte-order conversion changed length");
        out.insert(out.end(), child.out.begin(), child.out.end());
        warnings.insert(warnings.end(), child.warnings.begin(), child.warnings.end());
        return Error::none();
    }

    template <typename Fn>
    Error sizedRegion(bool longLen, Fn&& fn) {
        uint64_t len = 0;
        if (Error e = r.lenField(longLen, len)) return e;
        const size_t at = out.size();
        out.insert(out.end(), longLen ? 8 : 4, 0);
        if (len > remaining()) return Error::eof(r.pos(), size_t(len - remaining()));
        const uint8_t* p = nullptr;
        if (Error e = r.bytes(size_t(len), p)) return e;
        Tx child(p, size_t(len), version, from, to);
        child.depth = depth;
        if (Error e = fn(child)) return e;
        if (Error e = child.rest()) return e;
        out.insert(out.end(), child.out.begin(), child.out.end());
        warnings.insert(warnings.end(), child.warnings.begin(), child.warnings.end());
        return patchLen(at, longLen, child.out.size());
    }

    Error rleCounts(size_t rows) {
        for (size_t i = 0; i < rows; ++i) {
            if (isPsb(version)) {
                if (remaining() < 4) break;
                uint32_t v = 0; if (Error e = u32(v)) return e;
            } else {
                if (remaining() < 2) break;
                uint16_t v = 0; if (Error e = u16(v)) return e;
            }
        }
        return Error::none();
    }

    Error channelData(size_t rows) {
        uint16_t comp = 0;
        if (Error e = u16(comp)) return e;
        if (comp == 1) {
            if (Error e = rleCounts(rows)) return e;
        }
        return rest();
    }

    Error id() {
        uint32_t n = 0;
        if (Error e = u32(n)) return e;
        if (n == 0) {
            std::array<uint8_t, 4> k;
            return key(k);
        }
        if (n > remaining()) return Error::eof(r.pos(), n - remaining());
        return raw(n);
    }

    Error cls() {
        if (Error e = unicode()) return e;
        return id();
    }

    Error referenceItem() {
        std::array<uint8_t, 4> ty;
        if (Error e = key(ty)) return e;
        if (std::memcmp(ty.data(), "prop", 4) == 0) { if (Error e = cls()) return e; return id(); }
        if (std::memcmp(ty.data(), "Clss", 4) == 0) return cls();
        if (std::memcmp(ty.data(), "Enmr", 4) == 0) { if (Error e = cls()) return e; if (Error e = id()) return e; return id(); }
        if (std::memcmp(ty.data(), "rele", 4) == 0) { if (Error e = cls()) return e; int32_t v = 0; return i32(v); }
        if (std::memcmp(ty.data(), "Idnt", 4) == 0 || std::memcmp(ty.data(), "indx", 4) == 0) {
            if (Error e = cls()) return e; uint32_t v = 0; return u32(v);
        }
        if (std::memcmp(ty.data(), "name", 4) == 0) { if (Error e = cls()) return e; return unicode(); }
        return Error::make(ErrorKind::Unsupported, "unknown reference item type");
    }

    Error value() {
        if (depth > MAX_DESCRIPTOR_DEPTH) return Error::make(ErrorKind::LimitExceeded, "descriptor nesting too deep");
        std::array<uint8_t, 4> ty;
        if (Error e = key(ty)) return e;
        auto eq = [&](const char s[4]) { return std::memcmp(ty.data(), s, 4) == 0; };
        if (eq("obj ")) {
            uint32_t n = 0; if (Error e = u32(n)) return e;
            if (Error e = r.checkCount(n, 8)) return e;
            for (uint32_t i = 0; i < n; ++i) if (Error e = referenceItem()) return e;
            return Error::none();
        }
        if (eq("Objc") || eq("GlbO")) return descriptor();
        if (eq("VlLs")) {
            uint32_t n = 0; if (Error e = u32(n)) return e;
            if (Error e = r.checkCount(n, 4)) return e;
            ++depth;
            for (uint32_t i = 0; i < n; ++i) if (Error e = value()) { --depth; return e; }
            --depth;
            return Error::none();
        }
        if (eq("doub")) return f64();
        if (eq("UntF")) { std::array<uint8_t, 4> u; if (Error e = key(u)) return e; return f64(); }
        if (eq("UnFl")) {
            std::array<uint8_t, 4> u; if (Error e = key(u)) return e;
            uint32_t n = 0; if (Error e = u32(n)) return e;
            if (Error e = r.checkCount(n, 8)) return e;
            return f64s(n);
        }
        if (eq("TEXT")) return unicode();
        if (eq("enum")) { if (Error e = id()) return e; return id(); }
        if (eq("long")) { int32_t v = 0; return i32(v); }
        if (eq("comp")) { int64_t v = 0; return i64(v); }
        if (eq("bool")) { uint8_t v = 0; return u8(v); }
        if (eq("type") || eq("GlbC")) return cls();
        if (eq("alis") || eq("Pth ") || eq("tdta")) {
            uint32_t n = 0; if (Error e = u32(n)) return e;
            if (n > remaining()) return Error::eof(r.pos(), n - remaining());
            return raw(n);
        }
        if (eq("ObAr")) { uint32_t v = 0; if (Error e = u32(v)) return e; return descriptor(); }
        return Error::make(ErrorKind::Unsupported, "unknown descriptor OSType");
    }

    Error descriptor() {
        if (depth > MAX_DESCRIPTOR_DEPTH) return Error::make(ErrorKind::LimitExceeded, "descriptor nesting too deep");
        ++depth;
        if (Error e = unicode()) { --depth; return e; }
        if (Error e = id()) { --depth; return e; }
        uint32_t n = 0;
        if (Error e = u32(n)) { --depth; return e; }
        if (Error e = r.checkCount(n, 10)) { --depth; return e; }
        for (uint32_t i = 0; i < n; ++i) {
            if (Error e = id()) { --depth; return e; }
            if (Error e = value()) { --depth; return e; }
        }
        --depth;
        return Error::none();
    }

    Error versionedDescriptor() {
        uint32_t v = 0;
        if (Error e = u32(v)) return e;
        return descriptor();
    }

    template <typename Fn>
    bool attempt(Fn&& fn) {
        Reader savedR = r;
        const size_t savedOut = out.size();
        Error e = fn(*this);
        bool ok = !e && remaining() <= 3;
        if (ok) {
            const uint8_t* p = r.peekRest();
            for (size_t i = 0; i < remaining(); ++i) if (p[i] != 0) { ok = false; break; }
        }
        if (!ok) {
            r = savedR;
            out.resize(savedOut);
        }
        return ok;
    }

    bool descriptorShaped() {
        return attempt([](Tx& t) { return t.versionedDescriptor(); }) ||
               attempt([](Tx& t) { uint32_t v = 0; if (Error e = t.u32(v)) return e; return t.versionedDescriptor(); });
    }

    Error pathRecords() {
        while (remaining() >= 26) {
            uint16_t sel = 0;
            if (Error e = u16(sel)) return e;
            if (sel == 1 || sel == 2 || sel == 4 || sel == 5) { if (Error e = i32s(6)) return e; }
            else if (sel == 0 || sel == 3) { if (Error e = u16s(12)) return e; }
            else if (sel == 7) { if (Error e = i32s(5)) return e; if (Error e = raw(4)) return e; }
            else if (sel == 8) { uint16_t v = 0; if (Error e = u16(v)) return e; if (Error e = raw(22)) return e; }
            else { if (Error e = raw(24)) return e; }
        }
        return Error::none();
    }

    Error typeDescriptor(uint16_t ver, TiffByteOrder target) {
        TiffByteOrder srcOrder = from;
        if (isLittle(from) && remaining() >= 6) {
            const uint8_t* p = r.peekRest();
            if (p[0] == uint8_t(ver >> 8) && p[1] == uint8_t(ver) &&
                p[2] == 0 && p[3] == 0 && p[4] == 0 && p[5] == 16) {
                srcOrder = TiffByteOrder::Big;
            }
        }
        const uint8_t* p = r.peekRest();
        const size_t avail = remaining();
        Tx sub(p, avail, version, srcOrder, target);
        sub.depth = depth;
        uint16_t v = 0;
        if (Error e = sub.u16(v)) return e;
        if (Error e = sub.versionedDescriptor()) return e;
        const size_t used = avail - sub.remaining();
        const uint8_t* dummy = nullptr;
        if (Error e = r.bytes(used, dummy)) return e;
        out.insert(out.end(), sub.out.begin(), sub.out.end());
        warnings.insert(warnings.end(), sub.warnings.begin(), sub.warnings.end());
        return Error::none();
    }

    Error typeLayer() {
        uint16_t v = 0;
        if (Error e = u16(v)) return e;
        if (Error e = f64s(6)) return e;
        if (Error e = typeDescriptor(50, TiffByteOrder::Big)) return e;
        if (Error e = typeDescriptor(1, to)) return e;
        return i32s(4);
    }

    Error metadataSetting() {
        uint32_t n = 0;
        if (Error e = r.u32(n)) return e;
        if (Error e = r.checkCount(n, 16)) return e;
        const size_t countAt = out.size();
        out.insert(out.end(), 4, 0);
        uint32_t kept = 0;
        for (uint32_t i = 0; i < n; ++i) {
            const size_t before = out.size();
            std::array<uint8_t, 4> sig, k;
            if (Error e = key(sig)) return e;
            if (Error e = key(k)) return e;
            uint8_t cp = 0;
            if (Error e = u8(cp)) return e;
            if (Error e = raw(3)) return e;
            const bool same = sameOrder();
            Error e = sizedRegion(false, [&](Tx& t) -> Error {
                auto keq = [&](const char s[4]) { return std::memcmp(k.data(), s, 4) == 0; };
                if (keq("cmls") || keq("mlst") || keq("cust") || keq("tmln") || keq("sgrp") || keq("cinf")) {
                    return t.versionedDescriptor();
                }
                if (keq("mdyn")) return t.u32sToEnd();
                if (same) return Error::none();
                if (t.descriptorShaped()) return Error::none();
                return Error::make(ErrorKind::Unsupported, "unknown shmd item");
            });
            if (!e) {
                ++kept;
            } else if (same) {
                return e;
            } else {
                out.resize(before);
                warnings.push_back("shmd item dropped during byte-order conversion");
            }
        }
        return patchLen(countAt, false, kept);
    }

    Error curves() {
        uint8_t pencil = 0;
        uint16_t ver = 0;
        uint32_t bits = 0;
        if (Error e = u8(pencil)) return e;
        if (Error e = u16(ver)) return e;
        if (Error e = u32(bits)) return e;
        for (int b = 0; b < 32; ++b) {
            if ((bits & (uint32_t(1) << b)) == 0) continue;
            if (pencil) { if (Error e = raw(256)) return e; }
            else {
                uint16_t cnt = 0;
                if (Error e = u16(cnt)) return e;
                if (Error e = u16s(size_t(cnt) * 2)) return e;
            }
        }
        if (remaining() >= 4) {
            std::array<uint8_t, 4> tag;
            if (Error e = key(tag)) return e;
            if (std::memcmp(tag.data(), "Crv ", 4) == 0 && remaining() >= 6) {
                uint16_t ev = 0; uint32_t ec = 0;
                if (Error e = u16(ev)) return e;
                if (Error e = u32(ec)) return e;
                for (uint32_t i = 0; i < ec && remaining() >= 4; ++i) {
                    uint16_t ch = 0, cnt = 0;
                    if (Error e = u16(ch)) return e;
                    if (Error e = u16(cnt)) return e;
                    if (Error e = u16s(size_t(cnt) * 2)) return e;
                }
            }
        }
        return Error::none();
    }

    Error gradientMap() {
        uint16_t ver = 0;
        if (Error e = u16(ver)) return e;
        uint8_t rev = 0, dth = 0;
        if (Error e = u8(rev)) return e;
        if (Error e = u8(dth)) return e;
        if (ver == 3) { uint32_t meth = 0; if (Error e = u32(meth)) return e; }
        if (Error e = unicode()) return e;
        uint16_t nc = 0;
        if (Error e = u16(nc)) return e;
        for (uint16_t i = 0; i < nc; ++i) {
            uint32_t loc = 0, mid = 0;
            if (Error e = u32(loc)) return e;
            if (Error e = u32(mid)) return e;
            if (Error e = u16s(6)) return e;
        }
        if (remaining() >= 2) {
            uint16_t nt = 0;
            if (Error e = u16(nt)) return e;
            for (uint16_t i = 0; i < nt && remaining() >= 10; ++i) {
                uint32_t loc = 0, mid = 0; uint16_t op = 0;
                if (Error e = u32(loc)) return e;
                if (Error e = u32(mid)) return e;
                if (Error e = u16(op)) return e;
            }
        }
        return u16sToEnd();
    }

    Error mask(size_t& outMaskH, size_t& outRealH) {
        outMaskH = 0; outRealH = 0;
        const size_t wholeLen = remaining();
        if (wholeLen == 0) return Error::none();
        const uint8_t* wholePtr = r.peekRest();
        int32_t top = 0, left = 0, bottom = 0, right = 0;
        uint8_t defColor = 0, flags = 0;
        if (Error e = i32(top)) return e;
        if (Error e = i32(left)) return e;
        if (Error e = i32(bottom)) return e;
        if (Error e = i32(right)) return e;
        if (Error e = u8(defColor)) return e;
        if (Error e = u8(flags)) return e;
        outMaskH = rectHeight(top, bottom);
        if (remaining() <= 2) return Error::none();
        const bool hasParams = (flags & LayerMask::FLAG_PARAMETERS) != 0;
        const bool realFirst = hasParams && LayerMask::realBeforeParameters(wholePtr, wholeLen);
        auto readReal = [&]() -> Error {
            if (remaining() >= 18) {
                uint8_t rf = 0, rb = 0;
                int32_t rt = 0, rl = 0, rbot = 0, rr = 0;
                if (Error e = u8(rf)) return e;
                if (Error e = u8(rb)) return e;
                if (Error e = i32(rt)) return e;
                if (Error e = i32(rl)) return e;
                if (Error e = i32(rbot)) return e;
                if (Error e = i32(rr)) return e;
                outRealH = rectHeight(rt, rbot);
            }
            return Error::none();
        };
        if (realFirst) { if (Error e = readReal()) return e; }
        if (hasParams) {
            uint8_t pf = 0;
            if (Error e = u8(pf)) return e;
            if (maskParamBytes(pf) > remaining()) return Error::eof(r.pos(), maskParamBytes(pf) - remaining());
            if (pf & 1) { uint8_t v = 0; if (Error e = u8(v)) return e; }
            if (pf & 2) { if (Error e = f64()) return e; }
            if (pf & 4) { uint8_t v = 0; if (Error e = u8(v)) return e; }
            if (pf & 8) { if (Error e = f64()) return e; }
        }
        if (!realFirst) { if (Error e = readReal()) return e; }
        return Error::none();
    }

    Error layerInfo() {
        int16_t count = 0;
        if (Error e = i16(count)) return e;
        const size_t n = size_t(std::abs(int(count)));
        if (Error e = r.checkCount(n, 34)) return e;
        struct Shape {
            std::vector<std::pair<int16_t, uint64_t>> chans;
            size_t heights[3] = {0, 0, 0};
        };
        std::vector<Shape> recs;
        recs.reserve(n);
        const bool psb = isPsb(version);
        for (size_t i = 0; i < n; ++i) {
            int32_t top = 0, left = 0, bottom = 0, right = 0;
            uint16_t nch = 0;
            if (Error e = i32(top)) return e;
            if (Error e = i32(left)) return e;
            if (Error e = i32(bottom)) return e;
            if (Error e = i32(right)) return e;
            if (Error e = u16(nch)) return e;
            if (nch > MAX_LAYER_CHANNELS) return Error::make(ErrorKind::LimitExceeded, "too many channels in layer");
            Shape sh;
            sh.heights[0] = rectHeight(top, bottom);
            sh.chans.reserve(nch);
            for (uint16_t c = 0; c < nch; ++c) {
                int16_t cid = 0; uint64_t clen = 0;
                if (Error e = i16(cid)) return e;
                if (Error e = lenField(psb, clen)) return e;
                sh.chans.push_back({cid, clen});
            }
            std::array<uint8_t, 4> sig, bm;
            if (Error e = key(sig)) return e;
            if (std::memcmp(sig.data(), "8BIM", 4) != 0) return Error::make(ErrorKind::InvalidSignature, "bad layer blend signature");
            if (Error e = key(bm)) return e;
            for (int k = 0; k < 4; ++k) { uint8_t b = 0; if (Error e = u8(b)) return e; }
            size_t mh = 0, rh = 0;
            if (Error e = sizedRegion(false, [&](Tx& t) -> Error {
                if (Error me = t.sizedRegion(false, [&](Tx& m) -> Error { return m.mask(mh, rh); })) return me;
                // Blending ranges are byte-ordered in both endiannesses (PhotoCraft transcode.rs)
                if (Error be = t.sizedRegion(false, [](Tx& x) -> Error { return x.rest(); })) return be;
                if (Error pe = t.pascal(4)) return pe;
                return t.blocks();
            })) return e;
            sh.heights[1] = mh;
            sh.heights[2] = rh;
            recs.push_back(std::move(sh));
        }
        for (const auto& sh : recs) {
            for (const auto& ch : sh.chans) {
                if (ch.second == 0) continue;
                if (ch.second == 1) return Error::make(ErrorKind::Invalid, "channel data length 1");
                const size_t rows = (ch.first == -2) ? sh.heights[1] : ((ch.first == -3) ? sh.heights[2] : sh.heights[0]);
                if (Error e = region(ch.second, [&](Tx& t) -> Error { return t.channelData(rows); })) return e;
            }
        }
        return rest();
    }

    Error blockBody(const std::array<uint8_t, 4>& k, bool& handled) {
        handled = true;
        auto keq = [&](const char s[4]) { return std::memcmp(k.data(), s, 4) == 0; };
        if (keq("Layr") || keq("Lr16") || keq("Lr32")) return layerInfo();
        if (keq("luni")) return unicode();
        if (keq("lsct") || keq("lsdk")) {
            uint32_t v = 0; if (Error e = u32(v)) return e;
            if (remaining() >= 8) { std::array<uint8_t, 4> a, b; if (Error e = key(a)) return e; if (Error e = key(b)) return e; }
            if (remaining() >= 4) { if (Error e = u32(v)) return e; }
            return Error::none();
        }
        if (keq("lyid") || keq("lspf") || keq("lyvr") || keq("sn2P") || keq("vowv")) { uint32_t v = 0; return u32(v); }
        if (keq("Txt2")) return rest();
        if (keq("lnsr")) { std::array<uint8_t, 4> a; return key(a); }
        if (keq("clbl") || keq("infx") || keq("knko") || keq("tsly") || keq("lmgm") || keq("vmgm") || keq("iOpa")) { uint8_t b = 0; return u8(b); }
        if (keq("lclr")) return u16sUpto(4);
        if (keq("fxrp")) { while (remaining() >= 8) { if (Error e = f64()) return e; } return Error::none(); }
        if (keq("brst")) return u32sToEnd();
        if (keq("LMsk")) return u16sUpto(6);
        if (keq("FMsk")) return u16sToEnd();
        if (keq("shmd")) return metadataSetting();
        if (keq("lfx2") || keq("lmfx") || keq("lfxs") || keq("CAI ") || keq("vogk")) {
            uint32_t v = 0; if (Error e = u32(v)) return e; return versionedDescriptor();
        }
        if (keq("SoCo") || keq("GdFl") || keq("PtFl") || keq("vstk") || keq("blwh") || keq("vibA") ||
            keq("CgEd") || keq("artb") || keq("artd") || keq("abdd") || keq("cinf") || keq("cust") ||
            keq("PxSD") || keq("GenI") || keq("OCIO") || keq("extn") || keq("pths")) {
            return versionedDescriptor();
        }
        if (keq("clrL")) { uint16_t v = 0; if (Error e = u16(v)) return e; return versionedDescriptor(); }
        if (keq("vscg")) { std::array<uint8_t, 4> a; if (Error e = key(a)) return e; return versionedDescriptor(); }
        if (keq("TySh")) return typeLayer();
        if (keq("vmsk") || keq("vsms")) { uint32_t a = 0, b = 0; if (Error e = u32(a)) return e; if (Error e = u32(b)) return e; return pathRecords(); }
        if (keq("levl")) {
            uint16_t v = 0; if (Error e = u16(v)) return e;
            if (Error e = u16sUpto(29 * 5)) return e;
            if (remaining() >= 4) { std::array<uint8_t, 4> tag; if (Error e = key(tag)) return e; }
            return u16sToEnd();
        }
        if (keq("curv")) return curves();
        if (keq("hue2")) { uint16_t v = 0; uint8_t a = 0, b = 0; if (Error e = u16(v)) return e; if (Error e = u8(a)) return e; if (Error e = u8(b)) return e; return u16sToEnd(); }
        if (keq("brit")) return u16sUpto(3);
        if (keq("thrs") || keq("post")) { uint16_t v = 0; return u16(v); }
        if (keq("nvrt")) return Error::none();
        if (keq("expA")) { uint16_t v = 0; if (Error e = u16(v)) return e; for (int i = 0; i < 3; ++i) if (Error e = f32()) return e; return Error::none(); }
        if (keq("blnc")) return u16sUpto(9);
        if (keq("mixr") || keq("selc")) return u16sToEnd();
        if (keq("phfl")) {
            uint16_t v = 0; if (Error e = u16(v)) return e;
            if (v == 2) { if (Error e = u16s(5)) return e; uint32_t d = 0; uint8_t p = 0; if (Error e = u32(d)) return e; return u8(p); }
            if (v == 3) { for (int i = 0; i < 4; ++i) { uint32_t u = 0; if (Error e = u32(u)) return e; } uint8_t p = 0; return u8(p); }
            return Error::make(ErrorKind::Unsupported, "unsupported phfl version");
        }
        if (keq("grdm")) return gradientMap();
        if (keq("Mtrn") || keq("MTrn") || keq("Mt16") || keq("Mt32")) return Error::none();
        if (!sameOrder()) {
            handled = descriptorShaped();
            return Error::none();
        }
        handled = false;
        return Error::none();
    }

    Error blocks() {
        while (remaining() >= 12 && isBlockSig(r.peekRest(), remaining(), isLittle(from))) {
            const size_t before = out.size();
            if (!isLittle(from) && isForeignSig(r.peekRest(), remaining())) {
                std::array<uint8_t, 4> sig, k;
                if (Error e = r.arr4(sig)) return e;
                if (Error e = r.arr4(k)) return e;
                const bool longLen = isPsbLongKey(version, k);
                uint64_t len = 0;
                if (Error e = r.lenField(longLen, len)) return e;
                const uint8_t* p = nullptr;
                if (len > remaining()) return Error::eof(r.pos(), size_t(len - remaining()));
                if (Error e = r.bytes(size_t(len), p)) return e;
                auto wk = k;
                if (isLittle(to)) std::reverse(wk.begin(), wk.end());
                out.insert(out.end(), sig.begin(), sig.end());
                out.insert(out.end(), wk.begin(), wk.end());
                const size_t lenAt = out.size();
                out.insert(out.end(), longLen ? 8 : 4, 0);
                if (Error e = patchLen(lenAt, longLen, len)) return e;
                out.insert(out.end(), p, p + len);
                const uint8_t* rp = r.peekRest();
                const size_t rn = remaining();
                size_t pad = 0;
                for (size_t pk = 0; pk <= 3 && pk <= rn; ++pk) {
                    if (pk == rn || isBlockSig(rp + pk, rn - pk, isLittle(from))) { pad = pk; break; }
                }
                if (Error e = raw(pad)) return e;
                continue;
            }
            const size_t sigAt = out.size();
            std::array<uint8_t, 4> sig, k;
            if (Error e = key(sig)) return e;
            if (Error e = key(k)) return e;
            const bool longLen = isPsbLongKey(version, k);
            uint64_t len = 0;
            if (Error e = r.lenField(longLen, len)) return e;
            const size_t lenAt = out.size();
            out.insert(out.end(), longLen ? 8 : 4, 0);
            if (len > remaining()) return Error::eof(r.pos(), size_t(len - remaining()));
            const uint8_t* p = nullptr;
            if (Error e = r.bytes(size_t(len), p)) return e;
            const size_t dataAt = out.size();

            Tx child(p, size_t(len), version, from, to);
            child.depth = depth + 1;
            bool handled = true;
            Error ce = Error::none();
            if (child.depth > MAX_DESCRIPTOR_DEPTH) ce = Error::make(ErrorKind::LimitExceeded, "tagged block nesting too deep");
            else if (len > 0) ce = child.blockBody(k, handled);
            if (!ce && handled) ce = child.rest();

            const uint8_t* rp = r.peekRest();
            const size_t rn = remaining();
            size_t pad = 0;
            for (size_t pk = 0; pk <= 3 && pk <= rn; ++pk) {
                if (pk == rn || isBlockSig(rp + pk, rn - pk, isLittle(from))) { pad = pk; break; }
            }
            const uint8_t* padPtr = nullptr;
            if (Error e = r.bytes(pad, padPtr)) return e;

            if (!ce && handled) {
                out.insert(out.end(), child.out.begin(), child.out.end());
                warnings.insert(warnings.end(), child.warnings.begin(), child.warnings.end());
                if (Error e = patchLen(lenAt, longLen, out.size() - dataAt)) return e;
                out.insert(out.end(), padPtr, padPtr + pad);
            } else if (!ce && !handled && sameOrder()) {
                if (Error e = patchLen(lenAt, longLen, len)) return e;
                out.insert(out.end(), p, p + len);
                out.insert(out.end(), padPtr, padPtr + pad);
            } else if (isLittle(from)) {
                const char* marker = (std::memcmp(sig.data(), "8B64", 4) == 0) ? "46B8" : "MIB8";
                std::memcpy(out.data() + sigAt, marker, 4);
                if (Error e = patchLen(lenAt, longLen, len)) return e;
                out.insert(out.end(), p, p + len);
                out.insert(out.end(), padPtr, padPtr + pad);
            } else {
                out.resize(before);
                warnings.push_back("tagged block dropped during big->little conversion");
            }
        }
        return rest();
    }

    Error resourceData(uint16_t id) {
        if (id == 1005) { uint32_t a = 0, b = 0; uint16_t c = 0, d = 0, e = 0, f = 0; return u32(a) ? Error::make(ErrorKind::Invalid, "") : (u16(c), u16(d), u32(b), u16(e), u16(f)); }
        if (id == 1024 || id == 1026) return u16sToEnd();
        if (id == 1037 || id == 1049) { uint32_t v = 0; return u32(v); }
        if (id == 1069) { uint16_t v = 0; if (Error e = u16(v)) return e; return u32sToEnd(); }
        if (id == 1057) {
            uint32_t v = 0; uint8_t b = 0;
            if (Error e = u32(v)) return e;
            if (Error e = u8(b)) return e;
            if (Error e = unicode()) return e;
            if (Error e = unicode()) return e;
            return u32(v);
        }
        if (id == 1032) {
            uint32_t a = 0, b = 0, c = 0, n = 0;
            if (Error e = u32(a)) return e;
            if (Error e = u32(b)) return e;
            if (Error e = u32(c)) return e;
            if (Error e = u32(n)) return e;
            for (uint32_t i = 0; i < n && remaining() >= 5; ++i) {
                uint32_t loc = 0; uint8_t dir = 0;
                if (Error e = u32(loc)) return e;
                if (Error e = u8(dir)) return e;
            }
            return Error::none();
        }
        if (id == 1065) return versionedDescriptor();
        if (id == 1025 || (id >= 2000 && id <= 2997)) return pathRecords();
        return Error::none();
    }

    Error resources() {
        while (remaining() >= 12 && isBlockSig(r.peekRest(), remaining(), isLittle(from))) {
            std::array<uint8_t, 4> sig;
            if (Error e = key(sig)) return e;
            uint16_t rid = 0;
            if (Error e = u16(rid)) return e;
            if (Error e = pascal(2)) return e;
            Reader peek = r;
            uint32_t rlen = 0;
            if (Error e = peek.u32(rlen)) return e;
            const bool odd = (rlen & 1u) != 0;
            if (Error e = sizedRegion(false, [&](Tx& t) -> Error { return t.resourceData(rid); })) return e;
            if (odd && remaining() > 0) { if (Error e = raw(1)) return e; }
        }
        return rest();
    }
};

// ============================================================================
// Part 2: TIFF 6.0 / BigTIFF LZW Decompressor, Predictors & IFD Decoder/Encoder
// after PhotoCraft (crates/codecs/src/codecs/tiff.rs & tiff_ifd.rs)
// ============================================================================

// TIFF 6.0 MSB-first LZW decoder (9..12 bits, Clear=256, EOI=257, early-change code width).
static bool decodeTiffLzw(const uint8_t* src, size_t srcLen, size_t maxOut, std::vector<uint8_t>& out) {
    out.clear();
    out.reserve((std::min)(maxOut, size_t(1024 * 1024)));

    size_t bitPos = 0;
    const size_t totalBits = srcLen * 8;
    auto readCode = [&](int width, uint32_t& code) -> bool {
        if (bitPos + size_t(width) > totalBits) return false;
        uint32_t val = 0;
        int rem = width;
        while (rem > 0) {
            const size_t byteIdx = bitPos >> 3;
            const int bitOff = int(bitPos & 7);
            const int take = (std::min)(rem, 8 - bitOff);
            const uint8_t mask = uint8_t((1u << take) - 1u);
            val = (val << take) | ((src[byteIdx] >> (8 - bitOff - take)) & mask);
            bitPos += size_t(take);
            rem -= take;
        }
        code = val;
        return true;
    };

    static constexpr uint32_t kClear = 256;
    static constexpr uint32_t kEoi = 257;
    std::array<uint16_t, 4096> prefix{};
    std::array<uint8_t, 4096> suffix{};
    std::array<uint8_t, 4096> stack{};

    uint32_t nextCode = 258;
    int codeWidth = 9;
    uint32_t prevCode = 0xFFFFFFFFu;
    uint8_t firstChar = 0;

    auto resetTable = [&]() {
        nextCode = 258;
        codeWidth = 9;
        prevCode = 0xFFFFFFFFu;
    };

    uint32_t code = 0;
    while (readCode(codeWidth, code)) {
        if (code == kEoi) break;
        if (code == kClear) {
            resetTable();
            if (!readCode(codeWidth, code) || code == kEoi) break;
            if (code >= 256) return false;
            firstChar = uint8_t(code);
            if (out.size() < maxOut) out.push_back(firstChar);
            prevCode = code;
            continue;
        }
        if (prevCode == 0xFFFFFFFFu) {
            if (code >= 256) return false;
            firstChar = uint8_t(code);
            if (out.size() < maxOut) out.push_back(firstChar);
            prevCode = code;
            continue;
        }

        size_t sp = 0;
        uint32_t cur = code;
        if (cur == nextCode) {
            stack[sp++] = firstChar;
            cur = prevCode;
        } else if (cur > nextCode) {
            return false;
        }
        while (cur >= 256) {
            if (sp >= 4096) return false;
            stack[sp++] = suffix[cur];
            cur = prefix[cur];
        }
        firstChar = uint8_t(cur);
        stack[sp++] = firstChar;
        while (sp > 0) {
            if (out.size() < maxOut) out.push_back(stack[--sp]);
            else --sp;
        }

        if (nextCode < 4096) {
            prefix[nextCode] = uint16_t(prevCode);
            suffix[nextCode] = firstChar;
            ++nextCode;
            // TIFF LZW early-change code width thresholds
            if (nextCode == 511) codeWidth = 10;
            else if (nextCode == 1023) codeWidth = 11;
            else if (nextCode == 2047) codeWidth = 12;
        }
        prevCode = code;
    }
    return true;
}

// Undo TIFF horizontal differencing (Predictor = 2) in-place on a block of rows.
static void undoHorizontalPredictor(std::vector<uint8_t>& buf, size_t width, size_t rows,
                                    size_t spp, size_t bps, bool le) {
    if (bps == 8) {
        const size_t stride = width * spp;
        for (size_t y = 0; y < rows; ++y) {
            uint8_t* row = buf.data() + y * stride;
            for (size_t x = spp; x < stride; ++x) row[x] = uint8_t(row[x] + row[x - spp]);
        }
    } else if (bps == 16) {
        const size_t stride = width * spp * 2;
        for (size_t y = 0; y < rows; ++y) {
            uint8_t* row = buf.data() + y * stride;
            for (size_t i = spp; i < width * spp; ++i) {
                uint16_t prev = rdU16(row + (i - spp) * 2, le);
                uint16_t cur = rdU16(row + i * 2, le);
                uint16_t sum = uint16_t(prev + cur);
                if (le) { row[i * 2] = uint8_t(sum); row[i * 2 + 1] = uint8_t(sum >> 8); }
                else { row[i * 2] = uint8_t(sum >> 8); row[i * 2 + 1] = uint8_t(sum); }
            }
        }
    }
}

// Undo Adobe TIFF Tech Note 3 floating-point predictor (Predictor = 3) on a block of rows.
static void undoFloatPredictor(std::vector<uint8_t>& buf, size_t width, size_t rows,
                               size_t spp, size_t bps, bool le) {
    const size_t bpp = bps / 8;
    if (bpp != 2 && bpp != 4) return;
    const size_t samplesPerRow = width * spp;
    const size_t rowBytes = samplesPerRow * bpp;
    std::vector<uint8_t> tmp(rowBytes);
    for (size_t y = 0; y < rows; ++y) {
        uint8_t* row = buf.data() + y * rowBytes;
        for (size_t i = spp; i < rowBytes; ++i) row[i] = uint8_t(row[i] + row[i - spp]);
        for (size_t s = 0; s < samplesPerRow; ++s) {
            for (size_t b = 0; b < bpp; ++b) {
                // Plane 0 is MSB, plane bpp-1 is LSB
                const uint8_t byte = row[b * samplesPerRow + s];
                const size_t dstByte = le ? (bpp - 1 - b) : b;
                tmp[s * bpp + dstByte] = byte;
            }
        }
        std::memcpy(row, tmp.data(), rowBytes);
    }
}

struct TiffIfd {
    bool le = true;
    bool bigTiff = false;
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint16_t> bitsPerSample;
    uint16_t compression = 1;
    uint16_t photometric = 2;
    uint16_t samplesPerPixel = 1;
    uint32_t rowsPerStrip = 0xFFFFFFFFu;
    uint16_t planarConfig = 1;
    uint16_t predictor = 1;
    uint16_t resUnit = 2;
    double xRes = 72.0;
    double yRes = 72.0;
    std::vector<uint16_t> extraSamples;
    std::vector<uint16_t> sampleFormat;
    std::vector<uint16_t> colorMap;
    std::vector<uint64_t> stripOffsets;
    std::vector<uint64_t> stripByteCounts;
    uint32_t tileWidth = 0;
    uint32_t tileLength = 0;
    std::vector<uint64_t> tileOffsets;
    std::vector<uint64_t> tileByteCounts;
    std::vector<uint8_t> photoshopResources; // Tag 34377
    std::vector<uint8_t> imageSourceData;    // Tag 37724
};

static size_t tiffTypeSize(uint16_t ty) {
    switch (ty) {
        case 1: case 2: case 6: case 7: return 1;
        case 3: case 8: return 2;
        case 4: case 9: case 11: case 13: return 4;
        case 5: case 10: case 12: case 16: case 17: case 18: return 8;
        default: return 0;
    }
}

static bool parseTiffIfd0(const uint8_t* data, size_t len, TiffIfd& out, std::string& err) {
    if (len < 8) { err = "TIFF file too short"; return false; }
    if (data[0] == 'I' && data[1] == 'I') out.le = true;
    else if (data[0] == 'M' && data[1] == 'M') out.le = false;
    else { err = "not a TIFF file (bad byte order mark)"; return false; }

    const uint16_t magic = rdU16(data + 2, out.le);
    uint64_t ifdOffset = 0;
    if (magic == 42) {
        out.bigTiff = false;
        ifdOffset = rdU32(data + 4, out.le);
    } else if (magic == 43) {
        if (len < 16) { err = "BigTIFF header truncated"; return false; }
        out.bigTiff = true;
        ifdOffset = rdU64(data + 8, out.le);
    } else {
        err = "not a TIFF file (bad version)";
        return false;
    }

    const size_t countBytes = out.bigTiff ? 8 : 2;
    const size_t entryBytes = out.bigTiff ? 20 : 12;
    const size_t inlineLimit = out.bigTiff ? 8 : 4;
    if (ifdOffset + countBytes > len) { err = "TIFF IFD offset out of bounds"; return false; }

    const uint64_t entryCount = out.bigTiff ? rdU64(data + ifdOffset, out.le) : rdU16(data + ifdOffset, out.le);
    if (entryCount > 65536 || ifdOffset + countBytes + entryCount * entryBytes > len) {
        err = "TIFF IFD truncated";
        return false;
    }

    auto readUints = [&](uint16_t ty, uint64_t count, const uint8_t* vp, std::vector<uint64_t>& dst) {
        dst.clear();
        const size_t ts = tiffTypeSize(ty);
        if (ts == 0) return;
        dst.reserve(size_t(count));
        for (uint64_t i = 0; i < count; ++i) {
            const uint8_t* p = vp + i * ts;
            if (ty == 1 || ty == 6 || ty == 7) dst.push_back(p[0]);
            else if (ty == 3) dst.push_back(rdU16(p, out.le));
            else if (ty == 4 || ty == 13) dst.push_back(rdU32(p, out.le));
            else if (ty == 16 || ty == 18) dst.push_back(rdU64(p, out.le));
            else if (ty == 8) dst.push_back(uint64_t(int16_t(rdU16(p, out.le))));
            else if (ty == 9) dst.push_back(uint64_t(int32_t(rdU32(p, out.le))));
            else dst.push_back(0);
        }
    };

    for (uint64_t i = 0; i < entryCount; ++i) {
        const uint8_t* e = data + ifdOffset + countBytes + i * entryBytes;
        const uint16_t tag = rdU16(e, out.le);
        const uint16_t ty = rdU16(e + 2, out.le);
        const uint64_t cnt = out.bigTiff ? rdU64(e + 4, out.le) : rdU32(e + 4, out.le);
        const size_t ts = tiffTypeSize(ty);
        if (ts == 0 || cnt == 0) continue;
        if (cnt > len / ts) continue;
        const uint64_t totalBytes = cnt * ts;
        const uint8_t* vp = nullptr;
        if (totalBytes <= inlineLimit) {
            vp = e + (out.bigTiff ? 12 : 8);
        } else {
            const uint64_t valOff = out.bigTiff ? rdU64(e + 12, out.le) : rdU32(e + 8, out.le);
            if (valOff > len || totalBytes > len - valOff) continue;
            vp = data + valOff;
        }

        std::vector<uint64_t> nums;
        auto readRational = [&]() -> double {
            if (ty == 5 && totalBytes >= 8) {
                const uint32_t num = rdU32(vp, out.le);
                const uint32_t den = rdU32(vp + 4, out.le);
                return den != 0 ? double(num) / double(den) : 72.0;
            }
            return 72.0;
        };

        switch (tag) {
            case 256: readUints(ty, cnt, vp, nums); if (!nums.empty()) out.width = uint32_t(nums[0]); break;
            case 257: readUints(ty, cnt, vp, nums); if (!nums.empty()) out.height = uint32_t(nums[0]); break;
            case 258:
                readUints(ty, cnt, vp, nums);
                out.bitsPerSample.clear();
                for (uint64_t v : nums) out.bitsPerSample.push_back(uint16_t(v));
                break;
            case 259: readUints(ty, cnt, vp, nums); if (!nums.empty()) out.compression = uint16_t(nums[0]); break;
            case 262: readUints(ty, cnt, vp, nums); if (!nums.empty()) out.photometric = uint16_t(nums[0]); break;
            case 273: readUints(ty, cnt, vp, out.stripOffsets); break;
            case 277: readUints(ty, cnt, vp, nums); if (!nums.empty()) out.samplesPerPixel = uint16_t(nums[0]); break;
            case 278: readUints(ty, cnt, vp, nums); if (!nums.empty()) out.rowsPerStrip = uint32_t(nums[0]); break;
            case 279: readUints(ty, cnt, vp, out.stripByteCounts); break;
            case 282: out.xRes = readRational(); break;
            case 283: out.yRes = readRational(); break;
            case 284: readUints(ty, cnt, vp, nums); if (!nums.empty()) out.planarConfig = uint16_t(nums[0]); break;
            case 296: readUints(ty, cnt, vp, nums); if (!nums.empty()) out.resUnit = uint16_t(nums[0]); break;
            case 317: readUints(ty, cnt, vp, nums); if (!nums.empty()) out.predictor = uint16_t(nums[0]); break;
            case 320:
                readUints(ty, cnt, vp, nums);
                out.colorMap.clear();
                for (uint64_t v : nums) out.colorMap.push_back(uint16_t(v));
                break;
            case 322: readUints(ty, cnt, vp, nums); if (!nums.empty()) out.tileWidth = uint32_t(nums[0]); break;
            case 323: readUints(ty, cnt, vp, nums); if (!nums.empty()) out.tileLength = uint32_t(nums[0]); break;
            case 324: readUints(ty, cnt, vp, out.tileOffsets); break;
            case 325: readUints(ty, cnt, vp, out.tileByteCounts); break;
            case 338:
                readUints(ty, cnt, vp, nums);
                out.extraSamples.clear();
                for (uint64_t v : nums) out.extraSamples.push_back(uint16_t(v));
                break;
            case 339:
                readUints(ty, cnt, vp, nums);
                out.sampleFormat.clear();
                for (uint64_t v : nums) out.sampleFormat.push_back(uint16_t(v));
                break;
            case 34377:
                out.photoshopResources.assign(vp, vp + totalBytes);
                break;
            case 37724:
                out.imageSourceData.assign(vp, vp + totalBytes);
                break;
            default:
                break;
        }
    }

    if (out.width == 0 || out.height == 0 || out.width > 300000 || out.height > 300000) {
        err = "invalid TIFF image dimensions";
        return false;
    }
    if (out.bitsPerSample.empty()) out.bitsPerSample.assign(out.samplesPerPixel, 1);
    if (out.rowsPerStrip == 0 || out.rowsPerStrip > out.height) out.rowsPerStrip = out.height;
    return true;
}

static bool decompressTiffChunk(uint16_t comp, const uint8_t* src, size_t srcLen, size_t expected,
                                std::vector<uint8_t>& out, std::string& err) {
    if (comp == 1) {
        out.assign(src, src + (std::min)(srcLen, expected));
        if (out.size() < expected) out.resize(expected, 0);
        return true;
    }
    if (comp == 32773) {
        Error e = packbitsDecode(src, srcLen, expected, out);
        if (e) { err = "TIFF PackBits decode failed: " + e.message; return false; }
        return true;
    }
    if (comp == 8 || comp == 32946) {
        Error e = zipDecompress(src, srcLen, expected, out);
        if (e) { err = "TIFF Deflate decode failed: " + e.message; return false; }
        return true;
    }
    if (comp == 5) {
        if (!decodeTiffLzw(src, srcLen, expected, out)) { err = "TIFF LZW decode failed"; return false; }
        if (out.size() < expected) out.resize(expected, 0);
        return true;
    }
    err = "unsupported TIFF compression " + std::to_string(comp);
    return false;
}

// Decode IFD0 pixels into Chimera 8-bit straight RGBA (and return DPI).
static bool decodeTiffPixels(const uint8_t* data, size_t len, const TiffIfd& ifd, Image& outImg, std::string& err) {
    const uint32_t w = ifd.width;
    const uint32_t h = ifd.height;
    const uint16_t spp = ifd.samplesPerPixel;
    const uint16_t bps = ifd.bitsPerSample.empty() ? 8 : ifd.bitsPerSample[0];
    const uint16_t sfmt = ifd.sampleFormat.empty() ? 1 : ifd.sampleFormat[0];

    if (spp == 0 || spp > 64) { err = "unsupported TIFF SamplesPerPixel"; return false; }
    if (bps != 1 && bps != 8 && bps != 16 && bps != 32) { err = "unsupported TIFF BitsPerSample " + std::to_string(bps); return false; }
    if (uint64_t(w) * uint64_t(h) * 4ull > MAX_DECODED_BYTES) { err = "TIFF image exceeds memory limit"; return false; }

    // Decode all raw interleaved samples into `samples` (w * h * spp * bytesPerSample, or packed bits for bps=1).
    const bool tiled = (!ifd.tileOffsets.empty() && ifd.tileWidth > 0 && ifd.tileLength > 0);
    const size_t sampleBytes = (bps == 1) ? 1 : size_t(bps / 8);
    const uint64_t totalRaw = uint64_t(w) * uint64_t(h) * uint64_t(spp) * uint64_t(sampleBytes);
    if (totalRaw > MAX_DECODED_BYTES) { err = "TIFF decoded pixel buffer exceeds memory limit"; return false; }
    std::vector<uint8_t> raw(size_t(totalRaw), 0);

    auto copyRow = [&](const uint8_t* srcRow, uint32_t dx, uint32_t dy, uint32_t copyW, size_t chunkSpp, size_t planeIdx) {
        if (bps == 1) {
            for (uint32_t x = 0; x < copyW; ++x) {
                const uint8_t bit = (srcRow[x >> 3] >> (7 - (x & 7))) & 1u;
                const size_t dstOff = (size_t(dy) * w + (dx + x)) * spp + planeIdx;
                raw[dstOff] = bit ? 255 : 0;
            }
        } else if (ifd.planarConfig == 1) {
            const size_t pxBytes = size_t(spp) * sampleBytes;
            std::memcpy(raw.data() + (size_t(dy) * w + dx) * pxBytes, srcRow, size_t(copyW) * pxBytes);
        } else {
            const size_t pxBytes = size_t(spp) * sampleBytes;
            for (uint32_t x = 0; x < copyW; ++x) {
                std::memcpy(raw.data() + (size_t(dy) * w + (dx + x)) * pxBytes + planeIdx * sampleBytes,
                            srcRow + size_t(x) * sampleBytes, sampleBytes);
            }
        }
        (void)chunkSpp;
    };

    if (tiled) {
        const uint32_t tw = ifd.tileWidth;
        const uint32_t th = ifd.tileLength;
        const uint32_t tilesX = (w + tw - 1) / tw;
        const uint32_t tilesY = (h + th - 1) / th;
        const uint32_t tilesPerPlane = tilesX * tilesY;
        const size_t planes = (ifd.planarConfig == 2) ? spp : 1;
        const size_t chunkSpp = (ifd.planarConfig == 2) ? 1 : spp;
        const size_t tileRowBytes = (bps == 1) ? ((size_t(tw) * chunkSpp + 7) / 8) : (size_t(tw) * chunkSpp * sampleBytes);
        const size_t expectedTile = tileRowBytes * th;

        for (size_t p = 0; p < planes; ++p) {
            for (uint32_t ty = 0; ty < tilesY; ++ty) {
                for (uint32_t tx = 0; tx < tilesX; ++tx) {
                    const size_t idx = p * tilesPerPlane + ty * tilesX + tx;
                    if (idx >= ifd.tileOffsets.size() || idx >= ifd.tileByteCounts.size()) {
                        err = "TIFF tile table truncated"; return false;
                    }
                    const uint64_t off = ifd.tileOffsets[idx];
                    const uint64_t bc = ifd.tileByteCounts[idx];
                    if (off > len || bc > len - off) { err = "TIFF tile data out of bounds"; return false; }
                    std::vector<uint8_t> tile;
                    if (!decompressTiffChunk(ifd.compression, data + off, size_t(bc), expectedTile, tile, err)) return false;
                    if (ifd.predictor == 2) undoHorizontalPredictor(tile, tw, th, chunkSpp, bps, ifd.le);
                    else if (ifd.predictor == 3) undoFloatPredictor(tile, tw, th, chunkSpp, bps, ifd.le);
                    const uint32_t copyW = (std::min)(tw, w - tx * tw);
                    const uint32_t copyH = (std::min)(th, h - ty * th);
                    for (uint32_t r = 0; r < copyH; ++r) {
                        copyRow(tile.data() + size_t(r) * tileRowBytes, tx * tw, ty * th + r, copyW, chunkSpp, p);
                    }
                }
            }
        }
    } else {
        const uint32_t stripsPerPlane = (h + ifd.rowsPerStrip - 1) / ifd.rowsPerStrip;
        const size_t planes = (ifd.planarConfig == 2) ? spp : 1;
        const size_t chunkSpp = (ifd.planarConfig == 2) ? 1 : spp;
        const size_t stripRowBytes = (bps == 1) ? ((size_t(w) * chunkSpp + 7) / 8) : (size_t(w) * chunkSpp * sampleBytes);

        for (size_t p = 0; p < planes; ++p) {
            for (uint32_t s = 0; s < stripsPerPlane; ++s) {
                const size_t idx = p * stripsPerPlane + s;
                if (idx >= ifd.stripOffsets.size() || idx >= ifd.stripByteCounts.size()) {
                    err = "TIFF strip table truncated"; return false;
                }
                const uint32_t y0 = s * ifd.rowsPerStrip;
                const uint32_t rows = (std::min)(ifd.rowsPerStrip, h - y0);
                const uint64_t off = ifd.stripOffsets[idx];
                const uint64_t bc = ifd.stripByteCounts[idx];
                if (off > len || bc > len - off) { err = "TIFF strip data out of bounds"; return false; }
                const size_t expectedStrip = stripRowBytes * rows;
                std::vector<uint8_t> strip;
                if (!decompressTiffChunk(ifd.compression, data + off, size_t(bc), expectedStrip, strip, err)) return false;
                if (ifd.predictor == 2) undoHorizontalPredictor(strip, w, rows, chunkSpp, bps, ifd.le);
                else if (ifd.predictor == 3) undoFloatPredictor(strip, w, rows, chunkSpp, bps, ifd.le);
                for (uint32_t r = 0; r < rows; ++r) {
                    copyRow(strip.data() + size_t(r) * stripRowBytes, 0, y0 + r, w, chunkSpp, p);
                }
            }
        }
    }

    // Read a single sample normalized to [0..1] (or raw u8 for 1-bit / palette).
    auto readSampleF = [&](size_t pixelIdx, size_t ch) -> float {
        const uint8_t* p = raw.data() + (pixelIdx * spp + ch) * sampleBytes;
        if (bps == 1 || bps == 8) return float(p[0]) / 255.0f;
        if (bps == 16) {
            const uint16_t u = rdU16(p, ifd.le);
            if (sfmt == 3) return halfToFloat(u);
            return float(u) / 65535.0f;
        }
        if (bps == 32) {
            const uint32_t u = rdU32(p, ifd.le);
            if (sfmt == 3) {
                float f = 0.0f; std::memcpy(&f, &u, 4);
                return f;
            }
            return float(double(u) / 4294967295.0);
        }
        return 0.0f;
    };

    const bool premulAlpha = (!ifd.extraSamples.empty() && ifd.extraSamples[0] == 1);
    const size_t nPix = size_t(w) * size_t(h);
    outImg = Image(int(w), int(h));

    for (size_t i = 0; i < nPix; ++i) {
        float r = 0, g = 0, b = 0, a = 1.0f;
        switch (ifd.photometric) {
            case 0: // WhiteIsZero
            case 1: { // BlackIsZero
                float v = readSampleF(i, 0);
                if (ifd.photometric == 0) v = 1.0f - v;
                r = g = b = v;
                if (spp >= 2) a = readSampleF(i, 1);
                break;
            }
            case 2: { // RGB
                r = readSampleF(i, 0);
                g = spp >= 2 ? readSampleF(i, 1) : r;
                b = spp >= 3 ? readSampleF(i, 2) : r;
                if (spp >= 4) a = readSampleF(i, 3);
                break;
            }
            case 3: { // Palette
                const size_t entries = ifd.colorMap.size() / 3;
                size_t idx = (bps == 1 || bps == 8) ? size_t(raw[i * spp]) : size_t(rdU16(raw.data() + i * spp * sampleBytes, ifd.le));
                if (entries > 0) {
                    idx = (std::min)(idx, entries - 1);
                    r = float(ifd.colorMap[idx]) / 65535.0f;
                    g = float(ifd.colorMap[entries + idx]) / 65535.0f;
                    b = float(ifd.colorMap[2 * entries + idx]) / 65535.0f;
                }
                if (spp >= 2) a = readSampleF(i, 1);
                break;
            }
            case 5: { // CMYK
                const float c = readSampleF(i, 0);
                const float m = spp >= 2 ? readSampleF(i, 1) : 0.0f;
                const float y = spp >= 3 ? readSampleF(i, 2) : 0.0f;
                const float k = spp >= 4 ? readSampleF(i, 3) : 0.0f;
                r = (1.0f - c) * (1.0f - k);
                g = (1.0f - m) * (1.0f - k);
                b = (1.0f - y) * (1.0f - k);
                if (spp >= 5) a = readSampleF(i, 4);
                break;
            }
            case 8: // CIELab (signed a*, b*)
            case 9: { // ICCLab (unsigned a*, b*)
                const float L = readSampleF(i, 0);
                float fa = 0.5f, fb = 0.5f;
                if (bps == 8 && spp >= 3) {
                    const uint8_t rawA = raw[i * spp + 1];
                    const uint8_t rawB = raw[i * spp + 2];
                    const uint8_t uA = (ifd.photometric == 8) ? uint8_t(int(int8_t(rawA)) + 128) : rawA;
                    const uint8_t uB = (ifd.photometric == 8) ? uint8_t(int(int8_t(rawB)) + 128) : rawB;
                    fa = float(uA) / 255.0f;
                    fb = float(uB) / 255.0f;
                } else if (spp >= 3) {
                    fa = readSampleF(i, 1);
                    fb = readSampleF(i, 2);
                    if (ifd.photometric == 8) {
                        fa = std::fmod(fa + 0.5f, 1.0f);
                        fb = std::fmod(fb + 0.5f, 1.0f);
                    }
                }
                auto rgb = labToSrgb({L, fa, fb});
                r = rgb[0]; g = rgb[1]; b = rgb[2];
                if (spp >= 4) a = readSampleF(i, 3);
                break;
            }
            default: {
                r = readSampleF(i, 0);
                g = spp >= 2 ? readSampleF(i, 1) : r;
                b = spp >= 3 ? readSampleF(i, 2) : r;
                if (spp >= 4) a = readSampleF(i, 3);
                break;
            }
        }
        a = std::clamp(a, 0.0f, 1.0f);
        if (premulAlpha && a > 0.0f && a < 1.0f) {
            r /= a; g /= a; b /= a;
        }
        outImg.px[i * 4 + 0] = linearF32ToSrgb8(r);
        outImg.px[i * 4 + 1] = linearF32ToSrgb8(g);
        outImg.px[i * 4 + 2] = linearF32ToSrgb8(b);
        outImg.px[i * 4 + 3] = to8(a);
    }
    return true;
}

// Write a standard TIFF 6.0 file (Big-Endian MM or Little-Endian II) from interleaved 8-bit RGB or RGBA.
static bool writeTiff60(const uint8_t* pixels, uint32_t w, uint32_t h, uint16_t spp, bool hasAlpha,
                        float dpi, const TiffExportOptions& opts,
                        const std::vector<uint8_t>* photoshopResources,
                        const std::vector<uint8_t>* imageSourceData,
                        std::vector<uint8_t>& out, std::string& err) {
    if (w == 0 || h == 0 || (spp != 3 && spp != 4)) { err = "invalid TIFF export parameters"; return false; }
    const bool le = isLittle(opts.byteOrder);
    out.clear();

    // Header (8 bytes)
    if (le) { out.push_back('I'); out.push_back('I'); }
    else { out.push_back('M'); out.push_back('M'); }
    wrU16(out, 42, le);
    wrU32(out, 0, le); // IFD0 offset back-patched below

    // Encode strips (64 rows per strip keeps memory low and Deflate compression high)
    const uint32_t rowsPerStrip = (std::min)(h, uint32_t(64));
    const uint32_t stripCount = (h + rowsPerStrip - 1) / rowsPerStrip;
    const size_t rowBytes = size_t(w) * size_t(spp);
    const uint16_t comp = uint16_t(opts.compression);
    const uint16_t pred = (opts.predictor && comp == uint16_t(TiffCompression::Deflate)) ? 2 : 1;

    std::vector<uint32_t> stripOffsets(stripCount), stripCounts(stripCount);
    for (uint32_t s = 0; s < stripCount; ++s) {
        const uint32_t y0 = s * rowsPerStrip;
        const uint32_t rows = (std::min)(rowsPerStrip, h - y0);
        const size_t rawLen = size_t(rows) * rowBytes;
        std::vector<uint8_t> chunk(pixels + size_t(y0) * rowBytes, pixels + size_t(y0) * rowBytes + rawLen);
        if (pred == 2) {
            for (uint32_t r = 0; r < rows; ++r) {
                uint8_t* row = chunk.data() + size_t(r) * rowBytes;
                for (size_t x = rowBytes; x-- > spp;) row[x] = uint8_t(row[x] - row[x - spp]);
            }
        }
        std::vector<uint8_t> encoded;
        if (comp == uint16_t(TiffCompression::Deflate)) {
            encoded = zipCompress(chunk.data(), chunk.size());
        } else if (comp == uint16_t(TiffCompression::PackBits)) {
            for (uint32_t r = 0; r < rows; ++r) packbitsEncode(chunk.data() + size_t(r) * rowBytes, rowBytes, encoded);
        } else {
            encoded = std::move(chunk);
        }
        if (out.size() + encoded.size() > 0xFFFFFFFFull) { err = "TIFF exceeds 4 GiB classic TIFF limit"; return false; }
        stripOffsets[s] = uint32_t(out.size());
        stripCounts[s] = uint32_t(encoded.size());
        out.insert(out.end(), encoded.begin(), encoded.end());
    }
    if (out.size() & 1u) out.push_back(0);

    // Helper to build IFD entries sorted by ascending tag id (TIFF 6.0 spec requirement).
    struct TagEntry {
        uint16_t tag = 0;
        uint16_t type = 0;
        uint32_t count = 0;
        std::vector<uint8_t> valueBytes;
    };
    std::vector<TagEntry> tags;
    auto addShort = [&](uint16_t tag, uint16_t v) {
        TagEntry e{tag, 3, 1, {}}; wrU16(e.valueBytes, v, le); tags.push_back(std::move(e));
    };
    auto addShorts = [&](uint16_t tag, const std::vector<uint16_t>& vs) {
        TagEntry e{tag, 3, uint32_t(vs.size()), {}};
        for (uint16_t v : vs) wrU16(e.valueBytes, v, le);
        tags.push_back(std::move(e));
    };
    auto addLong = [&](uint16_t tag, uint32_t v) {
        TagEntry e{tag, 4, 1, {}}; wrU32(e.valueBytes, v, le); tags.push_back(std::move(e));
    };
    auto addLongs = [&](uint16_t tag, const std::vector<uint32_t>& vs) {
        TagEntry e{tag, 4, uint32_t(vs.size()), {}};
        for (uint32_t v : vs) wrU32(e.valueBytes, v, le);
        tags.push_back(std::move(e));
    };
    auto addRational = [&](uint16_t tag, uint32_t num, uint32_t den) {
        TagEntry e{tag, 5, 1, {}}; wrU32(e.valueBytes, num, le); wrU32(e.valueBytes, den, le); tags.push_back(std::move(e));
    };
    auto addBlob = [&](uint16_t tag, uint16_t type, const std::vector<uint8_t>& blob) {
        if (blob.empty()) return;
        TagEntry e{tag, type, uint32_t(blob.size()), blob};
        tags.push_back(std::move(e));
    };

    const uint32_t dpiNum = uint32_t(std::lround(std::clamp(dpi, 1.0f, 30000.0f) * 10000.0f));
    addLong(256, w);
    addLong(257, h);
    addShorts(258, std::vector<uint16_t>(spp, 8));
    addShort(259, comp);
    addShort(262, 2); // RGB
    addLongs(273, stripOffsets);
    addShort(277, spp);
    addLong(278, rowsPerStrip);
    addLongs(279, stripCounts);
    addRational(282, dpiNum, 10000);
    addRational(283, dpiNum, 10000);
    addShort(284, 1); // Chunky
    addShort(296, 2); // Inches
    if (pred != 1) addShort(317, pred);
    if (hasAlpha) addShort(338, 2); // Unassociated alpha (straight RGBA)
    if (photoshopResources && !photoshopResources->empty()) addBlob(34377, 1, *photoshopResources);
    if (imageSourceData && !imageSourceData->empty()) addBlob(37724, 7, *imageSourceData);

    std::sort(tags.begin(), tags.end(), [](const TagEntry& a, const TagEntry& b) { return a.tag < b.tag; });

    // Write out-of-line tag payloads first
    std::vector<uint32_t> valOffsets(tags.size(), 0);
    for (size_t i = 0; i < tags.size(); ++i) {
        if (tags[i].valueBytes.size() > 4) {
            if (out.size() + tags[i].valueBytes.size() > 0xFFFFFFFFull) { err = "TIFF exceeds 4 GiB classic TIFF limit"; return false; }
            valOffsets[i] = uint32_t(out.size());
            out.insert(out.end(), tags[i].valueBytes.begin(), tags[i].valueBytes.end());
            if (out.size() & 1u) out.push_back(0);
        }
    }

    // Write IFD0
    if (out.size() > 0xFFFFFFFFull) { err = "TIFF IFD offset exceeds 32 bits"; return false; }
    const uint32_t ifdPos = uint32_t(out.size());
    {
        std::vector<uint8_t> offB; wrU32(offB, ifdPos, le);
        std::memcpy(out.data() + 4, offB.data(), 4);
    }
    wrU16(out, uint16_t(tags.size()), le);
    for (size_t i = 0; i < tags.size(); ++i) {
        wrU16(out, tags[i].tag, le);
        wrU16(out, tags[i].type, le);
        wrU32(out, tags[i].count, le);
        if (tags[i].valueBytes.size() <= 4) {
            out.insert(out.end(), tags[i].valueBytes.begin(), tags[i].valueBytes.end());
            for (size_t k = tags[i].valueBytes.size(); k < 4; ++k) out.push_back(0);
        } else {
            wrU32(out, valOffsets[i], le);
        }
    }
    wrU32(out, 0, le); // Next IFD offset = 0
    return true;
}

} // namespace

// ============================================================================
// Public ImageSourceData & Resources API (after PhotoCraft crates/psd/src/tiff.rs)
// ============================================================================

Error ImageSourceData::fromBytes(const uint8_t* data, size_t len, ImageSourceData& out, std::vector<std::string>* warnings) {
    if (len < 36) return Error::make(ErrorKind::Invalid, "not Photoshop image source data");
    Version ver = Version::Psd;
    if (std::memcmp(data, kIsdSigPsd, 36) == 0) ver = Version::Psd;
    else if (std::memcmp(data, kIsdSigPsb, 36) == 0) ver = Version::Psb;
    else return Error::make(ErrorKind::Invalid, "missing Adobe Photoshop Document Data Block header");

    const uint8_t* restPtr = data + 36;
    const size_t restLen = len - 36;
    TiffByteOrder order = TiffByteOrder::Big;
    if (Error e = detectBlockOrder(restPtr, restLen, order)) return e;

    std::vector<uint8_t> bigBuf;
    if (order == TiffByteOrder::Little) {
        Tx tx(restPtr, restLen, ver, TiffByteOrder::Little, TiffByteOrder::Big);
        if (Error e = tx.blocks()) return e;
        if (warnings) warnings->insert(warnings->end(), tx.warnings.begin(), tx.warnings.end());
        bigBuf = std::move(tx.out);
        restPtr = bigBuf.data();
        restLen == 0 ? 0 : 0; // silence unused
    }
    const size_t bigLen = (order == TiffByteOrder::Little) ? bigBuf.size() : restLen;

    Reader r(restPtr, bigLen);
    std::vector<TaggedBlock> blocks;
    std::vector<uint8_t> trailing;
    if (Error e = readBlocks(r, ver, 4, blocks, trailing)) return e;
    for (auto& b : blocks) {
        if (b.padding.has_value() && b.padding->size() <= 3 &&
            std::all_of(b.padding->begin(), b.padding->end(), [](uint8_t x) { return x == 0; })) {
            b.padding = std::nullopt;
        }
    }

    ImageSourceData isd;
    isd.version = ver;
    isd.byteOrder = order;
    for (auto it = blocks.begin(); it != blocks.end(); ++it) {
        if (it->isKey("Layr") || it->isKey("Lr16") || it->isKey("Lr32")) {
            LayerInfo li;
            if (Error e = LayerInfo::readBody(it->data.data(), it->data.size(), ver, li)) return e;
            isd.layerInfo = std::move(li);
            isd.layerInfoKey = it->key;
            blocks.erase(it);
            break;
        }
    }
    for (auto it = blocks.begin(); it != blocks.end(); ++it) {
        if (it->isKey("LMsk")) {
            GlobalLayerMask glm;
            glm.data = std::move(it->data);
            isd.globalLayerMask = std::move(glm);
            blocks.erase(it);
            break;
        }
    }
    isd.globalBlocks = std::move(blocks);
    isd.trailing = std::move(trailing);
    out = std::move(isd);
    return Error::none();
}

Error ImageSourceData::toBytes(TiffByteOrder order, std::vector<uint8_t>& out, std::vector<std::string>* warnings) const {
    const char* sig = isPsb(version) ? kIsdSigPsb : kIsdSigPsd;
    std::vector<uint8_t> body;
    body.insert(body.end(), reinterpret_cast<const uint8_t*>(sig), reinterpret_cast<const uint8_t*>(sig) + 36);

    if (layerInfo.has_value()) {
        std::vector<uint8_t> ldata;
        if (Error e = layerInfo->writeBody(ldata, version)) return e;
        while (ldata.size() % 4 != 0) ldata.push_back(0);
        TaggedBlock tb;
        tb.key = layerInfoKey;
        tb.data = std::move(ldata);
        if (Error e = tb.write(body, version, 4)) return e;
    }
    if (globalLayerMask.has_value()) {
        TaggedBlock tb = TaggedBlock::make("LMsk", globalLayerMask->data);
        if (Error e = tb.write(body, version, 4)) return e;
    }
    for (const auto& b : globalBlocks) {
        if (Error e = b.write(body, version, 4)) return e;
    }
    body.insert(body.end(), trailing.begin(), trailing.end());

    if (order == TiffByteOrder::Big) {
        out = std::move(body);
        return Error::none();
    }

    Tx tx(body.data() + 36, body.size() - 36, version, TiffByteOrder::Big, TiffByteOrder::Little);
    if (Error e = tx.blocks()) return e;
    if (warnings) warnings->insert(warnings->end(), tx.warnings.begin(), tx.warnings.end());
    out.clear();
    out.reserve(36 + tx.out.size());
    out.insert(out.end(), body.begin(), body.begin() + 36);
    out.insert(out.end(), tx.out.begin(), tx.out.end());
    return Error::none();
}

ImageSourceData ImageSourceData::fromPsd(const PsdFile& file) {
    ImageSourceData isd;
    isd.version = file.header.version;
    isd.byteOrder = TiffByteOrder::Big;
    isd.layerInfo = file.layerInfo;
    if (file.layerInfoPlacement.isGlobalBlock) {
        isd.layerInfoKey = file.layerInfoPlacement.key;
    } else {
        isd.layerInfoKey = (file.header.depth == 16) ? std::array<uint8_t, 4>{'L','r','1','6'}
                         : (file.header.depth == 32) ? std::array<uint8_t, 4>{'L','r','3','2'}
                                                     : std::array<uint8_t, 4>{'L','a','y','r'};
    }
    isd.globalLayerMask = file.globalLayerMask;
    isd.globalBlocks = file.globalBlocks;
    isd.trailing = file.layerMaskTrailing;
    return isd;
}

PsdFile ImageSourceData::intoPsd(const Header& header, std::vector<ImageResource> resources, ImageData imageData) const {
    PsdFile f;
    f.header = header;
    f.resources = std::move(resources);
    f.layerInfo = layerInfo;
    if ((layerInfoKey == std::array<uint8_t, 4>{'L','r','1','6'} ||
         layerInfoKey == std::array<uint8_t, 4>{'L','r','3','2'}) && layerInfo.has_value()) {
        f.layerInfoPlacement.isGlobalBlock = true;
        f.layerInfoPlacement.index = 0;
        f.layerInfoPlacement.key = layerInfoKey;
    }
    f.globalLayerMask = globalLayerMask;
    f.globalBlocks = globalBlocks;
    f.layerMaskTrailing = trailing;
    f.imageData = std::move(imageData);
    return f;
}

Error tiffResourcesFromBytes(const uint8_t* data, size_t len, std::vector<ImageResource>& out, std::vector<std::string>* warnings) {
    out.clear();
    if (len == 0) return Error::none();
    TiffByteOrder order = TiffByteOrder::Big;
    if (Error e = detectBlockOrder(data, len, order)) return e;
    std::vector<uint8_t> bigBuf;
    const uint8_t* ptr = data;
    size_t blen = len;
    if (order == TiffByteOrder::Little) {
        Tx tx(data, len, Version::Psd, TiffByteOrder::Little, TiffByteOrder::Big);
        if (Error e = tx.resources()) return e;
        if (warnings) warnings->insert(warnings->end(), tx.warnings.begin(), tx.warnings.end());
        bigBuf = std::move(tx.out);
        ptr = bigBuf.data();
        blen = bigBuf.size();
    }
    Reader r(ptr, blen);
    while (r.remaining() >= 12) {
        ImageResource res;
        if (Error e = res.read(r)) break;
        out.push_back(std::move(res));
    }
    return Error::none();
}

Error tiffResourcesToBytes(const std::vector<ImageResource>& resources, TiffByteOrder order, std::vector<uint8_t>& out, std::vector<std::string>* warnings) {
    std::vector<uint8_t> big;
    for (const auto& res : resources) {
        if (Error e = res.write(big)) return e;
    }
    if (order == TiffByteOrder::Big) {
        out = std::move(big);
        return Error::none();
    }
    Tx tx(big.data(), big.size(), Version::Psd, TiffByteOrder::Big, TiffByteOrder::Little);
    if (Error e = tx.resources()) return e;
    if (warnings) warnings->insert(warnings->end(), tx.warnings.begin(), tx.warnings.end());
    out = std::move(tx.out);
    return Error::none();
}

// ============================================================================
// Public Layered TIFF Import & Export (after PhotoCraft crates/io/src/tiff_layers.rs)
// ============================================================================

bool isTiffPath(const std::string& path) {
    if (path.size() >= 4) {
        std::string e4 = path.substr(path.size() - 4);
        for (char& c : e4) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
        if (e4 == ".tif") return true;
    }
    if (path.size() >= 5) {
        std::string e5 = path.substr(path.size() - 5);
        for (char& c : e5) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
        if (e5 == ".tiff") return true;
    }
    return false;
}

bool importTiffBytes(const std::vector<uint8_t>& bytes, Doc& out, std::string& err, std::vector<std::string>* warnings) {
    TiffIfd ifd;
    if (!parseTiffIfd0(bytes.data(), bytes.size(), ifd, err)) return false;

    Image compositeImg;
    if (!decodeTiffPixels(bytes.data(), bytes.size(), ifd, compositeImg, err)) return false;

    float dpi = 72.0f;
    if (std::isfinite(ifd.xRes) && ifd.xRes > 0.0) {
        dpi = (ifd.resUnit == 3) ? float(ifd.xRes * 2.54) : float(ifd.xRes);
    }

    // Check for Photoshop Layered TIFF Tag 37724 (after PhotoCraft tiff_layers.rs)
    if (!ifd.imageSourceData.empty()) {
        ImageSourceData isd;
        std::vector<std::string> isdWarns;
        Error ie = ImageSourceData::fromBytes(ifd.imageSourceData.data(), ifd.imageSourceData.size(), isd, &isdWarns);
        if (!ie && isd.layerInfo.has_value() && !isd.layerInfo->layers.empty()) {
            if (warnings) warnings->insert(warnings->end(), isdWarns.begin(), isdWarns.end());
            std::vector<ImageResource> resources;
            if (!ifd.photoshopResources.empty()) {
                tiffResourcesFromBytes(ifd.photoshopResources.data(), ifd.photoshopResources.size(), resources, warnings);
            }
            // TIFF DPI wins over resource 1005 copy (after PhotoCraft tiff_layers.rs)
            resources.erase(std::remove_if(resources.begin(), resources.end(),
                                           [](const ImageResource& r) { return r.id == ResId::RESOLUTION_INFO; }),
                            resources.end());
            resources.push_back(ImageResource::make(ResId::RESOLUTION_INFO, ResolutionInfo::fromDpi(double(dpi)).toBytes()));

            // Convert decoded compositeImg to planar 8-bit RGBA as merged fallback
            const size_t n = size_t(ifd.width) * size_t(ifd.height);
            std::vector<uint8_t> mergedPlanes(n * 4);
            for (size_t i = 0; i < n; ++i) {
                mergedPlanes[0 * n + i] = compositeImg.px[i * 4 + 0];
                mergedPlanes[1 * n + i] = compositeImg.px[i * 4 + 1];
                mergedPlanes[2 * n + i] = compositeImg.px[i * 4 + 2];
                mergedPlanes[3 * n + i] = compositeImg.px[i * 4 + 3];
            }
            const uint16_t depth = (isd.layerInfoKey == std::array<uint8_t, 4>{'L','r','1','6'}) ? 16
                                 : (isd.layerInfoKey == std::array<uint8_t, 4>{'L','r','3','2'}) ? 32 : 8;
            ColorMode psdMode = ColorMode::Rgb;
            if (ifd.photometric == 0 || ifd.photometric == 1) psdMode = ColorMode::Grayscale;
            else if (ifd.photometric == 5) psdMode = ColorMode::Cmyk;
            else if (ifd.photometric == 8 || ifd.photometric == 9) psdMode = ColorMode::Lab;

            Header hdr = Header::make(isd.version, ifd.width, ifd.height, 4, depth, psdMode);
            ImageData mergedData;
            mergedData.compression = Compression::Raw;
            mergedData.data = std::move(mergedPlanes);
            PsdFile psd = isd.intoPsd(hdr, std::move(resources), std::move(mergedData));

            Doc layeredDoc;
            std::string psdErr;
            if (importPsdFile(psd, layeredDoc, psdErr, warnings)) {
                layeredDoc.dpi = dpi;
                out = std::move(layeredDoc);
                return true;
            }
            if (warnings) warnings->push_back("layered TIFF PSD data failed (" + psdErr + "); opened flattened");
        } else if (warnings) {
            warnings->push_back("layered TIFF ImageSourceData could not be read; opened flattened");
        }
    }

    // Flat TIFF document
    Doc doc;
    doc.w = compositeImg.w;
    doc.h = compositeImg.h;
    doc.dpi = dpi;
    Layer bg;
    bg.name = "Background";
    bg.img = std::move(compositeImg);
    doc.layers.push_back(std::move(bg));
    doc.active = 0;
    ensureLayerUids(doc);
    out = std::move(doc);
    return true;
}

bool loadTiffDoc(const std::string& path, Doc& out, std::string& err, std::vector<std::string>* warnings) {
    std::ifstream f(u8path(path), std::ios::binary);
    if (!f) { err = "Can't open " + path; return false; }
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), {});
    if (!importTiffBytes(bytes, out, err, warnings)) return false;
    out.path = path;
    return true;
}

bool loadTiffFlatImage(const std::string& path, Image& out, std::string& err) {
    std::ifstream f(u8path(path), std::ios::binary);
    if (!f) { err = "Can't open " + path; return false; }
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), {});
    TiffIfd ifd;
    if (!parseTiffIfd0(bytes.data(), bytes.size(), ifd, err)) return false;
    return decodeTiffPixels(bytes.data(), bytes.size(), ifd, out, err);
}

bool exportTiffBytes(const Doc& doc, std::vector<uint8_t>& out, std::string& err, const TiffExportOptions& opts, std::vector<std::string>* warnings) {
    if (doc.w <= 0 || doc.h <= 0) { err = "document has empty dimensions"; return false; }

    Image comp;
    composite(doc, comp, {0, 0, doc.w, doc.h}, false);
    const size_t n = size_t(doc.w) * size_t(doc.h);
    bool hasAlpha = false;
    for (size_t i = 0; i < n; ++i) {
        if (comp.px[i * 4 + 3] < 255) { hasAlpha = true; break; }
    }

    std::vector<uint8_t> interleaved;
    const uint16_t spp = hasAlpha ? 4 : 3;
    if (hasAlpha) {
        interleaved = comp.px;
    } else {
        interleaved.resize(n * 3);
        for (size_t i = 0; i < n; ++i) {
            interleaved[i * 3 + 0] = comp.px[i * 4 + 0];
            interleaved[i * 3 + 1] = comp.px[i * 4 + 1];
            interleaved[i * 3 + 2] = comp.px[i * 4 + 2];
        }
    }

    std::vector<uint8_t> psResources, psLayers;
    if (opts.layered && !doc.layers.empty()) {
        PsdExportOptions popts;
        popts.forcePsb = (doc.w > 30000 || doc.h > 30000);
        popts.sizeLimitPsb = false;
        popts.mergedMatte = false;
        popts.mergedCompression = Compression::Raw;
        popts.maximizeCompatibility = true;
        PsdFile pf;
        if (Error pe = exportDocToPsd(doc, pf, popts, warnings)) {
            err = "layered TIFF PSD export failed: " + pe.message;
            return false;
        }
        ImageSourceData isd = ImageSourceData::fromPsd(pf);
        if (Error ie = isd.toBytes(opts.byteOrder, psLayers, warnings)) {
            err = "layered TIFF ImageSourceData encode failed: " + ie.message;
            return false;
        }
        if (Error re = tiffResourcesToBytes(pf.resources, opts.byteOrder, psResources, warnings)) {
            err = "layered TIFF resources encode failed: " + re.message;
            return false;
        }
    }

    return writeTiff60(interleaved.data(), uint32_t(doc.w), uint32_t(doc.h), spp, hasAlpha,
                       doc.dpi, opts,
                       psResources.empty() ? nullptr : &psResources,
                       psLayers.empty() ? nullptr : &psLayers,
                       out, err);
}

bool saveTiffDoc(const Doc& doc, const std::string& path, std::string& err, const TiffExportOptions& opts, std::vector<std::string>* warnings) {
    std::vector<uint8_t> bytes;
    if (!exportTiffBytes(doc, bytes, err, opts, warnings)) return false;
    std::ofstream f(u8path(path), std::ios::binary);
    if (!f) { err = "Can't write " + path; return false; }
    if (!bytes.empty()) f.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
    if (!f.good()) { err = "Can't write " + path; return false; }
    return true;
}

} // namespace Codecs
