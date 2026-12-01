// Chimera - Photoshop PSD/PSB binary codec.
// Ported from PhotoCraft (github.com/storytold/photocraft, crates/psd/src/*, MIT OR Apache-2.0).

#include "psd.h"
#include "blend.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <new>

// Defined in doc.cpp via STB_IMAGE_WRITE_IMPLEMENTATION (C linkage).
extern "C" unsigned char* stbi_zlib_compress(unsigned char* data, int data_len, int* out_len, int quality);

namespace Psd {

// ---- helpers ----
namespace {

inline uint16_t readBe16(const uint8_t* p) {
    return uint16_t((uint16_t(p[0]) << 8) | uint16_t(p[1]));
}
inline uint32_t readBe32(const uint8_t* p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}
inline uint64_t readBe64(const uint8_t* p) {
    return (uint64_t(readBe32(p)) << 32) | uint64_t(readBe32(p + 4));
}
inline uint16_t readLe16(const uint8_t* p) {
    return uint16_t(uint16_t(p[0]) | (uint16_t(p[1]) << 8));
}
inline uint32_t readLe32(const uint8_t* p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
inline uint64_t readLe64(const uint8_t* p) {
    return uint64_t(readLe32(p)) | (uint64_t(readLe32(p + 4)) << 32);
}

inline bool mulOverflowU64(uint64_t a, uint64_t b, uint64_t& out) {
    if (a == 0 || b == 0) { out = 0; return false; }
    if (a > (std::numeric_limits<uint64_t>::max)() / b) return true;
    out = a * b;
    return false;
}

inline bool mulOverflowSize(size_t a, size_t b, size_t& out) {
    if (a == 0 || b == 0) { out = 0; return false; }
    if (a > (std::numeric_limits<size_t>::max)() / b) return true;
    out = a * b;
    return false;
}

inline bool addOverflowSize(size_t a, size_t b, size_t& out) {
    if (a > (std::numeric_limits<size_t>::max)() - b) return true;
    out = a + b;
    return false;
}

inline uint64_t satMulU64(uint64_t a, uint64_t b) {
    uint64_t r = 0;
    return mulOverflowU64(a, b, r) ? (std::numeric_limits<uint64_t>::max)() : r;
}

inline uint64_t satAddU64(uint64_t a, uint64_t b) {
    return (a > (std::numeric_limits<uint64_t>::max)() - b) ? (std::numeric_limits<uint64_t>::max)() : (a + b);
}

inline bool tryReserveExact(std::vector<uint8_t>& v, size_t cap) {
    try {
        v.reserve(cap);
        return true;
    } catch (const std::bad_alloc&) {
        return false;
    }
}

// MacRoman 0x80..0xFF -> Unicode codepoint (standard Apple Macintosh encoding).
const uint16_t kMacRomanHigh[128] = {
    0x00C4, 0x00C5, 0x00C7, 0x00C9, 0x00D1, 0x00D6, 0x00DC, 0x00E1,
    0x00E0, 0x00E2, 0x00E4, 0x00E3, 0x00E5, 0x00E7, 0x00E9, 0x00E8,
    0x00EA, 0x00EB, 0x00ED, 0x00EC, 0x00EE, 0x00EF, 0x00F1, 0x00F3,
    0x00F2, 0x00F4, 0x00F6, 0x00F5, 0x00FA, 0x00F9, 0x00FB, 0x00FC,
    0x2020, 0x00B0, 0x00A2, 0x00A3, 0x00A7, 0x2022, 0x00B6, 0x00DF,
    0x00AE, 0x00A9, 0x2122, 0x00B4, 0x00A8, 0x2260, 0x00C6, 0x00D8,
    0x221E, 0x00B1, 0x2264, 0x2265, 0x00A5, 0x00B5, 0x2202, 0x2211,
    0x220F, 0x03C0, 0x222B, 0x00AA, 0x00BA, 0x03A9, 0x00E6, 0x00F8,
    0x00BF, 0x00A1, 0x00AC, 0x221A, 0x0192, 0x2248, 0x2206, 0x00AB,
    0x00BB, 0x2026, 0x00A0, 0x00C0, 0x00C3, 0x00D5, 0x0152, 0x0153,
    0x2013, 0x2014, 0x201C, 0x201D, 0x2018, 0x2019, 0x00F7, 0x25CA,
    0x00FF, 0x0178, 0x2044, 0x20AC, 0x2039, 0x203A, 0xFB01, 0xFB02,
    0x2021, 0x00B7, 0x201A, 0x201E, 0x2030, 0x00C2, 0x00CA, 0x00C1,
    0x00CB, 0x00C8, 0x00CD, 0x00CE, 0x00CF, 0x00CC, 0x00D3, 0x00D4,
    0xF8FF, 0x00D2, 0x00DA, 0x00DB, 0x00D9, 0x0131, 0x02C6, 0x02DC,
    0x00AF, 0x02D8, 0x02D9, 0x02DA, 0x00B8, 0x02DD, 0x02DB, 0x02C7,
};

void appendUtf8Codepoint(std::string& out, uint32_t cp) {
    if (cp <= 0x7F) {
        out.push_back(char(cp));
    } else if (cp <= 0x7FF) {
        out.push_back(char(0xC0 | (cp >> 6)));
        out.push_back(char(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(char(0xE0 | (cp >> 12)));
        out.push_back(char(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(char(0x80 | (cp & 0x3F)));
    } else if (cp <= 0x10FFFF) {
        out.push_back(char(0xF0 | (cp >> 18)));
        out.push_back(char(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(char(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(char(0x80 | (cp & 0x3F)));
    } else {
        // U+FFFD replacement
        out.push_back(char(0xEF));
        out.push_back(char(0xBF));
        out.push_back(char(0xBD));
    }
}

bool isValidUtf8(const uint8_t* s, size_t n) {
    size_t i = 0;
    while (i < n) {
        const uint8_t c = s[i];
        if (c < 0x80) {
            ++i;
        } else if ((c & 0xE0) == 0xC0) {
            if (i + 1 >= n || (s[i + 1] & 0xC0) != 0x80) return false;
            const uint32_t cp = ((uint32_t)(c & 0x1F) << 6) | (s[i + 1] & 0x3F);
            if (cp < 0x80) return false;
            i += 2;
        } else if ((c & 0xF0) == 0xE0) {
            if (i + 2 >= n || (s[i + 1] & 0xC0) != 0x80 || (s[i + 2] & 0xC0) != 0x80) return false;
            const uint32_t cp = ((uint32_t)(c & 0x0F) << 12) | ((uint32_t)(s[i + 1] & 0x3F) << 6) | (s[i + 2] & 0x3F);
            if (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
            i += 3;
        } else if ((c & 0xF8) == 0xF0) {
            if (i + 3 >= n || (s[i + 1] & 0xC0) != 0x80 || (s[i + 2] & 0xC0) != 0x80 || (s[i + 3] & 0xC0) != 0x80) return false;
            const uint32_t cp = ((uint32_t)(c & 0x07) << 18) | ((uint32_t)(s[i + 1] & 0x3F) << 12) |
                                ((uint32_t)(s[i + 2] & 0x3F) << 6) | (s[i + 3] & 0x3F);
            if (cp < 0x10000 || cp > 0x10FFFF) return false;
            i += 4;
        } else {
            return false;
        }
    }
    return true;
}

// ---- RFC 1950 + RFC 1951 streaming inflater with Adler-32 checksum & output cap ----
struct InflateBitReader {
    const uint8_t* data = nullptr;
    size_t len = 0;
    size_t pos = 0;
    uint32_t bitBuf = 0;
    int bitCount = 0;

    bool ensure(int n) {
        while (bitCount < n) {
            if (pos >= len) return false;
            bitBuf |= uint32_t(data[pos++]) << bitCount;
            bitCount += 8;
        }
        return true;
    }
    bool readBits(int n, uint32_t& out) {
        if (!ensure(n)) return false;
        out = bitBuf & ((uint32_t(1) << n) - 1u);
        bitBuf >>= n;
        bitCount -= n;
        return true;
    }
    void alignByte() {
        const int drop = bitCount & 7;
        bitBuf >>= drop;
        bitCount -= drop;
    }
    bool readAlignedBytes(uint8_t* dst, size_t n) {
        // First drain any whole bytes sitting in bitBuf
        size_t i = 0;
        while (i < n && bitCount >= 8) {
            dst[i++] = uint8_t(bitBuf & 0xFF);
            bitBuf >>= 8;
            bitCount -= 8;
        }
        if (pos + (n - i) > len) return false;
        if (n > i) {
            std::memcpy(dst + i, data + pos, n - i);
            pos += (n - i);
        }
        return true;
    }
};

struct HuffTree {
    static constexpr int MAX_BITS = 15;
    static constexpr int MAX_SYMS = 288;
    uint16_t count[MAX_BITS + 1] = {};
    uint16_t symbols[MAX_SYMS] = {};

    bool build(const uint8_t* lengths, int numSyms) {
        std::memset(count, 0, sizeof(count));
        for (int i = 0; i < numSyms; ++i) {
            if (lengths[i] > MAX_BITS) return false;
            if (lengths[i] > 0) ++count[lengths[i]];
        }
        // Check over-subscribed / valid tree
        int left = 1;
        for (int bits = 1; bits <= MAX_BITS; ++bits) {
            left <<= 1;
            left -= count[bits];
            if (left < 0) return false;
        }
        uint16_t offs[MAX_BITS + 1] = {};
        uint16_t sum = 0;
        for (int bits = 1; bits <= MAX_BITS; ++bits) {
            offs[bits] = sum;
            sum = uint16_t(sum + count[bits]);
        }
        for (int i = 0; i < numSyms; ++i) {
            if (lengths[i] > 0) symbols[offs[lengths[i]]++] = uint16_t(i);
        }
        return true;
    }

    bool decode(InflateBitReader& br, int& sym) const {
        int code = 0;
        int first = 0;
        int index = 0;
        for (int bits = 1; bits <= MAX_BITS; ++bits) {
            uint32_t b = 0;
            if (!br.readBits(1, b)) return false;
            code |= int(b);
            const int cnt = count[bits];
            if (code - cnt < first) {
                sym = symbols[index + (code - first)];
                return true;
            }
            index += cnt;
            first = (first + cnt) << 1;
            code <<= 1;
        }
        return false;
    }
};

struct InflateSink {
    static constexpr size_t WIN_SIZE = 32768;
    static constexpr size_t WIN_MASK = WIN_SIZE - 1;
    uint8_t win[WIN_SIZE] = {};
    size_t winPos = 0;
    uint64_t totalOut = 0;
    uint64_t expected = 0;
    uint64_t maxOut = 0;
    bool keep = true;
    std::vector<uint8_t>* out = nullptr;
    uint32_t adlerA = 1;
    uint32_t adlerB = 0;

    bool emitByte(uint8_t b, Error& err) {
        if (totalOut >= maxOut) {
            err = Error::make(ErrorKind::LimitExceeded, "zlib output exceeds the declared size and padding allowance");
            return false;
        }
        win[winPos] = b;
        winPos = (winPos + 1) & WIN_MASK;
        adlerA += b;
        if (adlerA >= 65521u) adlerA -= 65521u;
        adlerB += adlerA;
        if (adlerB >= 65521u) adlerB -= 65521u;
        if (keep && totalOut < expected) {
            try {
                out->push_back(b);
            } catch (const std::bad_alloc&) {
                err = Error::make(ErrorKind::OutOfMemory, "not enough memory for the decoded channel data");
                return false;
            }
        }
        ++totalOut;
        return true;
    }

    bool copyMatch(size_t dist, size_t length, Error& err) {
        if (dist == 0 || dist > WIN_SIZE || dist > totalOut) {
            err = Error::make(ErrorKind::Decompress, "invalid zlib back-reference distance");
            return false;
        }
        if (totalOut + length > maxOut) {
            err = Error::make(ErrorKind::LimitExceeded, "zlib output exceeds the declared size and padding allowance");
            return false;
        }
        size_t src = (winPos - dist) & WIN_MASK;
        for (size_t i = 0; i < length; ++i) {
            const uint8_t b = win[src];
            src = (src + 1) & WIN_MASK;
            win[winPos] = b;
            winPos = (winPos + 1) & WIN_MASK;
            adlerA += b;
            if (adlerA >= 65521u) adlerA -= 65521u;
            adlerB += adlerA;
            if (adlerB >= 65521u) adlerB -= 65521u;
            if (keep && totalOut < expected) {
                try {
                    out->push_back(b);
                } catch (const std::bad_alloc&) {
                    err = Error::make(ErrorKind::OutOfMemory, "not enough memory for the decoded channel data");
                    return false;
                }
            }
            ++totalOut;
        }
        return true;
    }
};

// Inflate a complete RFC 1950 zlib stream, verifying Adler-32 and enforcing `maxOut`.
// If `stopAtExpected` is true, stops early as soon as `expected` bytes are emitted (used by zipDecompress).
Error inflateZlib(const uint8_t* data, size_t len, uint64_t expected, uint64_t maxOut, bool keep, bool stopAtExpected, std::vector<uint8_t>& out) {
    out.clear();
    if (len < 6) return Error::make(ErrorKind::Decompress, "zlib stream too short");
    const uint8_t cmf = data[0];
    const uint8_t flg = data[1];
    if ((cmf & 0x0F) != 8 || (cmf >> 4) > 7) return Error::make(ErrorKind::Decompress, "invalid zlib header");
    if (((uint16_t(cmf) << 8) | uint16_t(flg)) % 31 != 0) return Error::make(ErrorKind::Decompress, "invalid zlib header checksum");
    if ((flg & 0x20) != 0) return Error::make(ErrorKind::Decompress, "preset zlib dictionary unsupported");

    if (keep && expected > 0) {
        const uint64_t bound = (std::min)(expected, satMulU64(uint64_t(len), 1032u));
        if (bound > (std::numeric_limits<size_t>::max)()) {
            return Error::make(ErrorKind::OutOfMemory, "not enough memory for the decoded channel data");
        }
        if (!tryReserveExact(out, size_t(bound))) {
            return Error::make(ErrorKind::OutOfMemory, "not enough memory for the decoded channel data");
        }
    }

    InflateBitReader br;
    br.data = data + 2;
    br.len = len - 2;

    InflateSink sink;
    sink.expected = expected;
    sink.maxOut = maxOut;
    sink.keep = keep;
    sink.out = &out;

    static const uint16_t kLenBase[29] = {
        3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
        35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
    };
    static const uint8_t kLenExtra[29] = {
        0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
        3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
    };
    static const uint16_t kDistBase[30] = {
        1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
        257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577
    };
    static const uint8_t kDistExtra[30] = {
        0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
        7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
    };
    static const uint8_t kCodeLenOrder[19] = {
        16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
    };

    uint32_t bfinal = 0;
    Error err;
    do {
        if (stopAtExpected && sink.totalOut >= expected) return Error::none();
        uint32_t btype = 0;
        if (!br.readBits(1, bfinal) || !br.readBits(2, btype)) {
            return Error::make(ErrorKind::Decompress, "incomplete zlib stream");
        }
        if (btype == 0) {
            br.alignByte();
            uint8_t hdr[4];
            if (!br.readAlignedBytes(hdr, 4)) return Error::make(ErrorKind::Decompress, "truncated stored deflate block");
            const uint16_t blen = readLe16(hdr);
            const uint16_t nlen = readLe16(hdr + 2);
            if (uint16_t(blen ^ 0xFFFFu) != nlen) return Error::make(ErrorKind::Decompress, "corrupt stored deflate block length");
            for (uint16_t i = 0; i < blen; ++i) {
                uint8_t b = 0;
                if (!br.readAlignedBytes(&b, 1)) return Error::make(ErrorKind::Decompress, "truncated stored deflate data");
                if (!sink.emitByte(b, err)) return err;
                if (stopAtExpected && sink.totalOut >= expected) return Error::none();
            }
        } else if (btype == 1 || btype == 2) {
            HuffTree litLenTree, distTree;
            if (btype == 1) {
                uint8_t ll[288];
                for (int i = 0; i <= 143; ++i) ll[i] = 8;
                for (int i = 144; i <= 255; ++i) ll[i] = 9;
                for (int i = 256; i <= 279; ++i) ll[i] = 7;
                for (int i = 280; i <= 287; ++i) ll[i] = 8;
                uint8_t dl[32];
                for (int i = 0; i < 32; ++i) dl[i] = 5;
                litLenTree.build(ll, 288);
                distTree.build(dl, 32);
            } else {
                uint32_t hlit = 0, hdist = 0, hclen = 0;
                if (!br.readBits(5, hlit) || !br.readBits(5, hdist) || !br.readBits(4, hclen)) {
                    return Error::make(ErrorKind::Decompress, "truncated dynamic huffman header");
                }
                const int nLit = int(hlit) + 257;
                const int nDist = int(hdist) + 1;
                const int nClen = int(hclen) + 4;
                if (nLit > 286 || nDist > 30) return Error::make(ErrorKind::Decompress, "invalid dynamic huffman counts");
                uint8_t clLens[19] = {};
                for (int i = 0; i < nClen; ++i) {
                    uint32_t v = 0;
                    if (!br.readBits(3, v)) return Error::make(ErrorKind::Decompress, "truncated code-length table");
                    clLens[kCodeLenOrder[i]] = uint8_t(v);
                }
                HuffTree clTree;
                if (!clTree.build(clLens, 19)) return Error::make(ErrorKind::Decompress, "invalid code-length huffman tree");
                uint8_t allLens[286 + 30] = {};
                int idx = 0;
                const int totalCodes = nLit + nDist;
                while (idx < totalCodes) {
                    int sym = 0;
                    if (!clTree.decode(br, sym)) return Error::make(ErrorKind::Decompress, "corrupt huffman code-length stream");
                    if (sym < 16) {
                        allLens[idx++] = uint8_t(sym);
                    } else if (sym == 16) {
                        if (idx == 0) return Error::make(ErrorKind::Decompress, "invalid repeat in code-length stream");
                        uint32_t extra = 0;
                        if (!br.readBits(2, extra)) return Error::make(ErrorKind::Decompress, "truncated repeat");
                        const int rep = int(extra) + 3;
                        const uint8_t prev = allLens[idx - 1];
                        if (idx + rep > totalCodes) return Error::make(ErrorKind::Decompress, "code-length repeat overflow");
                        for (int r = 0; r < rep; ++r) allLens[idx++] = prev;
                    } else if (sym == 17) {
                        uint32_t extra = 0;
                        if (!br.readBits(3, extra)) return Error::make(ErrorKind::Decompress, "truncated zero repeat");
                        const int rep = int(extra) + 3;
                        if (idx + rep > totalCodes) return Error::make(ErrorKind::Decompress, "code-length zero repeat overflow");
                        for (int r = 0; r < rep; ++r) allLens[idx++] = 0;
                    } else if (sym == 18) {
                        uint32_t extra = 0;
                        if (!br.readBits(7, extra)) return Error::make(ErrorKind::Decompress, "truncated long zero repeat");
                        const int rep = int(extra) + 11;
                        if (idx + rep > totalCodes) return Error::make(ErrorKind::Decompress, "code-length long zero repeat overflow");
                        for (int r = 0; r < rep; ++r) allLens[idx++] = 0;
                    } else {
                        return Error::make(ErrorKind::Decompress, "invalid code-length symbol");
                    }
                }
                if (allLens[256] == 0) return Error::make(ErrorKind::Decompress, "missing end-of-block symbol");
                if (!litLenTree.build(allLens, nLit)) return Error::make(ErrorKind::Decompress, "invalid literal/length huffman tree");
                if (!distTree.build(allLens + nLit, nDist)) return Error::make(ErrorKind::Decompress, "invalid distance huffman tree");
            }

            for (;;) {
                int sym = 0;
                if (!litLenTree.decode(br, sym)) return Error::make(ErrorKind::Decompress, "corrupt deflate symbol");
                if (sym < 256) {
                    if (!sink.emitByte(uint8_t(sym), err)) return err;
                    if (stopAtExpected && sink.totalOut >= expected) return Error::none();
                } else if (sym == 256) {
                    break;
                } else if (sym <= 285) {
                    const int lc = sym - 257;
                    uint32_t extraLen = 0;
                    if (kLenExtra[lc] > 0 && !br.readBits(kLenExtra[lc], extraLen)) {
                        return Error::make(ErrorKind::Decompress, "truncated match length extra bits");
                    }
                    const size_t matchLen = size_t(kLenBase[lc]) + size_t(extraLen);
                    int dsym = 0;
                    if (!distTree.decode(br, dsym) || dsym >= 30) {
                        return Error::make(ErrorKind::Decompress, "corrupt distance symbol");
                    }
                    uint32_t extraDist = 0;
                    if (kDistExtra[dsym] > 0 && !br.readBits(kDistExtra[dsym], extraDist)) {
                        return Error::make(ErrorKind::Decompress, "truncated distance extra bits");
                    }
                    const size_t dist = size_t(kDistBase[dsym]) + size_t(extraDist);
                    const size_t take = stopAtExpected ? (std::min)(matchLen, size_t(expected - sink.totalOut)) : matchLen;
                    if (!sink.copyMatch(dist, take, err)) return err;
                    if (stopAtExpected && sink.totalOut >= expected) return Error::none();
                } else {
                    return Error::make(ErrorKind::Decompress, "invalid deflate literal/length symbol");
                }
            }
        } else {
            return Error::make(ErrorKind::Decompress, "reserved deflate block type");
        }
    } while (!bfinal);

    if (stopAtExpected) {
        if (sink.totalOut < expected) {
            return Error::make(ErrorKind::Decompress, "zlib stream produced fewer bytes than expected");
        }
        return Error::none();
    }

    // Verify 4-byte Adler-32 trailer
    br.alignByte();
    uint8_t trailer[4];
    if (!br.readAlignedBytes(trailer, 4)) return Error::make(ErrorKind::Decompress, "missing zlib Adler-32 trailer");
    const uint32_t expectedAdler = readBe32(trailer);
    const uint32_t actualAdler = (sink.adlerB << 16) | sink.adlerA;
    if (actualAdler != expectedAdler) return Error::make(ErrorKind::Decompress, "zlib Adler-32 checksum mismatch");
    if (sink.totalOut < expected) return Error::make(ErrorKind::Decompress, "zlib stream produced fewer bytes than expected");
    return Error::none();
}

} // namespace

// ---- ColorModeValue & Header (after PhotoCraft crates/psd/src/header.rs) ----

std::optional<uint16_t> ColorModeValue::colorChannels() const {
    switch (raw) {
        case 0: case 1: case 2: case 8: return uint16_t(1);
        case 3: case 9: return uint16_t(3);
        case 4: return uint16_t(4);
        default: return std::nullopt;
    }
}

bool ColorModeValue::isKnown() const {
    return raw == 0 || raw == 1 || raw == 2 || raw == 3 || raw == 4 || raw == 7 || raw == 8 || raw == 9;
}

// after PhotoCraft (crates/psd/src/header.rs row_bytes)
size_t rowBytes(size_t width, uint16_t depth) {
    if (depth == 1) return (width + 7) / 8;
    const size_t bps = (std::max)(size_t(depth / 8), size_t(1));
    size_t out = 0;
    return mulOverflowSize(width, bps, out) ? (std::numeric_limits<size_t>::max)() : out;
}

// after PhotoCraft (crates/psd/src/header.rs Header::validate)
Error Header::validate() const {
    if (channels == 0 || channels > MAX_CHANNELS) {
        return Error::make(ErrorKind::Invalid, "channel count out of range 1..=56");
    }
    if (width == 0 || height == 0) {
        return Error::make(ErrorKind::Invalid, "image dimensions must be at least 1x1");
    }
    if (width > MAX_DIMENSION || height > MAX_DIMENSION) {
        return Error::make(ErrorKind::LimitExceeded, "image dimensions exceed 300000");
    }
    if (depth != 1 && depth != 8 && depth != 16 && depth != 32) {
        return Error::make(ErrorKind::Invalid, "unsupported bit depth");
    }
    return Error::none();
}

static Error readHeader(Reader& r, Header& out) {
    std::array<uint8_t, 4> sig;
    if (Error e = r.arr4(sig)) return e;
    if (sig != std::array<uint8_t, 4>{'8', 'B', 'P', 'S'}) {
        return Error::make(ErrorKind::InvalidSignature, "expected 8BPS signature");
    }
    uint16_t ver = 0;
    if (Error e = r.u16(ver)) return e;
    if (ver == 1) out.version = Version::Psd;
    else if (ver == 2) out.version = Version::Psb;
    else return Error::make(ErrorKind::UnsupportedVersion, "unsupported PSD version");
    if (Error e = r.arr6(out.reserved)) return e;
    if (Error e = r.u16(out.channels)) return e;
    if (Error e = r.u32(out.height)) return e;
    if (Error e = r.u32(out.width)) return e;
    if (Error e = r.u16(out.depth)) return e;
    uint16_t cm = 0;
    if (Error e = r.u16(cm)) return e;
    out.colorMode = ColorModeValue(cm);
    return out.validate();
}

static void writeHeader(const Header& h, std::vector<uint8_t>& out) {
    putTag(out, "8BPS");
    putU16(out, uint16_t(h.version));
    putBytes(out, h.reserved.data(), 6);
    putU16(out, h.channels);
    putU32(out, h.height);
    putU32(out, h.width);
    putU16(out, h.depth);
    putU16(out, h.colorMode.raw);
}

// ---- BlendMode (after PhotoCraft crates/psd/src/blend.rs) ----
namespace {
struct BlendEntry {
    BlendModeKind kind;
    std::array<uint8_t, 4> key;
    int chimeraMode;
};
const BlendEntry kBlendTable[28] = {
    {BlendModeKind::PassThrough,  {'p','a','s','s'}, BM_Normal},
    {BlendModeKind::Normal,       {'n','o','r','m'}, BM_Normal},
    {BlendModeKind::Dissolve,     {'d','i','s','s'}, BM_Dissolve},
    {BlendModeKind::Darken,       {'d','a','r','k'}, BM_Darken},
    {BlendModeKind::Multiply,     {'m','u','l',' '}, BM_Multiply},
    {BlendModeKind::ColorBurn,    {'i','d','i','v'}, BM_ColorBurn},
    {BlendModeKind::LinearBurn,   {'l','b','r','n'}, BM_LinearBurn},
    {BlendModeKind::DarkerColor,  {'d','k','C','l'}, BM_DarkerColor},
    {BlendModeKind::Lighten,      {'l','i','t','e'}, BM_Lighten},
    {BlendModeKind::Screen,       {'s','c','r','n'}, BM_Screen},
    {BlendModeKind::ColorDodge,   {'d','i','v',' '}, BM_ColorDodge},
    {BlendModeKind::LinearDodge,  {'l','d','d','g'}, BM_LinearDodge},
    {BlendModeKind::LighterColor, {'l','g','C','l'}, BM_LighterColor},
    {BlendModeKind::Overlay,      {'o','v','e','r'}, BM_Overlay},
    {BlendModeKind::SoftLight,    {'s','L','i','t'}, BM_SoftLight},
    {BlendModeKind::HardLight,    {'h','L','i','t'}, BM_HardLight},
    {BlendModeKind::VividLight,   {'v','L','i','t'}, BM_VividLight},
    {BlendModeKind::LinearLight,  {'l','L','i','t'}, BM_LinearLight},
    {BlendModeKind::PinLight,     {'p','L','i','t'}, BM_PinLight},
    {BlendModeKind::HardMix,      {'h','M','i','x'}, BM_HardMix},
    {BlendModeKind::Difference,   {'d','i','f','f'}, BM_Difference},
    {BlendModeKind::Exclusion,    {'s','m','u','d'}, BM_Exclusion},
    {BlendModeKind::Subtract,     {'f','s','u','b'}, BM_Subtract},
    {BlendModeKind::Divide,       {'f','d','i','v'}, BM_Divide},
    {BlendModeKind::Hue,          {'h','u','e',' '}, BM_Hue},
    {BlendModeKind::Saturation,   {'s','a','t',' '}, BM_Saturation},
    {BlendModeKind::Color,        {'c','o','l','r'}, BM_Color},
    {BlendModeKind::Luminosity,   {'l','u','m',' '}, BM_Luminosity},
};
} // namespace

// after PhotoCraft (crates/psd/src/blend.rs BlendMode::from_key)
PsdBlendMode PsdBlendMode::fromKey(const std::array<uint8_t, 4>& k) {
    for (const auto& e : kBlendTable) {
        if (e.key == k) return PsdBlendMode(e.kind);
    }
    PsdBlendMode m;
    m.kind = BlendModeKind::Unknown;
    m.unknownKey = k;
    return m;
}

// after PhotoCraft (crates/psd/src/blend.rs BlendMode::key)
std::array<uint8_t, 4> PsdBlendMode::key() const {
    if (kind == BlendModeKind::Unknown) return unknownKey;
    for (const auto& e : kBlendTable) {
        if (e.kind == kind) return e.key;
    }
    return {'n', 'o', 'r', 'm'};
}

int psdBlendToChimera(const PsdBlendMode& bm, bool* isPassThrough, bool* wasUnknown) {
    if (isPassThrough) *isPassThrough = (bm.kind == BlendModeKind::PassThrough);
    if (wasUnknown) *wasUnknown = (bm.kind == BlendModeKind::Unknown);
    if (bm.kind == BlendModeKind::Unknown) return BM_Normal;
    for (const auto& e : kBlendTable) {
        if (e.kind == bm.kind) return e.chimeraMode;
    }
    return BM_Normal;
}

PsdBlendMode chimeraBlendToPsd(int chimeraBlend, bool passThrough) {
    if (passThrough) return PsdBlendMode(BlendModeKind::PassThrough);
    for (size_t i = 1; i < 28; ++i) {
        if (kBlendTable[i].chimeraMode == chimeraBlend) return PsdBlendMode(kBlendTable[i].kind);
    }
    return PsdBlendMode(BlendModeKind::Normal);
}

// ---- Reader / Writer (after PhotoCraft crates/psd/src/io.rs) ----

Error Reader::bytes(size_t n, const uint8_t*& out) {
    if (n > remaining()) return Error::eof(pos_, n - remaining());
    out = data_ + pos_;
    pos_ += n;
    return Error::none();
}

Error Reader::bytesU64(uint64_t n, const uint8_t*& out, size_t& outLen) {
    if (n > (std::numeric_limits<size_t>::max)()) {
        return Error::make(ErrorKind::LimitExceeded, "length exceeds address space");
    }
    outLen = size_t(n);
    return bytes(outLen, out);
}

Error Reader::sub(uint64_t n, Reader& out) {
    const uint8_t* p = nullptr;
    size_t sz = 0;
    if (Error e = bytesU64(n, p, sz)) return e;
    out = Reader(p, sz, little_);
    return Error::none();
}

Error Reader::skip(size_t n) {
    const uint8_t* p = nullptr;
    return bytes(n, p);
}

Error Reader::u8(uint8_t& out) {
    const uint8_t* p = nullptr;
    if (Error e = bytes(1, p)) return e;
    out = p[0];
    return Error::none();
}

Error Reader::u16(uint16_t& out) {
    const uint8_t* p = nullptr;
    if (Error e = bytes(2, p)) return e;
    out = little_ ? readLe16(p) : readBe16(p);
    return Error::none();
}

Error Reader::i16(int16_t& out) {
    uint16_t v = 0;
    if (Error e = u16(v)) return e;
    out = static_cast<int16_t>(v);
    return Error::none();
}

Error Reader::u32(uint32_t& out) {
    const uint8_t* p = nullptr;
    if (Error e = bytes(4, p)) return e;
    out = little_ ? readLe32(p) : readBe32(p);
    return Error::none();
}

Error Reader::i32(int32_t& out) {
    uint32_t v = 0;
    if (Error e = u32(v)) return e;
    out = static_cast<int32_t>(v);
    return Error::none();
}

Error Reader::u64(uint64_t& out) {
    const uint8_t* p = nullptr;
    if (Error e = bytes(8, p)) return e;
    out = little_ ? readLe64(p) : readBe64(p);
    return Error::none();
}

Error Reader::i64(int64_t& out) {
    uint64_t v = 0;
    if (Error e = u64(v)) return e;
    out = static_cast<int64_t>(v);
    return Error::none();
}

Error Reader::f64(double& out) {
    uint64_t bits = 0;
    if (Error e = u64(bits)) return e;
    std::memcpy(&out, &bits, 8);
    return Error::none();
}

Error Reader::arr4(std::array<uint8_t, 4>& out) {
    const uint8_t* p = nullptr;
    if (Error e = bytes(4, p)) return e;
    std::memcpy(out.data(), p, 4);
    return Error::none();
}

Error Reader::arr6(std::array<uint8_t, 6>& out) {
    const uint8_t* p = nullptr;
    if (Error e = bytes(6, p)) return e;
    std::memcpy(out.data(), p, 6);
    return Error::none();
}

Error Reader::lenField(bool longLen, uint64_t& out) {
    if (longLen) return u64(out);
    uint32_t v = 0;
    if (Error e = u32(v)) return e;
    out = v;
    return Error::none();
}

Error Reader::checkCount(uint64_t count, uint64_t minItemSize) const {
    const uint64_t need = satMulU64(count, minItemSize);
    if (need > uint64_t(remaining())) {
        const uint64_t diff = need - uint64_t(remaining());
        return Error::eof(pos_, diff > (std::numeric_limits<size_t>::max)() ? (std::numeric_limits<size_t>::max)() : size_t(diff));
    }
    return Error::none();
}

void putU8(std::vector<uint8_t>& out, uint8_t v) { out.push_back(v); }
void putU16(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(uint8_t(v >> 8));
    out.push_back(uint8_t(v));
}
void putI16(std::vector<uint8_t>& out, int16_t v) { putU16(out, uint16_t(v)); }
void putU32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(uint8_t(v >> 24));
    out.push_back(uint8_t(v >> 16));
    out.push_back(uint8_t(v >> 8));
    out.push_back(uint8_t(v));
}
void putI32(std::vector<uint8_t>& out, int32_t v) { putU32(out, uint32_t(v)); }
void putU64(std::vector<uint8_t>& out, uint64_t v) {
    putU32(out, uint32_t(v >> 32));
    putU32(out, uint32_t(v));
}
void putI64(std::vector<uint8_t>& out, int64_t v) { putU64(out, uint64_t(v)); }
void putF64(std::vector<uint8_t>& out, double v) {
    uint64_t bits = 0;
    std::memcpy(&bits, &v, 8);
    putU64(out, bits);
}
void putBytes(std::vector<uint8_t>& out, const uint8_t* p, size_t n) {
    if (n > 0) out.insert(out.end(), p, p + n);
}
void putTag(std::vector<uint8_t>& out, const char tag[4]) {
    putBytes(out, reinterpret_cast<const uint8_t*>(tag), 4);
}
Error putLen(std::vector<uint8_t>& out, uint64_t v, bool longLen) {
    if (longLen) {
        putU64(out, v);
        return Error::none();
    }
    if (v > (std::numeric_limits<uint32_t>::max)()) {
        return Error::make(ErrorKind::LimitExceeded, "section too large for 32-bit length (use PSB)");
    }
    putU32(out, uint32_t(v));
    return Error::none();
}
size_t beginLen(std::vector<uint8_t>& out, bool longLen) {
    const size_t at = out.size();
    out.insert(out.end(), longLen ? 8 : 4, 0);
    return at;
}
Error endLen(std::vector<uint8_t>& out, size_t at, bool longLen) {
    const size_t hdr = longLen ? 8 : 4;
    const uint64_t n = uint64_t(out.size() - at - hdr);
    if (longLen) {
        for (int i = 0; i < 8; ++i) out[at + i] = uint8_t(n >> (56 - 8 * i));
        return Error::none();
    }
    if (n > (std::numeric_limits<uint32_t>::max)()) {
        return Error::make(ErrorKind::LimitExceeded, "section too large for 32-bit length (use PSB)");
    }
    const uint32_t v = uint32_t(n);
    out[at] = uint8_t(v >> 24);
    out[at + 1] = uint8_t(v >> 16);
    out[at + 2] = uint8_t(v >> 8);
    out[at + 3] = uint8_t(v);
    return Error::none();
}

// after PhotoCraft (crates/psd/src/io.rs read_pascal / write_pascal)
Error readPascal(Reader& r, size_t align, std::vector<uint8_t>& out) {
    uint8_t n = 0;
    if (Error e = r.u8(n)) return e;
    const uint8_t* p = nullptr;
    if (Error e = r.bytes(n, p)) return e;
    out.assign(p, p + n);
    const size_t total = 1 + size_t(n);
    const size_t pad = (align - (total % align)) % align;
    return r.skip(pad);
}

void writePascal(std::vector<uint8_t>& out, const std::vector<uint8_t>& name, size_t align) {
    const size_t n = (std::min)(name.size(), size_t(255));
    putU8(out, uint8_t(n));
    putBytes(out, name.data(), n);
    const size_t total = 1 + n;
    const size_t pad = (align - (total % align)) % align;
    out.insert(out.end(), pad, 0);
}

// after PhotoCraft (crates/psd/src/io.rs decode_legacy_name / encode_legacy_name)
std::string decodeLegacyName(const std::vector<uint8_t>& bytes) {
    if (isValidUtf8(bytes.data(), bytes.size())) {
        return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    }
    std::string out;
    out.reserve(bytes.size() * 2);
    for (uint8_t c : bytes) appendUtf8Codepoint(out, c);
    return out;
}

std::string decodeMacRoman(const uint8_t* bytes, size_t len) {
    std::string out;
    out.reserve(len);
    for (size_t i = 0; i < len; ++i) {
        const uint8_t c = bytes[i];
        if (c < 0x80) out.push_back(char(c));
        else appendUtf8Codepoint(out, kMacRomanHigh[c - 0x80]);
    }
    return out;
}

std::vector<uint8_t> encodeLegacyName(const std::string& s) {
    std::vector<uint8_t> out;
    size_t i = 0;
    while (i < s.size() && out.size() < 255) {
        const uint8_t c = uint8_t(s[i]);
        if (c < 0x80) {
            out.push_back((c >= 0x20 && c != 0x7F) ? c : uint8_t('?'));
            ++i;
        } else {
            // Skip multi-byte UTF-8 sequence as one '?'
            out.push_back(uint8_t('?'));
            if ((c & 0xE0) == 0xC0) i += 2;
            else if ((c & 0xF0) == 0xE0) i += 3;
            else if ((c & 0xF8) == 0xF0) i += 4;
            else ++i;
            if (i > s.size()) break;
        }
    }
    return out;
}

std::vector<uint16_t> utf8ToUtf16(const std::string& s) {
    std::vector<uint16_t> out;
    size_t i = 0;
    const size_t n = s.size();
    while (i < n) {
        const uint8_t c = uint8_t(s[i]);
        uint32_t cp = 0xFFFD;
        if (c < 0x80) {
            cp = c;
            ++i;
        } else if ((c & 0xE0) == 0xC0 && i + 1 < n && (uint8_t(s[i + 1]) & 0xC0) == 0x80) {
            cp = (uint32_t(c & 0x1F) << 6) | uint32_t(uint8_t(s[i + 1]) & 0x3F);
            i += 2;
        } else if ((c & 0xF0) == 0xE0 && i + 2 < n && (uint8_t(s[i + 1]) & 0xC0) == 0x80 && (uint8_t(s[i + 2]) & 0xC0) == 0x80) {
            cp = (uint32_t(c & 0x0F) << 12) | (uint32_t(uint8_t(s[i + 1]) & 0x3F) << 6) | uint32_t(uint8_t(s[i + 2]) & 0x3F);
            i += 3;
        } else if ((c & 0xF8) == 0xF0 && i + 3 < n && (uint8_t(s[i + 1]) & 0xC0) == 0x80 &&
                   (uint8_t(s[i + 2]) & 0xC0) == 0x80 && (uint8_t(s[i + 3]) & 0xC0) == 0x80) {
            cp = (uint32_t(c & 0x07) << 18) | (uint32_t(uint8_t(s[i + 1]) & 0x3F) << 12) |
                 (uint32_t(uint8_t(s[i + 2]) & 0x3F) << 6) | uint32_t(uint8_t(s[i + 3]) & 0x3F);
            i += 4;
        } else {
            ++i;
        }
        if (cp <= 0xFFFF) {
            out.push_back(uint16_t(cp));
        } else if (cp <= 0x10FFFF) {
            cp -= 0x10000;
            out.push_back(uint16_t(0xD800 + (cp >> 10)));
            out.push_back(uint16_t(0xDC00 + (cp & 0x3FF)));
        }
    }
    return out;
}

std::string utf16ToUtf8(const std::vector<uint16_t>& units, bool stripTrailingNul) {
    size_t end = units.size();
    if (stripTrailingNul) {
        while (end > 0 && units[end - 1] == 0) --end;
    }
    std::string out;
    out.reserve(end);
    for (size_t i = 0; i < end; ++i) {
        const uint16_t u = units[i];
        if (u >= 0xD800 && u <= 0xDBFF) {
            if (i + 1 < end && units[i + 1] >= 0xDC00 && units[i + 1] <= 0xDFFF) {
                const uint32_t cp = 0x10000u + ((uint32_t(u - 0xD800u) << 10) | uint32_t(units[i + 1] - 0xDC00u));
                appendUtf8Codepoint(out, cp);
                ++i;
            } else {
                appendUtf8Codepoint(out, 0xFFFD);
            }
        } else if (u >= 0xDC00 && u <= 0xDFFF) {
            appendUtf8Codepoint(out, 0xFFFD);
        } else {
            appendUtf8Codepoint(out, u);
        }
    }
    return out;
}

Error readUnicodeUnits(Reader& r, std::vector<uint16_t>& out) {
    uint32_t n = 0;
    if (Error e = r.u32(n)) return e;
    if (Error e = r.checkCount(n, 2)) return e;
    out.clear();
    out.reserve((std::min)(size_t(n), size_t(4096)));
    for (uint32_t i = 0; i < n; ++i) {
        uint16_t u = 0;
        if (Error e = r.u16(u)) return e;
        out.push_back(u);
    }
    return Error::none();
}

void writeUnicodeUnits(std::vector<uint8_t>& out, const std::vector<uint16_t>& units) {
    putU32(out, uint32_t(units.size()));
    for (uint16_t u : units) putU16(out, u);
}

// ---- Compression (after PhotoCraft crates/psd/src/compression.rs) ----

Error PlaneLayout::rows(size_t& out) const {
    if (mulOverflowSize(planes, height, out)) {
        return Error::make(ErrorKind::LimitExceeded, "row count overflow");
    }
    return Error::none();
}

Error PlaneLayout::totalBytes(uint64_t& out) const {
    uint64_t ph = 0;
    if (mulOverflowU64(uint64_t(planes), uint64_t(height), ph)) {
        return Error::make(ErrorKind::LimitExceeded, "decoded size overflow");
    }
    const size_t rb = rowBytes();
    if (mulOverflowU64(ph, uint64_t(rb), out)) {
        return Error::make(ErrorKind::LimitExceeded, "decoded size overflow");
    }
    return Error::none();
}

Error PlaneLayout::decodedLen(size_t& out) const {
    uint64_t total = 0;
    if (Error e = totalBytes(total)) return e;
    if (total > MAX_DECODED_BYTES) {
        return Error::make(ErrorKind::LimitExceeded, "decoded channel data exceeds MAX_DECODED_BYTES");
    }
    if (total > (std::numeric_limits<size_t>::max)()) {
        return Error::make(ErrorKind::LimitExceeded, "decoded size exceeds address space");
    }
    out = size_t(total);
    return Error::none();
}

// after PhotoCraft (crates/psd/src/compression.rs packbits::encode)
void packbitsEncode(const uint8_t* src, size_t n, std::vector<uint8_t>& out) {
    size_t i = 0;
    while (i < n) {
        size_t run = 1;
        while (i + run < n && run < 128 && src[i + run] == src[i]) ++run;
        if (run >= 2) {
            out.push_back(uint8_t(int8_t(1 - int(run))));
            out.push_back(src[i]);
            i += run;
            continue;
        }
        const size_t start = i;
        size_t len = 0;
        while (i < n && len < 128) {
            if (i + 2 < n && src[i] == src[i + 1] && src[i] == src[i + 2]) break;
            ++i;
            ++len;
        }
        out.push_back(uint8_t(len - 1));
        out.insert(out.end(), src + start, src + start + len);
    }
}

std::vector<uint8_t> packbitsEncodeVec(const uint8_t* src, size_t len) {
    std::vector<uint8_t> v;
    v.reserve(len + len / 128 + 1);
    packbitsEncode(src, len, v);
    return v;
}

// after PhotoCraft (crates/psd/src/compression.rs packbits::decode_into)
Error packbitsDecodeInto(const uint8_t* src, size_t len, size_t expected, std::vector<uint8_t>& out) {
    size_t target = 0;
    if (addOverflowSize(out.size(), expected, target)) {
        return Error::make(ErrorKind::LimitExceeded, "PackBits output length overflows size_t");
    }
    size_t i = 0;
    while (out.size() < target) {
        if (i >= len) return Error::make(ErrorKind::Decompress, "PackBits row ended early");
        const int8_t h = static_cast<int8_t>(src[i++]);
        if (h >= 0) {
            const size_t litLen = size_t(h) + 1;
            if (litLen > len - i) return Error::make(ErrorKind::Decompress, "PackBits literal truncated");
            if (litLen > target - out.size()) return Error::make(ErrorKind::Decompress, "PackBits literal overflows row");
            out.insert(out.end(), src + i, src + i + litLen);
            i += litLen;
        } else if (h != -128) {
            const size_t runLen = size_t(1 - int(h));
            if (i >= len) return Error::make(ErrorKind::Decompress, "PackBits run truncated");
            const uint8_t b = src[i++];
            if (runLen > target - out.size()) return Error::make(ErrorKind::Decompress, "PackBits run overflows row");
            out.insert(out.end(), runLen, b);
        }
    }
    return Error::none();
}

Error packbitsDecode(const uint8_t* src, size_t len, size_t expected, std::vector<uint8_t>& out) {
    out.clear();
    const size_t cap = (std::min)(expected, size_t(satMulU64(uint64_t(len), 64u)));
    if (!tryReserveExact(out, cap)) return Error::make(ErrorKind::OutOfMemory, "out of memory for PackBits output");
    return packbitsDecodeInto(src, len, expected, out);
}

// after PhotoCraft (crates/psd/src/compression.rs zip_compress)
std::vector<uint8_t> zipCompress(const uint8_t* data, size_t len) {
    if (len == 0) {
        // Canonical valid empty RFC 1950 zlib stream (Adler-32 of empty is 1).
        return {0x78, 0x9C, 0x03, 0x00, 0x00, 0x00, 0x00, 0x01};
    }
    int outLen = 0;
    unsigned char* z = stbi_zlib_compress(const_cast<unsigned char*>(data), int(len), &outLen, 8);
    if (!z || outLen <= 0) {
        if (z) std::free(z);
        return {};
    }
    std::vector<uint8_t> res(z, z + outLen);
    std::free(z);
    return res;
}

// after PhotoCraft (crates/psd/src/compression.rs zip_decompress)
Error zipDecompress(const uint8_t* data, size_t len, size_t expected, std::vector<uint8_t>& out) {
    if (expected == 0) {
        out.clear();
        return Error::none();
    }
    return inflateZlib(data, len, uint64_t(expected), uint64_t(expected), true, true, out);
}

// after PhotoCraft (crates/psd/src/compression.rs inflate_checked)
Error inflateChecked(const uint8_t* data, size_t len, uint64_t expected, bool keep, std::vector<uint8_t>& out) {
    const uint64_t maxOut = satAddU64(expected, uint64_t(1) << 20);
    return inflateZlib(data, len, expected, maxOut, keep, false, out);
}

// after PhotoCraft (crates/psd/src/compression.rs predict)
Error predict(std::vector<uint8_t>& buf, const PlaneLayout& layout) {
    const size_t rb = layout.rowBytes();
    if (rb == 0) return Error::none();
    const size_t w = layout.width;
    std::vector<uint8_t> scratch;
    const size_t nRows = buf.size() / rb;
    for (size_t r = 0; r < nRows; ++r) {
        uint8_t* row = buf.data() + r * rb;
        if (layout.depth == 1 || layout.depth == 8) {
            for (size_t i = rb - 1; i >= 1; --i) row[i] = uint8_t(row[i] - row[i - 1]);
        } else if (layout.depth == 16) {
            uint16_t prev = 0;
            for (size_t i = 0; i < w; ++i) {
                const uint16_t cur = readBe16(row + 2 * i);
                const uint16_t d = uint16_t(cur - prev);
                row[2 * i] = uint8_t(d >> 8);
                row[2 * i + 1] = uint8_t(d);
                prev = cur;
            }
        } else if (layout.depth == 32) {
            scratch.assign(rb, 0);
            uint8_t prev[4] = {0, 0, 0, 0};
            if (w > 0) {
                const uint8_t* last = row + 4 * (w - 1);
                prev[1] = last[0];
                prev[2] = last[1];
                prev[3] = last[2];
            }
            for (size_t i = 0; i < w; ++i) {
                const uint8_t* s = row + 4 * i;
                scratch[i] = uint8_t(s[0] - prev[0]);
                scratch[w + i] = uint8_t(s[1] - prev[1]);
                scratch[2 * w + i] = uint8_t(s[2] - prev[2]);
                scratch[3 * w + i] = uint8_t(s[3] - prev[3]);
                prev[0] = s[0]; prev[1] = s[1]; prev[2] = s[2]; prev[3] = s[3];
            }
            std::memcpy(row, scratch.data(), rb);
        } else {
            return Error::make(ErrorKind::Unsupported, "unsupported prediction bit depth");
        }
    }
    return Error::none();
}

// after PhotoCraft (crates/psd/src/compression.rs unpredict)
Error unpredict(std::vector<uint8_t>& buf, const PlaneLayout& layout) {
    const size_t rb = layout.rowBytes();
    if (rb == 0) return Error::none();
    const size_t w = layout.width;
    std::vector<uint8_t> scratch;
    const size_t nRows = buf.size() / rb;
    for (size_t r = 0; r < nRows; ++r) {
        uint8_t* row = buf.data() + r * rb;
        if (layout.depth == 1 || layout.depth == 8) {
            for (size_t i = 1; i < rb; ++i) row[i] = uint8_t(row[i] + row[i - 1]);
        } else if (layout.depth == 16) {
            uint16_t acc = 0;
            for (size_t i = 0; i < w; ++i) {
                acc = uint16_t(acc + readBe16(row + 2 * i));
                row[2 * i] = uint8_t(acc >> 8);
                row[2 * i + 1] = uint8_t(acc);
            }
        } else if (layout.depth == 32) {
            scratch.assign(row, row + rb);
            uint8_t b1 = 0, b2 = 0, b3 = 0;
            for (size_t i = 0; i < w; ++i) b1 = uint8_t(b1 + scratch[i]);
            b2 = b1;
            for (size_t i = 0; i < w; ++i) b2 = uint8_t(b2 + scratch[w + i]);
            b3 = b2;
            for (size_t i = 0; i < w; ++i) b3 = uint8_t(b3 + scratch[2 * w + i]);
            uint8_t acc[4] = {0, b1, b2, b3};
            for (size_t i = 0; i < w; ++i) {
                acc[0] = uint8_t(acc[0] + scratch[i]);
                acc[1] = uint8_t(acc[1] + scratch[w + i]);
                acc[2] = uint8_t(acc[2] + scratch[2 * w + i]);
                acc[3] = uint8_t(acc[3] + scratch[3 * w + i]);
                row[4 * i] = acc[0];
                row[4 * i + 1] = acc[1];
                row[4 * i + 2] = acc[2];
                row[4 * i + 3] = acc[3];
            }
        } else {
            return Error::make(ErrorKind::Unsupported, "unsupported prediction bit depth");
        }
    }
    return Error::none();
}

static Error readRleCount(Reader& r, Version v, size_t& out) {
    if (isPsb(v)) {
        uint32_t c = 0;
        if (Error e = r.u32(c)) return e;
        out = size_t(c);
    } else {
        uint16_t c = 0;
        if (Error e = r.u16(c)) return e;
        out = size_t(c);
    }
    return Error::none();
}

// after PhotoCraft (crates/psd/src/compression.rs decode_rle)
static Error decodeRle(const uint8_t* data, size_t len, const PlaneLayout& layout, size_t total, std::vector<uint8_t>& out) {
    size_t rows = 0;
    if (Error e = layout.rows(rows)) return e;
    const size_t rb = layout.rowBytes();
    Reader r(data, len);
    if (Error e = r.checkCount(rows, layout.countSize())) return e;
    std::vector<size_t> counts;
    counts.reserve(rows);
    for (size_t i = 0; i < rows; ++i) {
        size_t c = 0;
        if (Error e = readRleCount(r, layout.version, c)) return e;
        counts.push_back(c);
    }
    if (uint64_t(total) > satMulU64(uint64_t(r.remaining()), 64u)) {
        return Error::make(ErrorKind::Decompress, "RLE data too short for declared size");
    }
    out.clear();
    if (!tryReserveExact(out, total)) {
        return Error::make(ErrorKind::OutOfMemory, "not enough memory for the decoded channel data");
    }
    for (size_t c : counts) {
        const uint8_t* rowPtr = nullptr;
        if (Error e = r.bytes(c, rowPtr)) return e;
        if (Error e = packbitsDecodeInto(rowPtr, c, rb, out)) return e;
    }
    return Error::none();
}

// after PhotoCraft (crates/psd/src/compression.rs encode_rle)
static Error encodeRle(const uint8_t* decoded, const PlaneLayout& layout, std::vector<uint8_t>& out) {
    size_t rows = 0;
    if (Error e = layout.rows(rows)) return e;
    const size_t rb = layout.rowBytes();
    const size_t cs = layout.countSize();
    out.clear();
    if (rows == 0) return Error::none();

    std::vector<size_t> lens(rows, 0);
    std::vector<uint8_t> scratch;
    scratch.reserve(rb + (rb + 127) / 128 + 1);
    size_t packedTotal = 0;
    for (size_t r = 0; r < rows; ++r) {
        scratch.clear();
        packbitsEncode(decoded + r * rb, rb, scratch);
        if (cs == 2 && scratch.size() > 65535) {
            return Error::make(ErrorKind::LimitExceeded, "RLE row exceeds 65535 bytes (use PSB)");
        }
        lens[r] = scratch.size();
        packedTotal += scratch.size();
    }
    out.resize(rows * cs + packedTotal);
    for (size_t r = 0; r < rows; ++r) {
        if (cs == 2) {
            out[r * 2] = uint8_t(lens[r] >> 8);
            out[r * 2 + 1] = uint8_t(lens[r]);
        } else {
            const uint32_t v = uint32_t(lens[r]);
            out[r * 4] = uint8_t(v >> 24);
            out[r * 4 + 1] = uint8_t(v >> 16);
            out[r * 4 + 2] = uint8_t(v >> 8);
            out[r * 4 + 3] = uint8_t(v);
        }
    }
    size_t dstOff = rows * cs;
    for (size_t r = 0; r < rows; ++r) {
        scratch.clear();
        packbitsEncode(decoded + r * rb, rb, scratch);
        if (!scratch.empty()) std::memcpy(out.data() + dstOff, scratch.data(), scratch.size());
        dstOff += scratch.size();
    }
    return Error::none();
}

// after PhotoCraft (crates/psd/src/compression.rs decode_planes)
Error decodePlanes(Compression compression, const uint8_t* data, size_t len, const PlaneLayout& layout, std::vector<uint8_t>& out) {
    size_t total = 0;
    if (Error e = layout.decodedLen(total)) return e;
    switch (compression.raw) {
        case Compression::Raw: {
            if (len < total) return Error::eof(len, total - len);
            out.clear();
            if (!tryReserveExact(out, total)) {
                return Error::make(ErrorKind::OutOfMemory, "not enough memory for the decoded channel data");
            }
            out.assign(data, data + total);
            return Error::none();
        }
        case Compression::Rle:
            return decodeRle(data, len, layout, total, out);
        case Compression::Zip:
            return inflateChecked(data, len, uint64_t(total), true, out);
        case Compression::ZipPrediction: {
            if (Error e = inflateChecked(data, len, uint64_t(total), true, out)) return e;
            return unpredict(out, layout);
        }
        default:
            return Error::make(ErrorKind::Unsupported, "unsupported compression method");
    }
}

// after PhotoCraft (crates/psd/src/compression.rs encode_planes)
Error encodePlanes(Compression compression, const uint8_t* decoded, size_t len, const PlaneLayout& layout, std::vector<uint8_t>& out) {
    size_t total = 0;
    if (Error e = layout.decodedLen(total)) return e;
    if (len != total) {
        return Error::make(ErrorKind::Invalid, "decoded buffer length does not match layout");
    }
    switch (compression.raw) {
        case Compression::Raw:
            out.assign(decoded, decoded + len);
            return Error::none();
        case Compression::Rle:
            return encodeRle(decoded, layout, out);
        case Compression::Zip:
            out = zipCompress(decoded, len);
            return Error::none();
        case Compression::ZipPrediction: {
            std::vector<uint8_t> tmp(decoded, decoded + len);
            if (Error e = predict(tmp, layout)) return e;
            out = zipCompress(tmp.data(), tmp.size());
            return Error::none();
        }
        default:
            return Error::make(ErrorKind::Unsupported, "unsupported compression method");
    }
}

// after PhotoCraft (crates/psd/src/compression.rs validate_planes)
Error validatePlanes(Compression compression, const uint8_t* data, size_t len, const PlaneLayout& layout) {
    uint64_t total = 0;
    if (Error e = layout.totalBytes(total)) return e;
    switch (compression.raw) {
        case Compression::Raw:
            if (uint64_t(len) < total) {
                const uint64_t diff = total - uint64_t(len);
                return Error::eof(len, diff > (std::numeric_limits<size_t>::max)() ? (std::numeric_limits<size_t>::max)() : size_t(diff));
            }
            return Error::none();
        case Compression::Rle: {
            size_t rows = 0;
            if (Error e = layout.rows(rows)) return e;
            Reader r(data, len);
            if (Error e = r.checkCount(rows, layout.countSize())) return e;
            uint64_t sum = 0;
            for (size_t i = 0; i < rows; ++i) {
                size_t c = 0;
                if (Error e = readRleCount(r, layout.version, c)) return e;
                sum += uint64_t(c);
            }
            if (sum > uint64_t(r.remaining())) {
                const uint64_t diff = sum - uint64_t(r.remaining());
                return Error::eof(len, diff > (std::numeric_limits<size_t>::max)() ? (std::numeric_limits<size_t>::max)() : size_t(diff));
            }
            return Error::none();
        }
        case Compression::Zip:
        case Compression::ZipPrediction: {
            if (total > MAX_DECODED_BYTES) return Error::none();
            std::vector<uint8_t> dummy;
            return inflateChecked(data, len, total, false, dummy);
        }
        default:
            return Error::none();
    }
}

// ---- ActionDescriptor (after PhotoCraft crates/psd/src/descriptor.rs) ----

UnicodeString UnicodeString::fromUtf8(const std::string& s) {
    return {utf8ToUtf16(s)};
}

UnicodeString UnicodeString::fromUtf8Nul(const std::string& s) {
    UnicodeString u{utf8ToUtf16(s)};
    u.units.push_back(0);
    return u;
}

Error UnicodeString::read(Reader& r) { return readUnicodeUnits(r, units); }
void UnicodeString::write(std::vector<uint8_t>& out) const { writeUnicodeUnits(out, units); }

// after PhotoCraft (crates/psd/src/descriptor.rs Id::new)
Id Id::make(const std::string& s) {
    const bool isStringId = (s == "warp" || s == "list" || s == "time");
    Id id;
    if (s.size() == 4 && !isStringId) {
        id.isCode = true;
        std::memcpy(id.code.data(), s.data(), 4);
    } else {
        id.isCode = false;
        id.str.assign(s.begin(), s.end());
    }
    return id;
}

bool Id::is(const char* s) const {
    const size_t n = std::strlen(s);
    if (isCode) return n == 4 && std::memcmp(code.data(), s, 4) == 0;
    return str.size() == n && (n == 0 || std::memcmp(str.data(), s, n) == 0);
}

std::string Id::asString() const {
    if (isCode) return std::string(reinterpret_cast<const char*>(code.data()), 4);
    return std::string(reinterpret_cast<const char*>(str.data()), str.size());
}

Error Id::read(Reader& r) {
    uint32_t n = 0;
    if (Error e = r.u32(n)) return e;
    if (n == 0) {
        isCode = true;
        str.clear();
        return r.arr4(code);
    }
    isCode = false;
    const uint8_t* p = nullptr;
    size_t sz = 0;
    if (Error e = r.bytesU64(n, p, sz)) return e;
    str.assign(p, p + sz);
    return Error::none();
}

void Id::write(std::vector<uint8_t>& out) const {
    if (isCode) {
        putU32(out, 0);
        putBytes(out, code.data(), 4);
    } else {
        putU32(out, uint32_t(str.size()));
        putBytes(out, str.data(), str.size());
    }
}

Error Class::read(Reader& r) {
    if (Error e = name.read(r)) return e;
    return classId.read(r);
}

void Class::write(std::vector<uint8_t>& out) const {
    name.write(out);
    classId.write(out);
}

bool ReferenceItem::operator==(const ReferenceItem& o) const {
    if (kind != o.kind || cls != o.cls) return false;
    switch (kind) {
        case Property: return key == o.key;
        case ClassRef: return true;
        case Enumerated: return typeId == o.typeId && value == o.value;
        case Offset: return offset == o.offset;
        case Identifier: return id == o.id;
        case Index: return index == o.index;
        case Name: return name == o.name;
    }
    return true;
}

Value Value::makeDouble(double v) { Value x; x.kind = Double; x.dbl = v; return x; }
Value Value::makeUnitFloat(const char u[4], double v) {
    Value x; x.kind = UnitFloat;
    std::memcpy(x.unit.data(), u, 4);
    x.dbl = v;
    return x;
}
Value Value::makeText(const UnicodeString& s) { Value x; x.kind = Text; x.text = s; return x; }
Value Value::makeEnum(const std::string& typeId, const std::string& val) {
    Value x; x.kind = Enumerated;
    x.enumType = Id::make(typeId);
    x.enumValue = Id::make(val);
    return x;
}
Value Value::makeInt(int32_t v) { Value x; x.kind = Integer; x.i32 = v; return x; }
Value Value::makeLargeInt(int64_t v) { Value x; x.kind = LargeInteger; x.i64 = v; return x; }
Value Value::makeBool(bool v) { Value x; x.kind = Boolean; x.boolean = v; return x; }
Value Value::makeDesc(const Descriptor& d) { Value x; x.kind = DescriptorObj; x.desc = std::make_shared<Descriptor>(d); return x; }
Value Value::makeList(std::vector<Value> items) { Value x; x.kind = List; x.list = std::move(items); return x; }
Value Value::makeRawData(std::vector<uint8_t> raw) { Value x; x.kind = RawData; x.bytes = std::move(raw); return x; }

bool Value::operator==(const Value& o) const {
    if (kind != o.kind) return false;
    switch (kind) {
        case Reference: return refs == o.refs;
        case DescriptorObj:
        case GlobalObject: return (desc && o.desc) ? (*desc == *o.desc) : (desc == o.desc);
        case List: return list == o.list;
        case Double: return dbl == o.dbl;
        case UnitFloat: return unit == o.unit && dbl == o.dbl;
        case UnitFloats: return unit == o.unit && floats == o.floats;
        case Text: return text == o.text;
        case Enumerated: return enumType == o.enumType && enumValue == o.enumValue;
        case Integer: return i32 == o.i32;
        case LargeInteger: return i64 == o.i64;
        case Boolean: return boolean == o.boolean;
        case ClassVal:
        case GlobalClass: return cls == o.cls;
        case Alias:
        case Path:
        case RawData: return bytes == o.bytes;
        case ObjectArray: return obArPrefix == o.obArPrefix && ((desc && o.desc) ? (*desc == *o.desc) : (desc == o.desc));
    }
    return true;
}

static Error readRefItem(Reader& r, ReferenceItem& out) {
    std::array<uint8_t, 4> ty;
    if (Error e = r.arr4(ty)) return e;
    if (ty == std::array<uint8_t, 4>{'p','r','o','p'}) {
        out.kind = ReferenceItem::Property;
        if (Error e = out.cls.read(r)) return e;
        return out.key.read(r);
    }
    if (ty == std::array<uint8_t, 4>{'C','l','s','s'}) {
        out.kind = ReferenceItem::ClassRef;
        return out.cls.read(r);
    }
    if (ty == std::array<uint8_t, 4>{'E','n','m','r'}) {
        out.kind = ReferenceItem::Enumerated;
        if (Error e = out.cls.read(r)) return e;
        if (Error e = out.typeId.read(r)) return e;
        return out.value.read(r);
    }
    if (ty == std::array<uint8_t, 4>{'r','e','l','e'}) {
        out.kind = ReferenceItem::Offset;
        if (Error e = out.cls.read(r)) return e;
        return r.i32(out.offset);
    }
    if (ty == std::array<uint8_t, 4>{'I','d','n','t'}) {
        out.kind = ReferenceItem::Identifier;
        if (Error e = out.cls.read(r)) return e;
        return r.u32(out.id);
    }
    if (ty == std::array<uint8_t, 4>{'i','n','d','x'}) {
        out.kind = ReferenceItem::Index;
        if (Error e = out.cls.read(r)) return e;
        return r.u32(out.index);
    }
    if (ty == std::array<uint8_t, 4>{'n','a','m','e'}) {
        out.kind = ReferenceItem::Name;
        if (Error e = out.cls.read(r)) return e;
        return out.name.read(r);
    }
    return Error::make(ErrorKind::Unsupported, "unsupported reference item type");
}

static void writeRefItem(const ReferenceItem& it, std::vector<uint8_t>& out) {
    switch (it.kind) {
        case ReferenceItem::Property: putTag(out, "prop"); it.cls.write(out); it.key.write(out); break;
        case ReferenceItem::ClassRef: putTag(out, "Clss"); it.cls.write(out); break;
        case ReferenceItem::Enumerated: putTag(out, "Enmr"); it.cls.write(out); it.typeId.write(out); it.value.write(out); break;
        case ReferenceItem::Offset: putTag(out, "rele"); it.cls.write(out); putI32(out, it.offset); break;
        case ReferenceItem::Identifier: putTag(out, "Idnt"); it.cls.write(out); putU32(out, it.id); break;
        case ReferenceItem::Index: putTag(out, "indx"); it.cls.write(out); putU32(out, it.index); break;
        case ReferenceItem::Name: putTag(out, "name"); it.cls.write(out); it.name.write(out); break;
    }
}

static Error readDescValue(Reader& r, size_t depth, Value& out) {
    if (depth > MAX_DESCRIPTOR_DEPTH) return Error::make(ErrorKind::LimitExceeded, "descriptor nesting too deep");
    std::array<uint8_t, 4> ty;
    if (Error e = r.arr4(ty)) return e;
    auto eq = [&](const char s[4]) {
        return ty[0] == uint8_t(s[0]) && ty[1] == uint8_t(s[1]) && ty[2] == uint8_t(s[2]) && ty[3] == uint8_t(s[3]);
    };
    constexpr size_t MAX_PREALLOC = 4096;
    if (eq("obj ")) {
        out.kind = Value::Reference;
        uint32_t n = 0;
        if (Error e = r.u32(n)) return e;
        if (Error e = r.checkCount(n, 8)) return e;
        out.refs.reserve((std::min)(size_t(n), MAX_PREALLOC));
        for (uint32_t i = 0; i < n; ++i) {
            ReferenceItem it;
            if (Error e = readRefItem(r, it)) return e;
            out.refs.push_back(std::move(it));
        }
        return Error::none();
    }
    if (eq("Objc") || eq("GlbO")) {
        out.kind = eq("Objc") ? Value::DescriptorObj : Value::GlobalObject;
        out.desc = std::make_shared<Descriptor>();
        return out.desc->read(r, depth + 1);
    }
    if (eq("VlLs")) {
        out.kind = Value::List;
        uint32_t n = 0;
        if (Error e = r.u32(n)) return e;
        if (Error e = r.checkCount(n, 4)) return e;
        out.list.reserve((std::min)(size_t(n), MAX_PREALLOC));
        for (uint32_t i = 0; i < n; ++i) {
            Value v;
            if (Error e = readDescValue(r, depth + 1, v)) return e;
            out.list.push_back(std::move(v));
        }
        return Error::none();
    }
    if (eq("doub")) { out.kind = Value::Double; return r.f64(out.dbl); }
    if (eq("UntF")) {
        out.kind = Value::UnitFloat;
        if (Error e = r.arr4(out.unit)) return e;
        return r.f64(out.dbl);
    }
    if (eq("UnFl")) {
        out.kind = Value::UnitFloats;
        if (Error e = r.arr4(out.unit)) return e;
        uint32_t n = 0;
        if (Error e = r.u32(n)) return e;
        if (Error e = r.checkCount(n, 8)) return e;
        out.floats.reserve((std::min)(size_t(n), MAX_PREALLOC));
        for (uint32_t i = 0; i < n; ++i) {
            double v = 0;
            if (Error e = r.f64(v)) return e;
            out.floats.push_back(v);
        }
        return Error::none();
    }
    if (eq("TEXT")) { out.kind = Value::Text; return out.text.read(r); }
    if (eq("enum")) {
        out.kind = Value::Enumerated;
        if (Error e = out.enumType.read(r)) return e;
        return out.enumValue.read(r);
    }
    if (eq("long")) { out.kind = Value::Integer; return r.i32(out.i32); }
    if (eq("comp")) { out.kind = Value::LargeInteger; return r.i64(out.i64); }
    if (eq("bool")) {
        out.kind = Value::Boolean;
        uint8_t b = 0;
        if (Error e = r.u8(b)) return e;
        out.boolean = (b != 0);
        return Error::none();
    }
    if (eq("type") || eq("GlbC")) {
        out.kind = eq("type") ? Value::ClassVal : Value::GlobalClass;
        return out.cls.read(r);
    }
    if (eq("alis") || eq("Pth ") || eq("tdta")) {
        out.kind = eq("alis") ? Value::Alias : (eq("Pth ") ? Value::Path : Value::RawData);
        uint32_t n = 0;
        if (Error e = r.u32(n)) return e;
        const uint8_t* p = nullptr;
        size_t sz = 0;
        if (Error e = r.bytesU64(n, p, sz)) return e;
        out.bytes.assign(p, p + sz);
        return Error::none();
    }
    if (eq("ObAr")) {
        out.kind = Value::ObjectArray;
        if (Error e = r.u32(out.obArPrefix)) return e;
        out.desc = std::make_shared<Descriptor>();
        return out.desc->read(r, depth + 1);
    }
    return Error::make(ErrorKind::Unsupported, "unsupported descriptor OSType");
}

static void writeDescValue(const Value& v, std::vector<uint8_t>& out) {
    switch (v.kind) {
        case Value::Reference:
            putTag(out, "obj ");
            putU32(out, uint32_t(v.refs.size()));
            for (const auto& it : v.refs) writeRefItem(it, out);
            break;
        case Value::DescriptorObj:
            putTag(out, "Objc");
            if (v.desc) v.desc->write(out); else Descriptor{}.write(out);
            break;
        case Value::GlobalObject:
            putTag(out, "GlbO");
            if (v.desc) v.desc->write(out); else Descriptor{}.write(out);
            break;
        case Value::List:
            putTag(out, "VlLs");
            putU32(out, uint32_t(v.list.size()));
            for (const auto& it : v.list) writeDescValue(it, out);
            break;
        case Value::Double:
            putTag(out, "doub");
            putF64(out, v.dbl);
            break;
        case Value::UnitFloat:
            putTag(out, "UntF");
            putBytes(out, v.unit.data(), 4);
            putF64(out, v.dbl);
            break;
        case Value::UnitFloats:
            putTag(out, "UnFl");
            putBytes(out, v.unit.data(), 4);
            putU32(out, uint32_t(v.floats.size()));
            for (double f : v.floats) putF64(out, f);
            break;
        case Value::Text:
            putTag(out, "TEXT");
            v.text.write(out);
            break;
        case Value::Enumerated:
            putTag(out, "enum");
            v.enumType.write(out);
            v.enumValue.write(out);
            break;
        case Value::Integer:
            putTag(out, "long");
            putI32(out, v.i32);
            break;
        case Value::LargeInteger:
            putTag(out, "comp");
            putI64(out, v.i64);
            break;
        case Value::Boolean:
            putTag(out, "bool");
            putU8(out, v.boolean ? 1 : 0);
            break;
        case Value::ClassVal:
            putTag(out, "type");
            v.cls.write(out);
            break;
        case Value::GlobalClass:
            putTag(out, "GlbC");
            v.cls.write(out);
            break;
        case Value::Alias:
            putTag(out, "alis");
            putU32(out, uint32_t(v.bytes.size()));
            putBytes(out, v.bytes.data(), v.bytes.size());
            break;
        case Value::Path:
            putTag(out, "Pth ");
            putU32(out, uint32_t(v.bytes.size()));
            putBytes(out, v.bytes.data(), v.bytes.size());
            break;
        case Value::RawData:
            putTag(out, "tdta");
            putU32(out, uint32_t(v.bytes.size()));
            putBytes(out, v.bytes.data(), v.bytes.size());
            break;
        case Value::ObjectArray:
            putTag(out, "ObAr");
            putU32(out, v.obArPrefix);
            if (v.desc) v.desc->write(out); else Descriptor{}.write(out);
            break;
    }
}

const Value* Descriptor::get(const char* key) const {
    for (const auto& kv : items) {
        if (kv.first.is(key)) return &kv.second;
    }
    return nullptr;
}

Error Descriptor::read(Reader& r, size_t depth) {
    if (depth > MAX_DESCRIPTOR_DEPTH) return Error::make(ErrorKind::LimitExceeded, "descriptor nesting too deep");
    if (Error e = name.read(r)) return e;
    if (Error e = classId.read(r)) return e;
    uint32_t n = 0;
    if (Error e = r.u32(n)) return e;
    if (Error e = r.checkCount(n, 10)) return e;
    items.clear();
    items.reserve((std::min)(size_t(n), size_t(4096)));
    for (uint32_t i = 0; i < n; ++i) {
        Id k;
        Value v;
        if (Error e = k.read(r)) return e;
        if (Error e = readDescValue(r, depth + 1, v)) return e;
        items.emplace_back(std::move(k), std::move(v));
    }
    return Error::none();
}

void Descriptor::write(std::vector<uint8_t>& out) const {
    name.write(out);
    classId.write(out);
    putU32(out, uint32_t(items.size()));
    for (const auto& kv : items) {
        kv.first.write(out);
        writeDescValue(kv.second, out);
    }
}

Error Descriptor::fromBytes(const uint8_t* data, size_t len, Descriptor& out) {
    Reader r(data, len);
    if (Error e = out.read(r, 0)) return e;
    if (!r.empty()) return Error::make(ErrorKind::Invalid, "trailing bytes after descriptor");
    return Error::none();
}

std::vector<uint8_t> Descriptor::toBytes() const {
    std::vector<uint8_t> out;
    write(out);
    return out;
}

Error VersionedDescriptor::read(Reader& r) {
    if (Error e = r.u32(version)) return e;
    if (version != 16) return Error::make(ErrorKind::Invalid, "descriptor version != 16");
    return descriptor.read(r, 0);
}

void VersionedDescriptor::write(std::vector<uint8_t>& out) const {
    putU32(out, version);
    descriptor.write(out);
}

Error VersionedDescriptor::fromBytes(const uint8_t* data, size_t len, VersionedDescriptor& out) {
    Reader r(data, len);
    if (Error e = out.read(r)) return e;
    if (!r.empty()) return Error::make(ErrorKind::Invalid, "trailing bytes after versioned descriptor");
    return Error::none();
}

Error VersionedDescriptor::parsePrefix(const uint8_t* data, size_t len, VersionedDescriptor& out, size_t& consumed) {
    Reader r(data, len);
    if (Error e = out.read(r)) return e;
    consumed = r.pos();
    return Error::none();
}

std::vector<uint8_t> VersionedDescriptor::toBytes() const {
    std::vector<uint8_t> out;
    write(out);
    return out;
}

// ---- TaggedBlock (after PhotoCraft crates/psd/src/tagged.rs) ----

static const std::array<uint8_t, 4> kPsbLongKeys[21] = {
    {'L','M','s','k'}, {'L','r','1','6'}, {'L','r','3','2'}, {'L','a','y','r'},
    {'M','t','1','6'}, {'M','t','3','2'}, {'M','t','r','n'}, {'A','l','p','h'},
    {'F','M','s','k'}, {'l','n','k','2'}, {'F','E','i','d'}, {'F','X','i','d'},
    {'P','x','S','D'}, {'l','n','k','3'}, {'l','n','k','E'}, {'p','t','h','s'},
    {'e','x','t','d'}, {'e','x','t','n'}, {'F','E','L','S'}, {'c','i','n','f'},
    {'a','r','t','d'},
};

bool usesLongLength(Version v, const std::array<uint8_t, 4>& key) {
    if (!isPsb(v)) return false;
    for (const auto& k : kPsbLongKeys) {
        if (k == key) return true;
    }
    return false;
}

static bool isBlockSig(const uint8_t* b, size_t n) {
    if (n < 4) return false;
    return std::memcmp(b, "8BIM", 4) == 0 || std::memcmp(b, "8B64", 4) == 0 ||
           std::memcmp(b, "MIB8", 4) == 0 || std::memcmp(b, "46B8", 4) == 0;
}

TaggedBlock TaggedBlock::make(const char k[4], std::vector<uint8_t> d) {
    TaggedBlock b;
    std::memcpy(b.key.data(), k, 4);
    b.data = std::move(d);
    return b;
}

TaggedBlock TaggedBlock::unicodeName(const std::string& name) {
    std::vector<uint8_t> d;
    UnicodeString::fromUtf8(name).write(d);
    while (d.size() % 4 != 0) d.push_back(0);
    return make("luni", std::move(d));
}

TaggedBlock TaggedBlock::sectionDivider(uint32_t kind, std::optional<PsdBlendMode> bm, std::optional<uint32_t> subType) {
    std::vector<uint8_t> d;
    putU32(d, kind);
    if (bm.has_value()) {
        putTag(d, "8BIM");
        auto k = bm->key();
        putBytes(d, k.data(), 4);
        if (subType.has_value()) putU32(d, *subType);
    }
    return make("lsct", std::move(d));
}

TaggedBlock TaggedBlock::layerId(uint32_t id) {
    std::vector<uint8_t> d;
    putU32(d, id);
    return make("lyid", std::move(d));
}

TaggedBlock TaggedBlock::fillOpacity(uint8_t v) { return flagBlock("iOpa", v); }

TaggedBlock TaggedBlock::protection(uint32_t flags) {
    std::vector<uint8_t> d;
    putU32(d, flags);
    return make("lspf", std::move(d));
}

TaggedBlock TaggedBlock::sheetColor(uint16_t color) {
    std::vector<uint8_t> d;
    putU16(d, color);
    d.insert(d.end(), 6, 0);
    return make("lclr", std::move(d));
}

TaggedBlock TaggedBlock::flagBlock(const char k[4], uint8_t v) {
    return make(k, {v, 0, 0, 0});
}

bool TaggedBlock::isForeignOrder() const {
    return signature == std::array<uint8_t, 4>{'M','I','B','8'} ||
           signature == std::array<uint8_t, 4>{'4','6','B','8'};
}

bool TaggedBlock::isMergedTransparencyMarker() const {
    return isKey("Mtrn") || isKey("MTrn") || isKey("Mt16") || isKey("Mt32");
}

size_t TaggedBlock::encodedLenAligned(Version v, size_t alignment) const {
    const size_t l = usesLongLength(v, key) ? 8 : 4;
    const size_t p = padding.has_value() ? padding->size() : defaultPadding(data.size(), alignment);
    return 8 + l + data.size() + p;
}

Error TaggedBlock::write(std::vector<uint8_t>& out, Version v, size_t alignment) const {
    putBytes(out, signature.data(), 4);
    putBytes(out, key.data(), 4);
    if (Error e = putLen(out, data.size(), usesLongLength(v, key))) return e;
    putBytes(out, data.data(), data.size());
    if (padding.has_value()) {
        putBytes(out, padding->data(), padding->size());
    } else {
        out.insert(out.end(), defaultPadding(data.size(), alignment), 0);
    }
    return Error::none();
}

std::optional<std::string> TaggedBlock::parseUnicodeName() const {
    Reader r(data);
    UnicodeString s;
    if (s.read(r)) return std::nullopt;
    return s.toStringLossy();
}

std::optional<SectionDivider> TaggedBlock::parseSectionDivider() const {
    Reader r(data);
    SectionDivider sd;
    if (r.u32(sd.rawKind)) return std::nullopt;
    if (r.remaining() >= 8) {
        std::array<uint8_t, 4> sig;
        if (r.arr4(sig) || sig != std::array<uint8_t, 4>{'8','B','I','M'}) return std::nullopt;
        std::array<uint8_t, 4> k;
        if (r.arr4(k)) return std::nullopt;
        sd.blendMode = PsdBlendMode::fromKey(k);
        if (r.remaining() >= 4) {
            uint32_t st = 0;
            if (r.u32(st)) return std::nullopt;
            sd.subType = st;
        }
    }
    return sd;
}

std::optional<uint32_t> TaggedBlock::parseLayerId() const {
    Reader r(data);
    uint32_t v = 0;
    if (r.u32(v)) return std::nullopt;
    return v;
}

std::optional<uint8_t> TaggedBlock::parseFillOpacity() const {
    return parseFlagByte();
}

std::optional<uint32_t> TaggedBlock::parseProtection() const {
    Reader r(data);
    uint32_t v = 0;
    if (r.u32(v)) return std::nullopt;
    return v;
}

std::optional<uint16_t> TaggedBlock::parseSheetColor() const {
    Reader r(data);
    uint16_t v = 0;
    if (r.u16(v)) return std::nullopt;
    return v;
}

std::optional<uint8_t> TaggedBlock::parseFlagByte() const {
    if (data.empty()) return std::nullopt;
    return data[0];
}

// after PhotoCraft (crates/psd/src/tagged.rs read_blocks_with)
template <typename ConsumeFn>
static Error readBlocksWith(Reader& r, Version v, size_t alignment, std::vector<TaggedBlock>& outBlocks,
                            std::vector<uint8_t>& outTrailing, ConsumeFn&& consume) {
    outBlocks.clear();
    outTrailing.clear();
    for (;;) {
        const size_t rem = r.remaining();
        const uint8_t* rest = r.peekRest();
        if (rem < 12 || !isBlockSig(rest, rem)) {
            outTrailing.assign(rest, rest + rem);
            return r.skip(rem);
        }
        std::array<uint8_t, 4> sig, key;
        if (Error e = r.arr4(sig)) return e;
        if (Error e = r.arr4(key)) return e;
        uint64_t len = 0;
        if (Error e = r.lenField(usesLongLength(v, key), len)) return e;
        const uint8_t* payload = nullptr;
        size_t payloadLen = 0;
        if (Error e = r.bytesU64(len, payload, payloadLen)) return e;

        const size_t afterRem = r.remaining();
        const uint8_t* afterPtr = r.peekRest();
        std::optional<size_t> pad;
        for (size_t k = 0; k <= 3; ++k) {
            if (k == afterRem || (k < afterRem && isBlockSig(afterPtr + k, afterRem - k))) {
                pad = k;
                break;
            }
        }
        const size_t defPad = TaggedBlock::defaultPadding(payloadLen, alignment);
        size_t actualPad = 0;
        if (pad.has_value()) {
            actualPad = *pad;
        } else if (afterRem >= defPad) {
            bool allZero = true;
            for (size_t k = 0; k < defPad; ++k) if (afterPtr[k] != 0) { allZero = false; break; }
            actualPad = allZero ? defPad : 0;
        }
        const uint8_t* padPtr = nullptr;
        if (Error e = r.bytes(actualPad, padPtr)) return e;
        bool isDefault = (actualPad == defPad);
        for (size_t k = 0; isDefault && k < actualPad; ++k) if (padPtr[k] != 0) isDefault = false;
        std::optional<std::vector<uint8_t>> optPad;
        if (!isDefault) optPad = std::vector<uint8_t>(padPtr, padPtr + actualPad);

        if (!consume(outBlocks.size(), sig, key, payload, payloadLen, optPad)) {
            TaggedBlock b;
            b.signature = sig;
            b.key = key;
            b.data.assign(payload, payload + payloadLen);
            b.padding = std::move(optPad);
            outBlocks.push_back(std::move(b));
        }
    }
}

Error readBlocks(Reader& r, Version v, size_t alignment, std::vector<TaggedBlock>& outBlocks, std::vector<uint8_t>& outTrailing) {
    return readBlocksWith(r, v, alignment, outBlocks, outTrailing,
        [](size_t, const std::array<uint8_t, 4>&, const std::array<uint8_t, 4>&, const uint8_t*, size_t, const std::optional<std::vector<uint8_t>>&) {
            return false;
        });
}

Error writeBlocks(std::vector<uint8_t>& out, const std::vector<TaggedBlock>& blocks, Version v, size_t alignment) {
    for (const auto& b : blocks) {
        if (Error e = b.write(out, v, alignment)) return e;
    }
    return Error::none();
}

// ---- Image Resources (after PhotoCraft crates/psd/src/resources.rs) ----

ResolutionInfo ResolutionInfo::fromDpi(double dpi) {
    const double scaled = std::round(dpi * 65536.0);
    const double clamped = std::clamp(scaled, 0.0, double((std::numeric_limits<uint32_t>::max)()));
    const uint32_t f = uint32_t(clamped);
    return {f, 1, 1, f, 1, 1};
}

Error ResolutionInfo::fromBytes(const uint8_t* data, size_t len, ResolutionInfo& out) {
    Reader r(data, len);
    if (Error e = r.u32(out.hResFixed)) return e;
    if (Error e = r.u16(out.hResUnit)) return e;
    if (Error e = r.u16(out.widthUnit)) return e;
    if (Error e = r.u32(out.vResFixed)) return e;
    if (Error e = r.u16(out.vResUnit)) return e;
    return r.u16(out.heightUnit);
}

std::vector<uint8_t> ResolutionInfo::toBytes() const {
    std::vector<uint8_t> v;
    v.reserve(16);
    putU32(v, hResFixed);
    putU16(v, hResUnit);
    putU16(v, widthUnit);
    putU32(v, vResFixed);
    putU16(v, vResUnit);
    putU16(v, heightUnit);
    return v;
}

Error VersionInfo::fromBytes(const uint8_t* data, size_t len, VersionInfo& out) {
    Reader r(data, len);
    if (Error e = r.u32(out.version)) return e;
    uint8_t merged = 0;
    if (Error e = r.u8(merged)) return e;
    out.hasRealMergedData = (merged != 0);
    if (Error e = out.writer.read(r)) return e;
    if (Error e = out.reader.read(r)) return e;
    return r.u32(out.fileVersion);
}

std::vector<uint8_t> VersionInfo::toBytes() const {
    std::vector<uint8_t> v;
    putU32(v, version);
    putU8(v, hasRealMergedData ? 1 : 0);
    writer.write(v);
    reader.write(v);
    putU32(v, fileVersion);
    return v;
}

ImageResource ImageResource::make(uint16_t id, std::vector<uint8_t> data, std::vector<uint8_t> name) {
    ImageResource r;
    r.id = id;
    r.name = std::move(name);
    r.data = std::move(data);
    return r;
}

ImageResource ImageResource::versionInfoResource(bool hasRealMergedData) {
    VersionInfo vi;
    vi.version = 1;
    vi.hasRealMergedData = hasRealMergedData;
    vi.writer = UnicodeString::fromUtf8("Adobe Photoshop");
    vi.reader = UnicodeString::fromUtf8("Adobe Photoshop 2026");
    vi.fileVersion = 1;
    return make(ResId::VERSION_INFO, vi.toBytes());
}

Error ImageResource::read(Reader& r) {
    if (Error e = r.arr4(signature)) return e;
    auto isKnownSig = [&](const std::array<uint8_t, 4>& s) {
        return s == std::array<uint8_t, 4>{'8','B','I','M'} ||
               s == std::array<uint8_t, 4>{'M','e','S','a'} ||
               s == std::array<uint8_t, 4>{'A','g','H','g'} ||
               s == std::array<uint8_t, 4>{'P','H','U','T'} ||
               s == std::array<uint8_t, 4>{'D','C','S','R'};
    };
    if (!isKnownSig(signature)) {
        return Error::make(ErrorKind::InvalidSignature, "expected 8BIM resource signature");
    }
    if (Error e = r.u16(id)) return e;
    if (Error e = readPascal(r, 2, name)) return e;
    uint32_t len = 0;
    if (Error e = r.u32(len)) return e;
    const uint8_t* p = nullptr;
    size_t sz = 0;
    if (Error e = r.bytesU64(len, p, sz)) return e;
    data.assign(p, p + sz);
    if ((len & 1u) != 0) {
        if (Error e = r.skip(1)) return e;
    }
    return Error::none();
}

Error ImageResource::write(std::vector<uint8_t>& out) const {
    putBytes(out, signature.data(), 4);
    putU16(out, id);
    writePascal(out, name, 2);
    if (Error e = putLen(out, data.size(), false)) return e;
    putBytes(out, data.data(), data.size());
    if ((data.size() & 1u) != 0) putU8(out, 0);
    return Error::none();
}

Error readResourceSection(Reader& r, std::vector<ImageResource>& out) {
    out.clear();
    uint32_t len = 0;
    if (Error e = r.u32(len)) return e;
    Reader s(nullptr, 0);
    if (Error e = r.sub(len, s)) return e;
    while (!s.empty()) {
        ImageResource res;
        if (Error e = res.read(s)) return e;
        out.push_back(std::move(res));
    }
    return Error::none();
}

Error writeResourceSection(std::vector<uint8_t>& out, const std::vector<ImageResource>& resources) {
    const size_t at = beginLen(out, false);
    for (const auto& res : resources) {
        if (Error e = res.write(out)) return e;
    }
    return endLen(out, at, false);
}

// ---- LayerRecord, LayerMask, RowDecoder, LayerInfo (after PhotoCraft crates/psd/src/layer.rs, rows.rs) ----

PsdRect PsdRect::fromXYWH(int32_t left, int32_t top, uint32_t w, uint32_t h) {
    const int64_t r = (std::min)(int64_t(left) + int64_t(w), int64_t((std::numeric_limits<int32_t>::max)()));
    const int64_t b = (std::min)(int64_t(top) + int64_t(h), int64_t((std::numeric_limits<int32_t>::max)()));
    return {top, left, int32_t(b), int32_t(r)};
}

Error PsdRect::size(size_t& outW, size_t& outH) const {
    const int64_t w = width();
    const int64_t h = height();
    if (w < 0 || h < 0) return Error::make(ErrorKind::Invalid, "rectangle has negative size");
    if (w > int64_t(MAX_DIMENSION) || h > int64_t(MAX_DIMENSION)) {
        return Error::make(ErrorKind::LimitExceeded, "layer dimensions exceed 300000");
    }
    outW = size_t(w);
    outH = size_t(h);
    return Error::none();
}

Error PsdRect::read(Reader& r) {
    if (Error e = r.i32(top)) return e;
    if (Error e = r.i32(left)) return e;
    if (Error e = r.i32(bottom)) return e;
    return r.i32(right);
}

void PsdRect::write(std::vector<uint8_t>& out) const {
    putI32(out, top);
    putI32(out, left);
    putI32(out, bottom);
    putI32(out, right);
}

static size_t maskParameterBytes(uint8_t pf) {
    return size_t((pf & 1) != 0) + 8 * size_t((pf & 2) != 0) + size_t((pf & 4) != 0) + 8 * size_t((pf & 8) != 0);
}

LayerMask LayerMask::make(PsdRect r, uint8_t defColor, uint8_t f) {
    LayerMask m;
    m.rect = r;
    m.defaultColor = defColor;
    m.flags = uint8_t(f & ~FLAG_PARAMETERS);
    m.trailing = {0, 0};
    m.realFirst = true;
    return m;
}

// after PhotoCraft (crates/psd/src/layer.rs LayerMask::real_before_parameters)
bool LayerMask::realBeforeParameters(const uint8_t* d, size_t len) {
    auto fits = [&](size_t pfAt) {
        if (pfAt >= len) return false;
        const size_t pb = maskParameterBytes(d[pfAt]);
        return len >= pfAt + 1 + pb && len <= pfAt + 4 + pb;
    };
    if (fits(18)) return false;
    if (!fits(36)) return false;
    auto knownFlags = [](uint8_t pf) { return (pf & 0xF0) == 0; };
    auto realBgOk = [&](size_t at) { return at + 1 < len && (d[at + 1] == 0 || d[at + 1] == 255); };
    const bool photoshopPlausible = realBgOk(18) && (36 < len && knownFlags(d[36]));
    bool specPlausible = false;
    if (18 < len) {
        const uint8_t pf = d[18];
        const size_t realAt = 19 + maskParameterBytes(pf);
        specPlausible = knownFlags(pf) && len >= realAt + 18 && len <= realAt + 21 && realBgOk(realAt);
    }
    return photoshopPlausible || !specPlausible;
}

// after PhotoCraft (crates/psd/src/layer.rs LayerMask::parse)
Error LayerMask::parse(const uint8_t* d, size_t len, LayerMask& out) {
    Reader r(d, len);
    out = LayerMask{};
    if (Error e = out.rect.read(r)) return e;
    if (Error e = r.u8(out.defaultColor)) return e;
    if (Error e = r.u8(out.flags)) return e;
    auto readReal = [&](std::optional<RealMask>& dst) -> Error {
        if (r.remaining() >= 18) {
            RealMask rm;
            if (Error e = r.u8(rm.flags)) return e;
            if (Error e = r.u8(rm.background)) return e;
            if (Error e = rm.rect.read(r)) return e;
            dst = rm;
        }
        return Error::none();
    };
    const bool hasParams = (out.flags & FLAG_PARAMETERS) != 0;
    const bool rf = hasParams && realBeforeParameters(d, len);
    if (rf) {
        if (Error e = readReal(out.real)) return e;
    }
    if (hasParams) {
        MaskParameters mp;
        if (Error e = r.u8(mp.flags)) return e;
        if (mp.flags & 1) { uint8_t v = 0; if (Error e = r.u8(v)) return e; mp.userDensity = v; }
        if (mp.flags & 2) { double v = 0; if (Error e = r.f64(v)) return e; mp.userFeather = v; }
        if (mp.flags & 4) { uint8_t v = 0; if (Error e = r.u8(v)) return e; mp.vectorDensity = v; }
        if (mp.flags & 8) { double v = 0; if (Error e = r.f64(v)) return e; mp.vectorFeather = v; }
        out.parameters = mp;
    }
    if (!rf) {
        if (Error e = readReal(out.real)) return e;
    }
    out.realFirst = rf || !out.real.has_value() || !out.parameters.has_value();
    out.trailing.assign(r.peekRest(), r.peekRest() + r.remaining());
    return Error::none();
}

void LayerMask::write(std::vector<uint8_t>& out) const {
    rect.write(out);
    putU8(out, defaultColor);
    putU8(out, flags);
    auto writeReal = [&]() {
        if (real.has_value()) {
            putU8(out, real->flags);
            putU8(out, real->background);
            real->rect.write(out);
        }
    };
    if (realFirst) writeReal();
    if (parameters.has_value()) {
        putU8(out, parameters->flags);
        if (parameters->userDensity.has_value()) putU8(out, *parameters->userDensity);
        if (parameters->userFeather.has_value()) putF64(out, *parameters->userFeather);
        if (parameters->vectorDensity.has_value()) putU8(out, *parameters->vectorDensity);
        if (parameters->vectorFeather.has_value()) putF64(out, *parameters->vectorFeather);
    }
    if (!realFirst) writeReal();
    putBytes(out, trailing.data(), trailing.size());
}

BlendingRanges BlendingRanges::full(size_t channels) {
    BlendingRanges br;
    br.data.reserve((channels + 1) * 8);
    static const uint8_t kFull[8] = {0, 0, 255, 255, 0, 0, 255, 255};
    for (size_t i = 0; i <= channels; ++i) br.data.insert(br.data.end(), kFull, kFull + 8);
    return br;
}

std::vector<BlendRange> BlendingRanges::ranges() const {
    std::vector<BlendRange> out;
    const size_t n = data.size() / 8;
    out.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        const uint8_t* c = data.data() + i * 8;
        out.push_back({{c[0], c[1], c[2], c[3]}, {c[4], c[5], c[6], c[7]}});
    }
    return out;
}

// after PhotoCraft (crates/psd/src/rows.rs RowDecoder::rows)
Error RowDecoder::rows(size_t r0, size_t r1, std::vector<uint8_t>& out) const {
    if (r0 > r1 || r1 > height_) {
        return Error::make(ErrorKind::Invalid, "row range outside channel height");
    }
    size_t n = 0;
    if (mulOverflowSize(r1 - r0, rowBytes_, n)) {
        return Error::make(ErrorKind::LimitExceeded, "band size overflow");
    }
    if (uint64_t(n) > MAX_DECODED_BYTES) {
        return Error::make(ErrorKind::LimitExceeded, "decoded channel data exceeds MAX_DECODED_BYTES");
    }
    out.clear();
    if (!tryReserveExact(out, n)) {
        return Error::make(ErrorKind::OutOfMemory, "not enough memory for the decoded channel data");
    }
    switch (kind_) {
        case Kind::Empty:
            return Error::none();
        case Kind::Raw: {
            const size_t off = r0 * rowBytes_;
            if (off + n > rawLen_) return Error::eof(off, (off + n) - rawLen_);
            out.assign(rawBytes_ + off, rawBytes_ + off + n);
            return Error::none();
        }
        case Kind::Decoded: {
            const size_t off = r0 * rowBytes_;
            if (off + n > decoded_.size()) return Error::make(ErrorKind::Invalid, "decoded plane too short");
            out.assign(decoded_.data() + off, decoded_.data() + off + n);
            return Error::none();
        }
        case Kind::Rle: {
            if (r1 >= rleOffsets_.size()) return Error::make(ErrorKind::Invalid, "RLE row table too short");
            for (size_t r = r0; r < r1; ++r) {
                const uint64_t a = rleOffsets_[r];
                const uint64_t b = rleOffsets_[r + 1];
                if (b < a || b > uint64_t(rawLen_)) return Error::make(ErrorKind::Invalid, "RLE row outside buffer");
                if (Error e = packbitsDecodeInto(rawBytes_ + size_t(a), size_t(b - a), rowBytes_, out)) return e;
            }
            return Error::none();
        }
    }
    return Error::none();
}

// after PhotoCraft (crates/psd/src/layer.rs ChannelData::encode / decode, rows.rs row_decoder)
Error ChannelData::encode(int16_t id, Compression comp, const uint8_t* decoded, size_t len,
                          size_t width, size_t height, uint16_t depth, Version version, ChannelData& out) {
    PlaneLayout layout{1, width, height, depth, version};
    out.id = id;
    out.compression = comp;
    return encodePlanes(comp, decoded, len, layout, out.data);
}

Error ChannelData::decode(size_t width, size_t height, uint16_t depth, Version version, std::vector<uint8_t>& out) const {
    PlaneLayout layout{1, width, height, depth, version};
    if (compression.has_value()) {
        return decodePlanes(*compression, data.data(), data.size(), layout, out);
    }
    size_t dl = 0;
    if (Error e = layout.decodedLen(dl)) return e;
    if (dl == 0) { out.clear(); return Error::none(); }
    return Error::make(ErrorKind::Invalid, "channel has no data");
}

Error ChannelData::rowDecoder(size_t width, size_t height, uint16_t depth, Version version, RowDecoder& out) const {
    PlaneLayout layout{1, width, height, depth, version};
    size_t total = 0;
    if (Error e = layout.decodedLen(total)) return e;
    out = RowDecoder{};
    out.rowBytes_ = layout.rowBytes();
    out.height_ = height;
    out.rawBytes_ = data.data();
    out.rawLen_ = data.size();

    if (!compression.has_value()) {
        if (total == 0) { out.kind_ = RowDecoder::Kind::Empty; return Error::none(); }
        return Error::make(ErrorKind::Invalid, "channel has no data");
    }
    if (*compression == Compression::Raw) {
        if (data.size() < total) return Error::eof(data.size(), total - data.size());
        out.kind_ = RowDecoder::Kind::Raw;
        return Error::none();
    }
    if (*compression == Compression::Rle) {
        const uint64_t sz = isPsb(version) ? 4 : 2;
        const uint64_t tableLen = satMulU64(uint64_t(height), sz);
        if (tableLen > uint64_t(data.size())) return Error::eof(0, size_t(tableLen - uint64_t(data.size())));
        out.rleOffsets_.clear();
        out.rleOffsets_.reserve(height + 1);
        uint64_t at = tableLen;
        out.rleOffsets_.push_back(at);
        for (size_t r = 0; r < height; ++r) {
            const uint8_t* p = data.data() + r * size_t(sz);
            const uint64_t n = isPsb(version) ? uint64_t(readBe32(p)) : uint64_t(readBe16(p));
            at = satAddU64(at, n);
            out.rleOffsets_.push_back(at);
        }
        const uint64_t dataLen = uint64_t(data.size()) - tableLen;
        if (uint64_t(total) > satMulU64(dataLen, 64u)) {
            return Error::make(ErrorKind::Decompress, "RLE data too short for declared size");
        }
        if (at > uint64_t(data.size())) return Error::eof(data.size(), size_t(at - uint64_t(data.size())));
        out.kind_ = RowDecoder::Kind::Rle;
        return Error::none();
    }
    out.kind_ = RowDecoder::Kind::Decoded;
    return decodePlanes(*compression, data.data(), data.size(), layout, out.decoded_);
}

std::string LayerRecord::displayName() const {
    for (const auto& b : blocks) {
        if (b.isKey("luni")) {
            if (auto s = b.parseUnicodeName()) return *s;
        }
    }
    return decodeLegacyName(name);
}

const TaggedBlock* LayerRecord::block(const char key[4]) const {
    for (const auto& b : blocks) if (b.isKey(key)) return &b;
    return nullptr;
}

TaggedBlock* LayerRecord::blockMut(const char key[4]) {
    for (auto& b : blocks) if (b.isKey(key)) return &b;
    return nullptr;
}

std::optional<SectionDivider> LayerRecord::sectionDivider() const {
    if (const auto* b = block("lsct")) if (auto s = b->parseSectionDivider()) return s;
    if (const auto* b = block("lsdk")) if (auto s = b->parseSectionDivider()) return s;
    return std::nullopt;
}

uint32_t LayerRecord::sectionType() const {
    auto sd = sectionDivider();
    return sd.has_value() ? sd->rawKind : 0u;
}

std::optional<uint32_t> LayerRecord::layerId() const {
    const auto* b = block("lyid");
    return b ? b->parseLayerId() : std::nullopt;
}

uint8_t LayerRecord::fillOpacity() const {
    const auto* b = block("iOpa");
    if (b) if (auto v = b->parseFillOpacity()) return *v;
    return 255;
}

const ChannelData* LayerRecord::channel(int16_t id) const {
    for (const auto& c : channels) if (c.id == id) return &c;
    return nullptr;
}

PsdRect LayerRecord::channelRect(int16_t id) const {
    if (mask.kind == MaskData::Parsed) {
        if (id == CHANNEL_USER_MASK) return mask.mask.rect;
        if (id == CHANNEL_REAL_USER_MASK) return mask.mask.real.has_value() ? mask.mask.real->rect : mask.mask.rect;
    }
    return rect;
}

Error LayerRecord::decodeChannel(int16_t id, uint16_t depth, Version version, std::vector<uint8_t>& out) const {
    const ChannelData* ch = channel(id);
    if (!ch) return Error::make(ErrorKind::Invalid, "layer has no channel with requested id");
    size_t w = 0, h = 0;
    if (Error e = channelRect(id).size(w, h)) return e;
    return ch->decode(w, h, depth, version, out);
}

static Error readLayerRecord(Reader& r, Version version, LayerRecord& rec, std::vector<uint64_t>& lens) {
    rec = LayerRecord{};
    lens.clear();
    if (Error e = rec.rect.read(r)) return e;
    uint16_t nch = 0;
    if (Error e = r.u16(nch)) return e;
    if (nch > MAX_LAYER_CHANNELS) return Error::make(ErrorKind::LimitExceeded, "too many channels in layer");
    rec.channels.reserve(nch);
    lens.reserve(nch);
    for (uint16_t i = 0; i < nch; ++i) {
        int16_t id = 0;
        uint64_t len = 0;
        if (Error e = r.i16(id)) return e;
        if (Error e = r.lenField(isPsb(version), len)) return e;
        ChannelData cd;
        cd.id = id;
        rec.channels.push_back(std::move(cd));
        lens.push_back(len);
    }
    std::array<uint8_t, 4> sig, bkey;
    if (Error e = r.arr4(sig)) return e;
    if (sig != std::array<uint8_t, 4>{'8','B','I','M'}) {
        return Error::make(ErrorKind::InvalidSignature, "expected 8BIM layer blend mode signature");
    }
    if (Error e = r.arr4(bkey)) return e;
    rec.blendMode = PsdBlendMode::fromKey(bkey);
    if (Error e = r.u8(rec.opacity)) return e;
    if (Error e = r.u8(rec.clipping)) return e;
    if (Error e = r.u8(rec.flags.raw)) return e;
    if (Error e = r.u8(rec.filler)) return e;
    uint32_t extraLen = 0;
    if (Error e = r.u32(extraLen)) return e;
    Reader x(nullptr, 0);
    if (Error e = r.sub(extraLen, x)) return e;

    uint32_t maskLen = 0;
    if (Error e = x.u32(maskLen)) return e;
    const uint8_t* maskPtr = nullptr;
    size_t maskSz = 0;
    if (Error e = x.bytesU64(maskLen, maskPtr, maskSz)) return e;
    if (maskSz == 0) {
        rec.mask.kind = MaskData::None;
    } else {
        LayerMask lm;
        if (!LayerMask::parse(maskPtr, maskSz, lm)) {
            rec.mask.kind = MaskData::Parsed;
            rec.mask.mask = std::move(lm);
        } else {
            rec.mask.kind = MaskData::Raw;
            rec.mask.raw.assign(maskPtr, maskPtr + maskSz);
        }
    }

    uint32_t brLen = 0;
    if (Error e = x.u32(brLen)) return e;
    const uint8_t* brPtr = nullptr;
    size_t brSz = 0;
    if (Error e = x.bytesU64(brLen, brPtr, brSz)) return e;
    rec.blendingRanges.data.assign(brPtr, brPtr + brSz);

    if (Error e = readPascal(x, 4, rec.name)) return e;
    return readBlocks(x, version, 2, rec.blocks, rec.extraTrailing);
}

static Error writeLayerRecord(const LayerRecord& rec, std::vector<uint8_t>& out, Version version) {
    rec.rect.write(out);
    if (rec.channels.size() > 65535) return Error::make(ErrorKind::LimitExceeded, "too many channels");
    putU16(out, uint16_t(rec.channels.size()));
    for (const auto& c : rec.channels) {
        putI16(out, c.id);
        if (Error e = putLen(out, c.storedLen(), isPsb(version))) return e;
    }
    putTag(out, "8BIM");
    auto bk = rec.blendMode.key();
    putBytes(out, bk.data(), 4);
    putU8(out, rec.opacity);
    putU8(out, rec.clipping);
    putU8(out, rec.flags.raw);
    putU8(out, rec.filler);
    const size_t at = beginLen(out, false);
    const size_t mAt = beginLen(out, false);
    if (rec.mask.kind == MaskData::Parsed) rec.mask.mask.write(out);
    else if (rec.mask.kind == MaskData::Raw) putBytes(out, rec.mask.raw.data(), rec.mask.raw.size());
    if (Error e = endLen(out, mAt, false)) return e;
    if (Error e = putLen(out, rec.blendingRanges.data.size(), false)) return e;
    putBytes(out, rec.blendingRanges.data.data(), rec.blendingRanges.data.size());
    writePascal(out, rec.name, 4);
    if (Error e = writeBlocks(out, rec.blocks, version, 2)) return e;
    putBytes(out, rec.extraTrailing.data(), rec.extraTrailing.size());
    return endLen(out, at, false);
}

// after PhotoCraft (crates/psd/src/layer.rs LayerInfo::read_body)
Error LayerInfo::readBody(const uint8_t* data, size_t len, Version v, LayerInfo& out) {
    out = LayerInfo{};
    Reader r(data, len);
    int16_t count = 0;
    if (Error e = r.i16(count)) return e;
    out.mergedAlpha = (count < 0);
    const uint16_t n = uint16_t(count < 0 ? -int(count) : int(count));
    if (Error e = r.checkCount(n, 34)) return e;
    out.layers.reserve(n);
    std::vector<std::vector<uint64_t>> allLens;
    allLens.reserve(n);
    for (uint16_t i = 0; i < n; ++i) {
        LayerRecord rec;
        std::vector<uint64_t> lens;
        if (Error e = readLayerRecord(r, v, rec, lens)) return e;
        out.layers.push_back(std::move(rec));
        allLens.push_back(std::move(lens));
    }
    for (size_t i = 0; i < out.layers.size(); ++i) {
        auto& rec = out.layers[i];
        const auto& lens = allLens[i];
        for (size_t c = 0; c < rec.channels.size(); ++c) {
            const uint64_t clen = lens[c];
            if (clen == 0) continue;
            if (clen == 1) return Error::make(ErrorKind::Invalid, "channel data length 1");
            uint16_t comp = 0;
            if (Error e = r.u16(comp)) return e;
            const uint8_t* p = nullptr;
            size_t sz = 0;
            if (Error e = r.bytesU64(clen - 2, p, sz)) return e;
            rec.channels[c].compression = Compression(comp);
            rec.channels[c].data.assign(p, p + sz);
        }
    }
    const size_t bodyLen = r.pos();
    const size_t restLen = r.remaining();
    const uint8_t* restPtr = r.peekRest();
    bool isDefaultPad = (restLen == (bodyLen % 2));
    for (size_t k = 0; isDefaultPad && k < restLen; ++k) if (restPtr[k] != 0) isDefaultPad = false;
    if (!isDefaultPad) out.padding = std::vector<uint8_t>(restPtr, restPtr + restLen);
    return Error::none();
}

Error LayerInfo::writeBody(std::vector<uint8_t>& out, Version v) const {
    if (layers.size() > 32767) return Error::make(ErrorKind::LimitExceeded, "more than 32767 layers");
    const size_t start = out.size();
    const int16_t n = int16_t(layers.size());
    putI16(out, mergedAlpha ? int16_t(-n) : n);
    for (const auto& l : layers) {
        if (Error e = writeLayerRecord(l, out, v)) return e;
    }
    for (const auto& l : layers) {
        for (const auto& c : l.channels) {
            if (c.compression.has_value()) {
                putU16(out, c.compression->raw);
                putBytes(out, c.data.data(), c.data.size());
            }
        }
    }
    if (padding.has_value()) {
        putBytes(out, padding->data(), padding->size());
    } else if (((out.size() - start) & 1u) != 0) {
        putU8(out, 0);
    }
    return Error::none();
}

Error LayerInfo::padTo(Version v, uint64_t align) {
    std::vector<uint8_t> tmp;
    LayerInfo copy = *this;
    copy.padding = std::vector<uint8_t>{};
    if (Error e = copy.writeBody(tmp, v)) return e;
    const uint64_t a = (std::max)(align, uint64_t(1));
    const size_t pad = size_t((a - (tmp.size() % a)) % a);
    padding = std::vector<uint8_t>(pad, 0);
    return Error::none();
}

// ---- ImageData & GlobalLayerMask (after PhotoCraft crates/psd/src/image_data.rs, file.rs) ----

PlaneLayout ImageData::layout(const Header& h) {
    return {size_t(h.channels), size_t(h.width), size_t(h.height), h.depth, h.version};
}

Error ImageData::encode(Compression comp, const uint8_t* decoded, size_t len, const Header& h, ImageData& out) {
    out.compression = comp;
    return encodePlanes(comp, decoded, len, layout(h), out.data);
}

Error ImageData::decode(const Header& h, std::vector<uint8_t>& out) const {
    return decodePlanes(compression, data.data(), data.size(), layout(h), out);
}

Error ImageData::read(Reader& r, const Header& h) {
    uint16_t comp = 0;
    if (Error e = r.u16(comp)) return e;
    compression = Compression(comp);
    const size_t rem = r.remaining();
    const uint8_t* rest = r.peekRest();
    if (Error e = validatePlanes(compression, rest, rem, layout(h))) return e;
    data.assign(rest, rest + rem);
    return r.skip(rem);
}

GlobalLayerMask GlobalLayerMask::photoshopDefault() {
    return {{0, 0, 0xFF, 0xFF, 0, 0, 0, 0, 0, 0, 0, 50, 128, 0}};
}

// ---- Pixels & Colour Helpers (after PhotoCraft crates/psd/src/pixels.rs, crates/codecs/src/lab.rs, crates/io/src/pixels.rs) ----

// after PhotoCraft (crates/psd/src/pixels.rs unpack_bits_with)
static Error unpackBitsWith(const uint8_t* bytes, size_t len, size_t width, size_t height, uint8_t v0, uint8_t v1, std::vector<uint8_t>& out) {
    size_t total = 0;
    if (mulOverflowSize(width, height, total)) {
        return Error::make(ErrorKind::LimitExceeded, "plane size overflow");
    }
    if (uint64_t(total) > MAX_DECODED_BYTES) {
        return Error::make(ErrorKind::LimitExceeded, "plane size exceeds MAX_DECODED_BYTES");
    }
    const size_t rb = (width + 7) / 8;
    out.clear();
    if (!tryReserveExact(out, total)) return Error::make(ErrorKind::OutOfMemory, "not enough memory for the converted plane");
    for (size_t y = 0; y < height; ++y) {
        const size_t rowOff = y * rb;
        for (size_t x = 0; x < width; ++x) {
            const size_t idx = rowOff + (x >> 3);
            const uint8_t b = (idx < len) ? bytes[idx] : 0;
            const uint8_t bit = uint8_t((b >> (7 - (x & 7))) & 1u);
            out.push_back(bit ? v1 : v0);
        }
    }
    return Error::none();
}

Error unpackBits(const uint8_t* bytes, size_t len, size_t width, size_t height, std::vector<uint8_t>& out) {
    return unpackBitsWith(bytes, len, width, height, 0, 1, out);
}

// after PhotoCraft (crates/psd/src/pixels.rs plane_to_u8)
Error planeToU8(const uint8_t* bytes, size_t len, uint16_t depth, size_t width, size_t height, std::vector<uint8_t>& out) {
    if (depth == 1) return unpackBitsWith(bytes, len, width, height, 255, 0, out);
    if (depth == 8) {
        out.clear();
        if (!tryReserveExact(out, len)) return Error::make(ErrorKind::OutOfMemory, "not enough memory for the converted plane");
        out.assign(bytes, bytes + len);
        return Error::none();
    }
    if (depth == 16) {
        const size_t n = len / 2;
        out.clear();
        if (!tryReserveExact(out, n)) return Error::make(ErrorKind::OutOfMemory, "not enough memory for the converted plane");
        for (size_t i = 0; i < n; ++i) {
            const uint32_t v = readBe16(bytes + 2 * i);
            out.push_back(uint8_t((v * 255u + 32767u) / 65535u));
        }
        return Error::none();
    }
    if (depth == 32) {
        const size_t n = len / 4;
        out.clear();
        if (!tryReserveExact(out, n)) return Error::make(ErrorKind::OutOfMemory, "not enough memory for the converted plane");
        for (size_t i = 0; i < n; ++i) {
            const uint32_t bits = readBe32(bytes + 4 * i);
            float v = 0.0f;
            std::memcpy(&v, &bits, 4);
            if (std::isnan(v)) out.push_back(0);
            else out.push_back(uint8_t(std::round(std::clamp(v, 0.0f, 1.0f) * 255.0f)));
        }
        return Error::none();
    }
    return Error::make(ErrorKind::Unsupported, "unsupported bit depth");
}

// after PhotoCraft (crates/psd/src/pixels.rs unmatte_u8)
uint8_t unmatteU8(uint8_t c, uint8_t a) {
    if (a == 0) return c;
    const uint32_t ca = uint32_t(c) + uint32_t(a);
    const uint32_t sub = ca > 255u ? (ca - 255u) : 0u;
    const uint32_t straight = (sub * 255u + uint32_t(a) / 2u) / uint32_t(a);
    return uint8_t((std::min)(straight, 255u));
}

// after PhotoCraft (crates/io/src/pixels.rs matte / unmatte)
float matteF(float c, float a, float white) {
    return c * a + white * (1.0f - a);
}
float unmatteF(float m, float a, float white) {
    return a <= 0.0f ? white : (m - white * (1.0f - a)) / a;
}

// after PhotoCraft (crates/codecs/src/lab.rs lab_to_srgb / srgb_to_lab)
std::array<float, 3> labToSrgb(const std::array<float, 3>& n) {
    static constexpr float kD50[3] = {0.96422f, 1.0f, 0.82521f};
    static constexpr float kXyzToSrgb[3][3] = {
        { 3.133856f, -1.616867f, -0.490615f},
        {-0.978768f,  1.916142f,  0.033454f},
        { 0.071945f, -0.228991f,  1.405243f},
    };
    const float L = n[0] * 100.0f;
    const float a = n[1] * 255.0f - 128.0f;
    const float b = n[2] * 255.0f - 128.0f;
    const float fy = (L + 16.0f) / 116.0f;
    const float fx = fy + a / 500.0f;
    const float fz = fy - b / 200.0f;
    auto finv = [](float t) {
        constexpr float k = 6.0f / 29.0f;
        return t > k ? (t * t * t) : (3.0f * k * k * (t - 4.0f / 29.0f));
    };
    const float xyz[3] = {finv(fx) * kD50[0], finv(fy) * kD50[1], finv(fz) * kD50[2]};
    auto toEncoded = [](float v) {
        v = std::clamp(v, 0.0f, 1.0f);
        return v <= 0.0031308f ? (v * 12.92f) : (1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f);
    };
    std::array<float, 3> out;
    for (int i = 0; i < 3; ++i) {
        const float lin = kXyzToSrgb[i][0] * xyz[0] + kXyzToSrgb[i][1] * xyz[1] + kXyzToSrgb[i][2] * xyz[2];
        out[i] = toEncoded(lin);
    }
    return out;
}

std::array<float, 3> srgbToLab(const std::array<float, 3>& rgb) {
    static constexpr float kD50[3] = {0.96422f, 1.0f, 0.82521f};
    static constexpr float kSrgbToXyz[3][3] = {
        {0.436074f, 0.385064f, 0.143080f},
        {0.222504f, 0.716878f, 0.060618f},
        {0.013932f, 0.097104f, 0.714173f},
    };
    auto toLin = [](float v) {
        v = std::clamp(v, 0.0f, 1.0f);
        return v <= 0.04045f ? (v / 12.92f) : std::pow((v + 0.055f) / 1.055f, 2.4f);
    };
    const float lin[3] = {toLin(rgb[0]), toLin(rgb[1]), toLin(rgb[2])};
    const float xyz[3] = {
        kSrgbToXyz[0][0] * lin[0] + kSrgbToXyz[0][1] * lin[1] + kSrgbToXyz[0][2] * lin[2],
        kSrgbToXyz[1][0] * lin[0] + kSrgbToXyz[1][1] * lin[1] + kSrgbToXyz[1][2] * lin[2],
        kSrgbToXyz[2][0] * lin[0] + kSrgbToXyz[2][1] * lin[1] + kSrgbToXyz[2][2] * lin[2],
    };
    auto f = [](float t) {
        constexpr float k = 6.0f / 29.0f;
        return t > (k * k * k) ? std::cbrt(t) : (t / (3.0f * k * k) + 4.0f / 29.0f);
    };
    const float fx = f(xyz[0] / kD50[0]);
    const float fy = f(xyz[1] / kD50[1]);
    const float fz = f(xyz[2] / kD50[2]);
    const float L = 116.0f * fy - 16.0f;
    const float a = 500.0f * (fx - fy);
    const float b = 200.0f * (fy - fz);
    return {
        std::clamp(L / 100.0f, 0.0f, 1.0f),
        std::clamp((a + 128.0f) / 255.0f, 0.0f, 1.0f),
        std::clamp((b + 128.0f) / 255.0f, 0.0f, 1.0f),
    };
}

// after PhotoCraft (crates/io/src/pixels.rs lab16_chroma)
uint16_t lab16ChromaToDoc(uint16_t psdVal) {
    const double w = std::round(double(psdVal) * (65535.0 / 65280.0));
    return uint16_t((std::min)(w, 65535.0));
}

uint16_t lab16ChromaToPsd(uint16_t docVal) {
    const double w = std::round(double(docVal) * (65280.0 / 65535.0));
    return uint16_t((std::min)(w, 65535.0));
}

// ---- PsdFile & LayerNode (after PhotoCraft crates/psd/src/file.rs, tree.rs, pixels.rs) ----

size_t LayerNode::count() const {
    size_t n = 1;
    for (const auto& c : children) n += c.count();
    return n;
}

const std::vector<LayerRecord>& PsdFile::layers() const {
    static const std::vector<LayerRecord> kEmpty;
    return layerInfo.has_value() ? layerInfo->layers : kEmpty;
}

std::vector<LayerRecord>& PsdFile::layersMut() {
    if (!layerInfo.has_value()) layerInfo = LayerInfo{};
    return layerInfo->layers;
}

const ImageResource* PsdFile::resource(uint16_t id) const {
    for (const auto& r : resources) if (r.id == id) return &r;
    return nullptr;
}

const TaggedBlock* PsdFile::globalBlock(const char key[4]) const {
    for (const auto& b : globalBlocks) if (b.isKey(key)) return &b;
    return nullptr;
}

std::optional<ResolutionInfo> PsdFile::resolution() const {
    const auto* r = resource(ResId::RESOLUTION_INFO);
    if (!r) return std::nullopt;
    ResolutionInfo ri;
    if (ResolutionInfo::fromBytes(r->data.data(), r->data.size(), ri)) return std::nullopt;
    return ri;
}

std::optional<bool> PsdFile::hasRealMergedData() const {
    const auto* r = resource(ResId::VERSION_INFO);
    if (!r) return std::nullopt;
    VersionInfo vi;
    if (VersionInfo::fromBytes(r->data.data(), r->data.size(), vi)) return std::nullopt;
    return vi.hasRealMergedData;
}

// after PhotoCraft (crates/psd/src/file.rs PsdFile::alpha_channel_names)
std::vector<std::string> PsdFile::alphaChannelNames() const {
    std::vector<std::string> names;
    if (const auto* r = resource(ResId::ALPHA_NAMES_UNICODE)) {
        size_t at = 0;
        while (at + 4 <= r->data.size()) {
            const uint32_t len = readBe32(r->data.data() + at);
            at += 4;
            size_t byteLen = 0, end = 0;
            if (mulOverflowSize(size_t(len), 2, byteLen) || addOverflowSize(at, byteLen, end) || end > r->data.size()) break;
            std::vector<uint16_t> units(len);
            for (uint32_t i = 0; i < len; ++i) units[i] = readBe16(r->data.data() + at + i * 2);
            names.push_back(utf16ToUtf8(units, true));
            at = end;
        }
    } else if (const auto* r = resource(ResId::ALPHA_NAMES_PASCAL)) {
        size_t at = 0;
        while (at < r->data.size()) {
            const size_t len = r->data[at];
            if (at + 1 + len > r->data.size()) break;
            names.push_back(decodeMacRoman(r->data.data() + at + 1, len));
            at += 1 + len;
        }
    }
    return names;
}

// after PhotoCraft (crates/psd/src/file.rs PsdFile::merged_has_alpha)
bool PsdFile::mergedHasAlpha() const {
    auto cc = header.colorMode.colorChannels();
    if (!cc.has_value() || header.channels <= *cc) return false;
    bool marked = false;
    for (const auto& b : globalBlocks) if (b.isMergedTransparencyMarker()) { marked = true; break; }
    const uint16_t extra = uint16_t(header.channels - *cc);
    if (layerInfo.has_value()) {
        if (layerInfo->mergedAlpha || marked) return true;
        if (layerInfoPlacement.isGlobalBlock) {
            auto names = alphaChannelNames();
            return names.size() == size_t(extra) && !names.empty() && names[0] == "Transparency";
        }
        return false;
    }
    auto names = alphaChannelNames();
    return marked || names.size() != size_t(extra) || (!names.empty() && names[0] == "Transparency");
}

Error PsdFile::decodeMerged(std::vector<uint8_t>& out) const {
    return imageData.decode(header, out);
}

// after PhotoCraft (crates/psd/src/tree.rs PsdFile::layer_tree_max_depth)
std::vector<LayerNode> PsdFile::layerTree() const {
    return layerTreeMaxDepth((std::numeric_limits<size_t>::max)());
}

std::vector<LayerNode> PsdFile::layerTreeMaxDepth(size_t maxDepth) const {
    const auto& recs = layers();
    std::vector<bool> closed(recs.size(), false);
    std::vector<size_t> open;
    for (size_t i = 0; i < recs.size(); ++i) {
        const uint32_t st = recs[i].sectionType();
        if (st == 3) {
            open.push_back(i);
        } else if (st == 1 || st == 2) {
            if (!open.empty()) {
                closed[open.back()] = true;
                open.pop_back();
            }
        }
    }

    struct Frame {
        std::optional<size_t> divider;
        std::vector<LayerNode> children;
    };
    std::vector<Frame> stack;
    stack.push_back(Frame{});
    auto pushNode = [&](LayerNode&& node) {
        const bool within = (maxDepth == (std::numeric_limits<size_t>::max)()) || (stack.size() <= maxDepth + 1);
        if (within && !stack.empty()) stack.back().children.push_back(std::move(node));
    };

    for (size_t i = 0; i < recs.size(); ++i) {
        const uint32_t st = recs[i].sectionType();
        if (st == 3) {
            if (closed[i]) {
                Frame f;
                f.divider = i;
                stack.push_back(std::move(f));
            }
        } else if (st == 1 || st == 2) {
            LayerNode grp;
            grp.isGroup = true;
            grp.index = i;
            if (stack.size() > 1) {
                grp.divider = stack.back().divider;
                grp.children = std::move(stack.back().children);
                stack.pop_back();
            }
            pushNode(std::move(grp));
        } else {
            LayerNode leaf;
            leaf.isGroup = false;
            leaf.index = i;
            pushNode(std::move(leaf));
        }
    }
    while (stack.size() > 1) {
        auto children = std::move(stack.back().children);
        stack.pop_back();
        for (auto& c : children) stack.back().children.push_back(std::move(c));
    }
    return std::move(stack.front().children);
}

// after PhotoCraft (crates/io/src/psd_import.rs group_depth)
size_t PsdFile::groupDepth() const {
    size_t open = 0, best = 0;
    for (const auto& rec : layers()) {
        const uint32_t st = rec.sectionType();
        if (st == 3) {
            ++open;
            if (open > best) best = open;
        } else if (st == 1 || st == 2) {
            if (open > 0) --open;
        }
    }
    return best;
}

// after PhotoCraft (crates/psd/src/file.rs PsdFile::from_bytes_and_merged_preflight)
static Error parseFileInternal(const uint8_t* data, size_t len, PsdFile& out, bool allowMergedRecover, bool& mergedDamaged, std::string& mergedErr) {
    out = PsdFile{};
    mergedDamaged = false;
    mergedErr.clear();

    Reader r(data, len);
    if (Error e = readHeader(r, out.header)) return e;
    const bool psb = isPsb(out.header.version);

    uint32_t cmdLen = 0;
    if (Error e = r.u32(cmdLen)) return e;
    const uint8_t* cmdPtr = nullptr;
    size_t cmdSz = 0;
    if (Error e = r.bytesU64(cmdLen, cmdPtr, cmdSz)) return e;
    out.colorModeData.assign(cmdPtr, cmdPtr + cmdSz);

    if (Error e = readResourceSection(r, out.resources)) return e;

    uint64_t lmLen = 0;
    if (Error e = r.lenField(psb, lmLen)) return e;
    Reader s(nullptr, 0);
    if (Error e = r.sub(lmLen, s)) return e;
    if (!s.empty()) {
        uint64_t liLen = 0;
        if (Error e = s.lenField(psb, liLen)) return e;
        if (liLen > 0) {
            const uint8_t* liPtr = nullptr;
            size_t liSz = 0;
            if (Error e = s.bytesU64(liLen, liPtr, liSz)) return e;
            LayerInfo li;
            if (Error e = LayerInfo::readBody(liPtr, liSz, out.header.version, li)) return e;
            out.layerInfo = std::move(li);
        }
        if (s.remaining() >= 4) {
            uint32_t gmLen = 0;
            if (Error e = s.u32(gmLen)) return e;
            const uint8_t* gmPtr = nullptr;
            size_t gmSz = 0;
            if (Error e = s.bytesU64(gmLen, gmPtr, gmSz)) return e;
            out.globalLayerMask = GlobalLayerMask{std::vector<uint8_t>(gmPtr, gmPtr + gmSz)};

            const char* targetKey = (out.header.depth == 16) ? "Lr16" : ((out.header.depth == 32) ? "Lr32" : nullptr);
            bool candidateSeen = targetKey ? false : (out.layerInfo.has_value() && !out.layerInfo->layers.empty());

            if (Error e = readBlocksWith(s, out.header.version, 4, out.globalBlocks, out.layerMaskTrailing,
                [&](size_t index, const std::array<uint8_t, 4>& sig, const std::array<uint8_t, 4>& key,
                    const uint8_t* payload, size_t payloadLen, const std::optional<std::vector<uint8_t>>& pad) -> bool {
                    auto keyEq = [&](const char k[4]) {
                        return key[0] == uint8_t(k[0]) && key[1] == uint8_t(k[1]) && key[2] == uint8_t(k[2]) && key[3] == uint8_t(k[3]);
                    };
                    const bool isCand = targetKey ? keyEq(targetKey) : (keyEq("Layr") || keyEq("Lr16") || keyEq("Lr32"));
                    if (candidateSeen || !isCand) return false;
                    candidateSeen = true;
                    LayerInfo li;
                    if (LayerInfo::readBody(payload, payloadLen, out.header.version, li)) {
                        if (targetKey) out.layerInfo.reset();
                        return false;
                    }
                    out.layerInfo = std::move(li);
                    out.layerInfoPlacement.isGlobalBlock = true;
                    out.layerInfoPlacement.index = index;
                    out.layerInfoPlacement.signature = sig;
                    out.layerInfoPlacement.key = key;
                    out.layerInfoPlacement.padding = pad;
                    return true;
                })) return e;
        } else {
            out.layerMaskTrailing.assign(s.peekRest(), s.peekRest() + s.remaining());
        }
    }

    Reader savedR = r;
    if (Error e = out.imageData.read(r, out.header)) {
        const bool canRecover = allowMergedRecover &&
                                e.kind != ErrorKind::LimitExceeded && e.kind != ErrorKind::OutOfMemory &&
                                !out.layers().empty() &&
                                (out.header.colorMode == ColorMode::Rgb || out.header.colorMode == ColorMode::Grayscale ||
                                 out.header.colorMode == ColorMode::Cmyk || out.header.colorMode == ColorMode::Lab) &&
                                out.header.depth != 1;
        if (!canRecover) return e;
        uint16_t comp = 0;
        if (Error ce = savedR.u16(comp)) return ce;
        out.imageData.compression = Compression(comp);
        out.imageData.data.assign(savedR.peekRest(), savedR.peekRest() + savedR.remaining());
        mergedDamaged = true;
        mergedErr = e.message;
    }
    return Error::none();
}

Error PsdFile::fromBytes(const uint8_t* data, size_t len, PsdFile& out) {
    bool dmg = false;
    std::string msg;
    return parseFileInternal(data, len, out, false, dmg, msg);
}

Error PsdFile::fromBytesRecovering(const uint8_t* data, size_t len, PsdFile& out, bool& mergedDamaged, std::string& mergedErr) {
    return parseFileInternal(data, len, out, true, mergedDamaged, mergedErr);
}

// after PhotoCraft (crates/psd/src/file.rs PsdFile::write_staging)
Error PsdFile::toBytes(std::vector<uint8_t>& out) const {
    out.clear();
    const Version v = header.version;
    const bool psb = isPsb(v);
    writeHeader(header, out);
    if (Error e = putLen(out, colorModeData.size(), false)) return e;
    putBytes(out, colorModeData.data(), colorModeData.size());
    if (Error e = writeResourceSection(out, resources)) return e;

    const bool inBlock = layerInfoPlacement.isGlobalBlock;
    const bool sectionEmpty = !layerInfo.has_value() && !globalLayerMask.has_value() &&
                              globalBlocks.empty() && layerMaskTrailing.empty();
    const size_t lmAt = beginLen(out, psb);
    if (!sectionEmpty) {
        const size_t liAt = beginLen(out, psb);
        if (layerInfo.has_value() && !inBlock) {
            if (Error e = layerInfo->writeBody(out, v)) return e;
        }
        if (Error e = endLen(out, liAt, psb)) return e;
        const bool needMaskField = globalLayerMask.has_value() || !globalBlocks.empty() || (inBlock && layerInfo.has_value());
        if (needMaskField) {
            const size_t gmSize = globalLayerMask.has_value() ? globalLayerMask->data.size() : 0;
            if (Error e = putLen(out, gmSize, false)) return e;
            if (globalLayerMask.has_value()) putBytes(out, globalLayerMask->data.data(), gmSize);
        }
        if (layerInfo.has_value() && inBlock) {
            const size_t split = (std::min)(layerInfoPlacement.index, globalBlocks.size());
            for (size_t i = 0; i < split; ++i) {
                if (Error e = globalBlocks[i].write(out, v, 4)) return e;
            }
            putBytes(out, layerInfoPlacement.signature.data(), 4);
            putBytes(out, layerInfoPlacement.key.data(), 4);
            const bool longKey = usesLongLength(v, layerInfoPlacement.key);
            const size_t blkAt = beginLen(out, longKey);
            const size_t bodyStart = out.size();
            if (Error e = layerInfo->writeBody(out, v)) return e;
            const size_t bodyLen = out.size() - bodyStart;
            if (Error e = endLen(out, blkAt, longKey)) return e;
            if (layerInfoPlacement.padding.has_value()) {
                putBytes(out, layerInfoPlacement.padding->data(), layerInfoPlacement.padding->size());
            } else {
                out.insert(out.end(), (4 - (bodyLen % 4)) % 4, 0);
            }
            for (size_t i = split; i < globalBlocks.size(); ++i) {
                if (Error e = globalBlocks[i].write(out, v, 4)) return e;
            }
        } else {
            if (Error e = writeBlocks(out, globalBlocks, v, 4)) return e;
        }
        putBytes(out, layerMaskTrailing.data(), layerMaskTrailing.size());
    }
    if (Error e = endLen(out, lmAt, psb)) return e;

    putU16(out, imageData.compression.raw);
    putBytes(out, imageData.data.data(), imageData.data.size());
    return Error::none();
}

Error PsdFile::validate() const {
    if (Error e = header.validate()) return e;
    if (header.version == Version::Psd && (header.width > 30000 || header.height > 30000)) {
        return Error::make(ErrorKind::LimitExceeded, "PSD dimensions exceed 30000; use PSB");
    }
    if (header.colorMode == ColorMode::Indexed && colorModeData.size() != 768) {
        return Error::make(ErrorKind::Invalid, "indexed color mode requires a 768-byte palette");
    }
    return Error::none();
}

// ---- RGBA8 extraction helpers (after PhotoCraft crates/psd/src/pixels.rs) ----

static Error rgbaColorChannelCount(ColorModeValue cm, size_t& out) {
    switch (cm.raw) {
        case 3: case 9: out = 3; return Error::none(); // Rgb, Lab
        case 4: out = 4; return Error::none();         // Cmyk
        case 0: case 1: case 2: case 8: out = 1; return Error::none(); // Bitmap, Grayscale, Indexed, Duotone
        default: return Error::make(ErrorKind::Unsupported, "rgba8 unsupported for color mode");
    }
}

static Error interleaveRgba8(ColorModeValue mode, const std::vector<const uint8_t*>& color,
                             const uint8_t* alpha, const std::vector<uint8_t>& palette,
                             size_t n, uint16_t labDepth, std::vector<uint8_t>& out) {
    size_t cc = 0;
    if (Error e = rgbaColorChannelCount(mode, cc)) return e;
    if (color.size() != cc) return Error::make(ErrorKind::Invalid, "channel count mismatch");
    size_t outLen = 0;
    if (mulOverflowSize(n, 4, outLen) || uint64_t(outLen) > MAX_DECODED_BYTES) {
        return Error::make(ErrorKind::LimitExceeded, "RGBA output exceeds MAX_DECODED_BYTES");
    }
    out.clear();
    if (!tryReserveExact(out, outLen)) return Error::make(ErrorKind::OutOfMemory, "not enough memory for RGBA output");
    out.resize(outLen, 255);

    if (mode == ColorMode::Rgb) {
        const uint8_t* r = color[0];
        const uint8_t* g = color[1];
        const uint8_t* b = color[2];
        for (size_t i = 0; i < n; ++i) {
            out[i * 4] = r[i];
            out[i * 4 + 1] = g[i];
            out[i * 4 + 2] = b[i];
            out[i * 4 + 3] = alpha ? alpha[i] : 255;
        }
        return Error::none();
    }
    if (mode == ColorMode::Lab) {
        // Lab planes are 8-bit normalized (for 16-bit, caller already rescaled chroma or passes u8).
        (void)labDepth;
        const uint8_t* L = color[0];
        const uint8_t* A = color[1];
        const uint8_t* B = color[2];
        for (size_t i = 0; i < n; ++i) {
            const auto rgb = labToSrgb({L[i] / 255.0f, A[i] / 255.0f, B[i] / 255.0f});
            out[i * 4] = to8(rgb[0]);
            out[i * 4 + 1] = to8(rgb[1]);
            out[i * 4 + 2] = to8(rgb[2]);
            out[i * 4 + 3] = alpha ? alpha[i] : 255;
        }
        return Error::none();
    }
    for (size_t i = 0; i < n; ++i) {
        uint8_t r = 0, g = 0, b = 0;
        if (mode == ColorMode::Grayscale || mode == ColorMode::Bitmap || mode == ColorMode::Duotone) {
            r = g = b = color[0][i];
        } else if (mode == ColorMode::Indexed) {
            const size_t idx = color[0][i];
            r = (idx < palette.size()) ? palette[idx] : 0;
            g = (256 + idx < palette.size()) ? palette[256 + idx] : 0;
            b = (512 + idx < palette.size()) ? palette[512 + idx] : 0;
        } else if (mode == ColorMode::Cmyk) {
            // Stored CMYK values are inverted (255 = 0% ink, 0 = 100% ink).
            const uint32_t k = color[3][i];
            r = uint8_t((uint32_t(color[0][i]) * k + 127u) / 255u);
            g = uint8_t((uint32_t(color[1][i]) * k + 127u) / 255u);
            b = uint8_t((uint32_t(color[2][i]) * k + 127u) / 255u);
        }
        out[i * 4] = r;
        out[i * 4 + 1] = g;
        out[i * 4 + 2] = b;
        out[i * 4 + 3] = alpha ? alpha[i] : 255;
    }
    return Error::none();
}

static Error unmattePlaneToU8(const uint8_t* color, size_t cLen, const uint8_t* alpha, size_t aLen, uint16_t depth, std::vector<uint8_t>& out) {
    auto convert = [](float c, float a) -> uint8_t {
        const float straight = (a > 0.0f) ? ((c + a - 1.0f) / a) : c;
        return uint8_t(std::round(std::clamp(straight, 0.0f, 1.0f) * 255.0f));
    };
    out.clear();
    if (depth == 16) {
        const size_t n = (std::min)(cLen, aLen) / 2;
        out.reserve(n);
        for (size_t i = 0; i < n; ++i) {
            const float c = float(readBe16(color + 2 * i)) / 65535.0f;
            const float a = float(readBe16(alpha + 2 * i)) / 65535.0f;
            out.push_back(convert(c, a));
        }
        return Error::none();
    }
    if (depth == 32) {
        const size_t n = (std::min)(cLen, aLen) / 4;
        out.reserve(n);
        for (size_t i = 0; i < n; ++i) {
            const uint32_t cb = readBe32(color + 4 * i);
            const uint32_t ab = readBe32(alpha + 4 * i);
            float c = 0.0f, a = 0.0f;
            std::memcpy(&c, &cb, 4);
            std::memcpy(&a, &ab, 4);
            out.push_back(convert(c, a));
        }
        return Error::none();
    }
    return Error::make(ErrorKind::Unsupported, "unsupported RGB composite depth");
}

// Convert a 16-bit PSD Lab chroma plane (0..65280 -> -128..127) to 8-bit normalized (0..255).
static Error lab16ChromaPlaneToU8(const uint8_t* bytes, size_t len, std::vector<uint8_t>& out) {
    const size_t n = len / 2;
    out.clear();
    if (!tryReserveExact(out, n)) return Error::make(ErrorKind::OutOfMemory, "not enough memory for Lab chroma plane");
    for (size_t i = 0; i < n; ++i) {
        const uint16_t doc16 = lab16ChromaToDoc(readBe16(bytes + 2 * i));
        out.push_back(uint8_t((uint32_t(doc16) * 255u + 32767u) / 65535u));
    }
    return Error::none();
}

// after PhotoCraft (crates/psd/src/pixels.rs Layer::rgba8)
Error PsdFile::layerRgba8(size_t index, RgbaImage& out) const {
    if (index >= layers().size()) return Error::make(ErrorKind::Invalid, "layer index out of range");
    const LayerRecord& rec = layers()[index];
    size_t w = 0, h = 0;
    if (Error e = rec.rect.size(w, h)) return e;
    size_t n = 0;
    if (mulOverflowSize(w, h, n)) return Error::make(ErrorKind::LimitExceeded, "layer size overflow");
    size_t cc = 0;
    if (Error e = rgbaColorChannelCount(header.colorMode, cc)) return e;
    size_t budget = 0;
    if (mulOverflowSize(n, cc + 6, budget) || uint64_t(budget) > MAX_DECODED_BYTES) {
        return Error::make(ErrorKind::LimitExceeded, "RGBA output exceeds MAX_DECODED_BYTES");
    }

    std::vector<std::vector<uint8_t>> planes(cc);
    std::vector<const uint8_t*> ptrs(cc, nullptr);
    for (size_t c = 0; c < cc; ++c) {
        const int16_t id = int16_t(c);
        if (rec.channel(id)) {
            std::vector<uint8_t> raw;
            if (Error e = rec.decodeChannel(id, header.depth, header.version, raw)) return e;
            if (header.colorMode == ColorMode::Lab && header.depth == 16 && (c == 1 || c == 2)) {
                if (Error e = lab16ChromaPlaneToU8(raw.data(), raw.size(), planes[c])) return e;
            } else if (header.depth == 8) {
                planes[c] = std::move(raw);
            } else {
                if (Error e = planeToU8(raw.data(), raw.size(), header.depth, w, h, planes[c])) return e;
            }
        } else {
            const uint8_t fill = (header.colorMode == ColorMode::Cmyk) ? 255 : ((header.colorMode == ColorMode::Lab && c > 0) ? 128 : 0);
            planes[c].assign(n, fill);
        }
        if (planes[c].size() != n) return Error::make(ErrorKind::Invalid, "channel size mismatch");
        ptrs[c] = planes[c].data();
    }

    std::vector<uint8_t> alphaPlane;
    const uint8_t* alphaPtr = nullptr;
    if (rec.channel(CHANNEL_TRANSPARENCY)) {
        std::vector<uint8_t> raw;
        if (Error e = rec.decodeChannel(CHANNEL_TRANSPARENCY, header.depth, header.version, raw)) return e;
        if (header.depth == 8) alphaPlane = std::move(raw);
        else if (Error e = planeToU8(raw.data(), raw.size(), header.depth, w, h, alphaPlane)) return e;
        if (alphaPlane.size() != n) return Error::make(ErrorKind::Invalid, "alpha channel size mismatch");
        alphaPtr = alphaPlane.data();
    }

    out.left = rec.rect.left;
    out.top = rec.rect.top;
    out.width = uint32_t(w);
    out.height = uint32_t(h);
    return interleaveRgba8(header.colorMode, ptrs, alphaPtr, colorModeData, n, header.depth, out.data);
}

// after PhotoCraft (crates/psd/src/pixels.rs Layer::user_mask)
std::optional<Error> PsdFile::layerUserMask(size_t index, GrayImage& out) const {
    if (index >= layers().size()) return std::nullopt;
    const LayerRecord& rec = layers()[index];
    int16_t id = 0;
    if (rec.channel(CHANNEL_REAL_USER_MASK)) id = CHANNEL_REAL_USER_MASK;
    else if (rec.channel(CHANNEL_USER_MASK)) id = CHANNEL_USER_MASK;
    else return std::nullopt;

    const PsdRect rect = rec.channelRect(id);
    size_t w = 0, h = 0;
    if (Error e = rect.size(w, h)) return e;
    std::vector<uint8_t> raw;
    if (Error e = rec.decodeChannel(id, header.depth, header.version, raw)) return e;
    if (Error e = planeToU8(raw.data(), raw.size(), header.depth, w, h, out.data)) return e;
    out.left = rect.left;
    out.top = rect.top;
    out.width = uint32_t(w);
    out.height = uint32_t(h);
    const LayerMask* lm = rec.layerMask();
    if (lm) {
        if (id == CHANNEL_REAL_USER_MASK && lm->real.has_value()) out.defaultValue = lm->real->background;
        else out.defaultValue = lm->defaultColor;
    } else {
        out.defaultValue = 0;
    }
    return Error::none();
}

// after PhotoCraft (crates/psd/src/pixels.rs PsdFile::composite_rgba8)
Error PsdFile::compositeRgba8(RgbaImage& out) const {
    if (Error e = header.validate()) return e;
    const size_t w = header.width;
    const size_t hh = header.height;
    size_t n = 0, outLen = 0;
    if (mulOverflowSize(w, hh, n) || mulOverflowSize(n, 4, outLen) || uint64_t(outLen) > MAX_DECODED_BYTES) {
        return Error::make(ErrorKind::LimitExceeded, "RGBA output exceeds MAX_DECODED_BYTES");
    }
    size_t cc = 0;
    if (Error e = rgbaColorChannelCount(header.colorMode, cc)) return e;
    if (size_t(header.channels) < cc) {
        return Error::make(ErrorKind::Invalid, "fewer channels than the color mode requires");
    }
    std::vector<uint8_t> all;
    if (Error e = decodeMerged(all)) return e;
    size_t plane = 0;
    if (mulOverflowSize(header.rowBytes(), hh, plane)) {
        return Error::make(ErrorKind::LimitExceeded, "plane size overflow");
    }
    const bool hasAlpha = mergedHasAlpha();
    const uint8_t* alphaRaw = nullptr;
    if (hasAlpha) {
        if ((cc + 1) * plane > all.size()) return Error::make(ErrorKind::Invalid, "alpha channel size mismatch");
        alphaRaw = all.data() + cc * plane;
    }

    std::vector<std::vector<uint8_t>> ownedPlanes(cc);
    std::vector<const uint8_t*> ptrs(cc, nullptr);
    for (size_t i = 0; i < cc; ++i) {
        if ((i + 1) * plane > all.size()) return Error::make(ErrorKind::Invalid, "channel size mismatch");
        const uint8_t* raw = all.data() + i * plane;
        if (header.colorMode == ColorMode::Rgb && header.depth != 8 && alphaRaw != nullptr) {
            if (Error e = unmattePlaneToU8(raw, plane, alphaRaw, plane, header.depth, ownedPlanes[i])) return e;
            ptrs[i] = ownedPlanes[i].data();
        } else if (header.colorMode == ColorMode::Lab && header.depth == 16 && (i == 1 || i == 2)) {
            if (Error e = lab16ChromaPlaneToU8(raw, plane, ownedPlanes[i])) return e;
            ptrs[i] = ownedPlanes[i].data();
        } else if (header.depth == 8) {
            ptrs[i] = raw;
        } else {
            if (Error e = planeToU8(raw, plane, header.depth, w, hh, ownedPlanes[i])) return e;
            ptrs[i] = ownedPlanes[i].data();
        }
    }

    std::vector<uint8_t> alphaU8;
    const uint8_t* alphaPtr = nullptr;
    if (hasAlpha) {
        if (header.depth == 8) {
            alphaPtr = alphaRaw;
        } else {
            if (Error e = planeToU8(alphaRaw, plane, header.depth, w, hh, alphaU8)) return e;
            alphaPtr = alphaU8.data();
        }
    }

    out.left = 0;
    out.top = 0;
    out.width = header.width;
    out.height = header.height;
    if (Error e = interleaveRgba8(header.colorMode, ptrs, alphaPtr, colorModeData, n, header.depth, out.data)) return e;

    // Remove white matte on 8-bit RGB composites (and Lab / Grayscale / CMYK where white matte applies).
    if (header.colorMode == ColorMode::Rgb && header.depth == 8 && alphaPtr != nullptr) {
        for (size_t i = 0; i < n; ++i) {
            const uint8_t a = out.data[i * 4 + 3];
            out.data[i * 4] = unmatteU8(out.data[i * 4], a);
            out.data[i * 4 + 1] = unmatteU8(out.data[i * 4 + 1], a);
            out.data[i * 4 + 2] = unmatteU8(out.data[i * 4 + 2], a);
        }
    } else if (header.colorMode == ColorMode::Grayscale && alphaPtr != nullptr) {
        for (size_t i = 0; i < n; ++i) {
            const uint8_t a = out.data[i * 4 + 3];
            const uint8_t v = unmatteU8(out.data[i * 4], a);
            out.data[i * 4] = out.data[i * 4 + 1] = out.data[i * 4 + 2] = v;
        }
    }
    return Error::none();
}

// ---- Label index mapping (after PhotoCraft crates/io/src/blocks.rs label_from_index / label_index) ----
int psdLabelToChimera(uint16_t lclr) {
    // Chimera LABELS[] order: 0 None, 1 Red, 2 Orange, 3 Yellow, 4 Green, 5 Seafoam, 6 Blue, 7 Indigo, 8 Magenta, 9 Fuchsia, 10 Violet, 11 Gray
    switch (lclr) {
        case 1: return 1;  // Red
        case 2: return 2;  // Orange
        case 3: return 3;  // Yellow
        case 4: return 4;  // Green
        case 5: return 6;  // Blue
        case 6: return 10; // Violet
        case 7: return 11; // Gray
        case 8: return 5;  // Seafoam
        case 9: return 7;  // Indigo
        case 10: return 8; // Magenta
        case 11: return 9; // Fuchsia
        default: return 0; // None
    }
}

uint16_t chimeraLabelToPsd(int label) {
    switch (label) {
        case 1: return 1;  // Red
        case 2: return 2;  // Orange
        case 3: return 3;  // Yellow
        case 4: return 4;  // Green
        case 5: return 8;  // Seafoam
        case 6: return 5;  // Blue
        case 7: return 9;  // Indigo
        case 8: return 10; // Magenta
        case 9: return 11; // Fuchsia
        case 10: return 6; // Violet
        case 11: return 7; // Gray
        default: return 0; // None
    }
}

} // namespace Psd
