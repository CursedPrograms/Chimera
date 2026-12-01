#if defined(_MSC_VER)
#pragma float_control(precise, on)
#endif

#include "merge.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <numeric>
#include <string>
#include <vector>

namespace Merge {

namespace {

static constexpr size_t STACK_CHUNK = 4096;

// Exact IEEE 754 f32::total_cmp bijective signed-integer key.
// after PhotoCraft (crates/algo/src/stack.rs stat Median total_cmp)
static inline int32_t floatTotalKey(float x) {
    uint32_t bits = 0;
    std::memcpy(&bits, &x, sizeof(bits));
    const int32_t s = static_cast<int32_t>(bits);
    return s ^ static_cast<int32_t>(static_cast<uint32_t>(s >> 31) >> 1);
}

static inline bool floatTotalLess(float a, float b) {
    return floatTotalKey(a) < floatTotalKey(b);
}

static inline uint8_t toBin8(float x) {
    if (!(x > 0.0f)) return 0; // handles NaN, -inf, <= 0 (matching Rust clamp+round as u8)
    if (x >= 1.0f) return 255;
    return static_cast<uint8_t>(std::round(x * 255.0f));
}

// Reusable per-chunk scratch for Entropy and Majority.
// after PhotoCraft (crates/algo/src/stack.rs EntropyScratch)
struct EntropyScratch {
    uint32_t counts[256] = {};
    double sums[256] = {};
    std::vector<uint8_t> touched;
};

// Shared triangular lookup table for Entropy: row `n` stores log2(n) followed by -p*log2(p) for counts 1..=n.
// after PhotoCraft (crates/algo/src/stack.rs EntropyTerms)
struct EntropyTerms {
    static constexpr size_t MAX_SAMPLES = 256;
    std::vector<float> values;

    EntropyTerms(size_t samples, size_t pixels) {
        if (samples < 2 || pixels < 256) return;
        const size_t mx = (std::min)(samples, MAX_SAMPLES);
        const size_t len = (mx + 1) * (mx + 2) / 2;
        values.reserve(len);
        values.push_back(0.0f);
        values.push_back(0.0f);
        values.push_back(0.0f);
        for (size_t s = 2; s <= mx; ++s) {
            const float n = float(s);
            values.push_back(std::log2(n));
            for (size_t count = 1; count <= s; ++count) {
                const float p = float(count) / n;
                values.push_back(-p * std::log2(p));
            }
        }
    }

    const float* row(size_t samples) const {
        if (samples < 2 || samples > MAX_SAMPLES) return nullptr;
        const size_t start = samples * (samples + 1) / 2;
        if (start + samples + 1 > values.size()) return nullptr;
        return values.data() + start;
    }
};

// Shannon entropy (bits) of the 8-bit values in `v`, over log2(N). Requires len >= 2.
// after PhotoCraft (crates/algo/src/stack.rs entropy)
static float calcEntropy(const float* v, size_t len, EntropyScratch& scratch, const float* termsRow) {
    const float n = float(len);
    for (size_t i = 0; i < len; ++i) {
        const uint8_t bin = toBin8(v[i]);
        uint32_t& c = scratch.counts[bin];
        if (c == 0) scratch.touched.push_back(bin);
        ++c;
    }
    std::sort(scratch.touched.begin(), scratch.touched.end());
    float h = 0.0f;
    for (uint8_t bin : scratch.touched) {
        const uint32_t count = scratch.counts[bin];
        if (termsRow && count <= len) {
            h += termsRow[count];
        } else {
            const float p = float(count) / n;
            h += -p * std::log2(p);
        }
    }
    for (uint8_t bin : scratch.touched) scratch.counts[bin] = 0;
    scratch.touched.clear();
    const float denom = termsRow ? termsRow[0] : std::log2(n);
    return h / denom;
}

// Majority (statistical mode): most frequent 8-bit quantized value; ties broken by lowest bin.
// Returns the mean of samples in the winning bin (exact for 8-bit and preserves exact float values).
static float calcMajority(const float* v, size_t len, EntropyScratch& scratch) {
    if (len == 0) return 0.0f;
    if (len == 1) return v[0];
    for (size_t i = 0; i < len; ++i) {
        const uint8_t bin = toBin8(v[i]);
        uint32_t& c = scratch.counts[bin];
        if (c == 0) {
            scratch.touched.push_back(bin);
            scratch.sums[bin] = 0.0;
        }
        ++c;
        scratch.sums[bin] += double(v[i]);
    }
    std::sort(scratch.touched.begin(), scratch.touched.end());
    uint8_t bestBin = scratch.touched[0];
    uint32_t bestCount = scratch.counts[bestBin];
    for (uint8_t bin : scratch.touched) {
        if (scratch.counts[bin] > bestCount) {
            bestCount = scratch.counts[bin];
            bestBin = bin;
        }
    }
    const float result = float(scratch.sums[bestBin] / double(bestCount));
    for (uint8_t bin : scratch.touched) {
        scratch.counts[bin] = 0;
        scratch.sums[bin] = 0.0;
    }
    scratch.touched.clear();
    return result;
}

// Per-channel stack statistic matching PhotoCraft crates/algo/src/stack.rs stat().
// after PhotoCraft (crates/algo/src/stack.rs stat)
static float calcStat(float* v, size_t len, StackMode mode, EntropyScratch& scratch, const float* entropyRow) {
    if (len == 0) return 0.0f;
    switch (mode) {
    case StackMode::Summation: {
        float sum = 0.0f;
        for (size_t i = 0; i < len; ++i) sum += v[i];
        return sum;
    }
    case StackMode::Minimum: {
        float mn = (std::numeric_limits<float>::max)();
        for (size_t i = 0; i < len; ++i) mn = std::fminf(mn, v[i]);
        return mn;
    }
    case StackMode::Maximum: {
        float mx = -(std::numeric_limits<float>::max)();
        for (size_t i = 0; i < len; ++i) mx = std::fmaxf(mx, v[i]);
        return mx;
    }
    case StackMode::Range: {
        float mx = -(std::numeric_limits<float>::max)();
        float mn = (std::numeric_limits<float>::max)();
        for (size_t i = 0; i < len; ++i) {
            mx = std::fmaxf(mx, v[i]);
            mn = std::fminf(mn, v[i]);
        }
        return mx - mn;
    }
    case StackMode::Median: {
        const size_t mid = len / 2;
        std::nth_element(v, v + mid, v + len, floatTotalLess);
        const float middle = v[mid];
        if (len % 2 == 1) return middle;
        float lo = v[0];
        for (size_t i = 1; i < mid; ++i) {
            if (floatTotalLess(lo, v[i])) lo = v[i];
        }
        return (lo + middle) / 2.0f;
    }
    case StackMode::Entropy:
        return len < 2 ? 0.0f : calcEntropy(v, len, scratch, entropyRow);
    case StackMode::Majority:
        return calcMajority(v, len, scratch);
    default:
        break;
    }

    const float n = float(len);
    float sum = 0.0f;
    for (size_t i = 0; i < len; ++i) sum += v[i];
    const float mean = sum / n;
    auto moment = [&](uint32_t k) {
        float acc = 0.0f;
        for (size_t i = 0; i < len; ++i) acc += stackIpow(v[i] - mean, k);
        return acc / n;
    };
    switch (mode) {
    case StackMode::Mean:
        return mean;
    case StackMode::Variance:
        return moment(2);
    case StackMode::StandardDeviation:
        return std::sqrt(moment(2));
    case StackMode::Skewness: {
        const float sd = std::sqrt(moment(2));
        if (sd < 1e-6f) return 0.5f;
        return std::clamp(moment(3) / stackIpow(sd, 3) / 4.0f + 0.5f, 0.0f, 1.0f);
    }
    case StackMode::Kurtosis: {
        const float var = moment(2);
        if (var < 1e-12f) return 0.0f;
        return std::clamp(moment(4) / (var * var) / 10.0f, 0.0f, 1.0f);
    }
    default:
        return 0.0f;
    }
}

static uint8_t toU8(float v) {
    if (!(v > 0.0f)) return 0;
    if (v >= 1.0f) return 255;
    return uint8_t(std::lround(v * 255.0f));
}

static std::vector<std::array<float, 4>> rasterizeLayerFrame(const Layer& l, int ox, int oy, int w, int h) {
    std::vector<std::array<float, 4>> frame(size_t(w) * size_t(h), {0.0f, 0.0f, 0.0f, 0.0f});
    if (l.img.w <= 0 || l.img.h <= 0 || l.img.px.empty() || l.opacity <= 0.0f) return frame;
    const int x0 = (std::max)(ox, l.x);
    const int y0 = (std::max)(oy, l.y);
    const int x1 = (std::min)(ox + w, l.x + l.img.w);
    const int y1 = (std::min)(oy + h, l.y + l.img.h);
    const bool useMask = l.hasMask && l.maskOn && int(l.mask.size()) == l.img.w * l.img.h;
    for (int y = y0; y < y1; ++y) {
        const int ly = y - l.y;
        const int dy = y - oy;
        for (int x = x0; x < x1; ++x) {
            const int lx = x - l.x;
            const int dx = x - ox;
            const uint8_t* p = l.img.at(lx, ly);
            float a = (p[3] / 255.0f) * l.opacity;
            if (useMask) a *= l.mask[size_t(ly) * size_t(l.img.w) + size_t(lx)] / 255.0f;
            if (a > 0.0f) {
                frame[size_t(dy) * size_t(w) + size_t(dx)] = {p[0] / 255.0f, p[1] / 255.0f, p[2] / 255.0f, a};
            }
        }
    }
    return frame;
}

} // namespace

// after PhotoCraft (crates/doc/src/mode.rs StackMode::id)
const char* stackModeId(StackMode m) {
    switch (m) {
    case StackMode::Entropy:           return "entropy";
    case StackMode::Kurtosis:          return "kurtosis";
    case StackMode::Majority:          return "majority";
    case StackMode::Maximum:           return "maximum";
    case StackMode::Mean:              return "mean";
    case StackMode::Median:            return "median";
    case StackMode::Minimum:           return "minimum";
    case StackMode::Range:             return "range";
    case StackMode::Skewness:          return "skewness";
    case StackMode::StandardDeviation: return "standardDeviation";
    case StackMode::Summation:         return "summation";
    case StackMode::Variance:          return "variance";
    }
    return "median";
}

// after PhotoCraft (crates/doc/src/mode.rs StackMode::label)
const char* stackModeLabel(StackMode m) {
    switch (m) {
    case StackMode::Entropy:           return "Entropy";
    case StackMode::Kurtosis:          return "Kurtosis";
    case StackMode::Majority:          return "Majority";
    case StackMode::Maximum:           return "Maximum";
    case StackMode::Mean:              return "Mean";
    case StackMode::Median:            return "Median";
    case StackMode::Minimum:           return "Minimum";
    case StackMode::Range:             return "Range";
    case StackMode::Skewness:          return "Skewness";
    case StackMode::StandardDeviation: return "Standard Deviation";
    case StackMode::Summation:         return "Summation";
    case StackMode::Variance:          return "Variance";
    }
    return "Median";
}

bool parseStackMode(const std::string& s, StackMode& out) {
    std::string lo;
    lo.reserve(s.size());
    for (unsigned char c : s) {
        if (std::isalnum(c)) lo.push_back(char(std::tolower(c)));
    }
    static constexpr StackMode ALL[] = {
        StackMode::Entropy, StackMode::Kurtosis, StackMode::Majority, StackMode::Maximum,
        StackMode::Mean, StackMode::Median, StackMode::Minimum, StackMode::Range,
        StackMode::Skewness, StackMode::StandardDeviation, StackMode::Summation, StackMode::Variance,
    };
    for (StackMode m : ALL) {
        std::string id;
        for (const char* p = stackModeId(m); *p; ++p) id.push_back(char(std::tolower(unsigned char(*p))));
        if (lo == id) { out = m; return true; }
    }
    return false;
}

// Repeated squaring: exact IEEE 754 multiplication order matching PhotoCraft's ipow().
// after PhotoCraft (crates/algo/src/stack.rs ipow)
float stackIpow(float x, uint32_t k) {
    float base = x;
    float acc = 1.0f;
    while (true) {
        if ((k & 1u) != 0u) acc *= base;
        k >>= 1;
        if (k == 0) return acc;
        base *= base;
    }
}

// after PhotoCraft (crates/algo/src/stack.rs combine & combine_with)
std::vector<std::array<float, 4>> stackCombine(const std::vector<std::vector<std::array<float, 4>>>& layers, StackMode mode) {
    size_t len = 0;
    for (const auto& l : layers) len = (std::max)(len, l.size());
    std::vector<std::array<float, 4>> out(len, {0.0f, 0.0f, 0.0f, 0.0f});
    if (len == 0 || layers.empty()) return out;

    const EntropyTerms terms(mode == StackMode::Entropy ? layers.size() : 0, len);
    std::array<std::vector<float>, 3> samples;
    for (auto& sv : samples) sv.resize(layers.size(), 0.0f);
    EntropyScratch scratch;

    for (size_t base = 0; base < len; base += STACK_CHUNK) {
        const size_t end = (std::min)(base + STACK_CHUNK, len);
        for (size_t i = base; i < end; ++i) {
            size_t k = 0;
            float alpha = 0.0f;
            for (const auto& l : layers) {
                if (i < l.size() && l[i][3] > 0.0f) {
                    const auto& p = l[i];
                    samples[0][k] = p[0];
                    samples[1][k] = p[1];
                    samples[2][k] = p[2];
                    ++k;
                    alpha = (std::max)(alpha, p[3]);
                }
            }
            if (alpha <= 0.0f) continue;
            const float* entRow = (mode == StackMode::Entropy) ? terms.row(k) : nullptr;
            for (int c = 0; c < 3; ++c) {
                out[i][c] = calcStat(samples[c].data(), k, mode, scratch, entRow);
            }
            out[i][3] = alpha;
        }
    }
    return out;
}

// Apply Stack Mode over selected layers (or a group's visible layers) in `d`.
// after PhotoCraft (crates/engine/src/cmd/smart_cmds/rendering.rs stack_image)
bool applyStackMode(Doc& d, const std::vector<int>& selected, StackMode mode, int& outLayerIdx, std::string& err) {
    outLayerIdx = -1;
    std::vector<int> indices;
    for (int idx : selected) {
        if (idx >= 0 && idx < int(d.layers.size()) && !d.layers[idx].isAdjust()) {
            if (std::find(indices.begin(), indices.end(), idx) == indices.end()) {
                indices.push_back(idx);
            }
        }
    }
    std::sort(indices.begin(), indices.end());
    if (indices.size() < 2) {
        err = "Select at least two pixel layers for Stack Mode.";
        return false;
    }

    std::vector<std::vector<std::array<float, 4>>> frames;
    frames.reserve(indices.size());
    for (int idx : indices) {
        const Layer& l = d.layers[idx];
        if (!l.visible) continue;
        frames.push_back(rasterizeLayerFrame(l, 0, 0, d.w, d.h));
    }
    if (frames.empty()) {
        err = "The selected layers have no visible content.";
        return false;
    }

    const auto combined = stackCombine(frames, mode);
    Layer outLayer;
    outLayer.name = std::string("Stack (") + stackModeLabel(mode) + ")";
    outLayer.x = 0;
    outLayer.y = 0;
    outLayer.img = Image(d.w, d.h);
    for (int y = 0; y < d.h; ++y) {
        for (int x = 0; x < d.w; ++x) {
            const auto& px = combined[size_t(y) * size_t(d.w) + size_t(x)];
            uint8_t* dst = outLayer.img.at(x, y);
            dst[0] = toU8(px[0]);
            dst[1] = toU8(px[1]);
            dst[2] = toU8(px[2]);
            dst[3] = toU8(px[3]);
        }
    }

    const int insertAt = indices.back() + 1;
    outLayer.groupId = d.layers[indices.back()].groupId;
    d.layers.insert(d.layers.begin() + insertAt, std::move(outLayer));
    d.active = insertAt;
    outLayerIdx = insertAt;
    return true;
}

// File > Scripts > Statistics: load sources into a stack, optionally auto-align, combine with StackMode.
// after PhotoCraft (crates/engine/src/cmd/automate_cmds.rs statistics)
bool imageStatistics(const std::vector<PhotoSource>& sources, StackMode mode, bool align, Doc& outDoc, std::string& err) {
    if (sources.empty()) {
        err = "Add at least one image.";
        return false;
    }
    int maxW = 0, maxH = 0;
    for (const auto& s : sources) {
        if (s.img.w <= 0 || s.img.h <= 0 || s.img.px.empty()) {
            err = "One of the source images is empty.";
            return false;
        }
        maxW = (std::max)(maxW, s.img.w);
        maxH = (std::max)(maxH, s.img.h);
    }

    Doc tmp;
    tmp.w = maxW;
    tmp.h = maxH;
    tmp.sel.assign(size_t(maxW) * size_t(maxH), 0);
    std::vector<int> allIdx;
    allIdx.reserve(sources.size());
    for (size_t i = 0; i < sources.size(); ++i) {
        Layer l;
        l.name = sources[i].name.empty() ? ("Layer " + std::to_string(i)) : sources[i].name;
        l.img = sources[i].img;
        l.x = 0;
        l.y = 0;
        tmp.layers.push_back(std::move(l));
        allIdx.push_back(int(i));
    }

    if (align && sources.size() >= 2) {
        AutoAlignOpts aopts;
        aopts.projection = Layout::Auto;
        AutoAlignResult ares;
        if (!autoAlignLayers(tmp, allIdx, aopts, ares, err)) return false;
    }

    int minX = tmp.layers[0].x, minY = tmp.layers[0].y;
    int maxX = tmp.layers[0].x + tmp.layers[0].img.w;
    int maxY = tmp.layers[0].y + tmp.layers[0].img.h;
    for (const auto& l : tmp.layers) {
        minX = (std::min)(minX, l.x);
        minY = (std::min)(minY, l.y);
        maxX = (std::max)(maxX, l.x + l.img.w);
        maxY = (std::max)(maxY, l.y + l.img.h);
    }
    const int cw = (std::max)(maxX - minX, 1);
    const int ch = (std::max)(maxY - minY, 1);

    std::vector<std::vector<std::array<float, 4>>> frames;
    frames.reserve(tmp.layers.size());
    for (const auto& l : tmp.layers) {
        frames.push_back(rasterizeLayerFrame(l, minX, minY, cw, ch));
    }
    const auto combined = stackCombine(frames, mode);

    outDoc = Doc{};
    outDoc.w = cw;
    outDoc.h = ch;
    outDoc.sel.assign(size_t(cw) * size_t(ch), 0);
    Layer res;
    res.name = std::string("Stack (") + stackModeLabel(mode) + ")";
    res.img = Image(cw, ch);
    for (int y = 0; y < ch; ++y) {
        for (int x = 0; x < cw; ++x) {
            const auto& px = combined[size_t(y) * size_t(cw) + size_t(x)];
            uint8_t* dst = res.img.at(x, y);
            dst[0] = toU8(px[0]);
            dst[1] = toU8(px[1]);
            dst[2] = toU8(px[2]);
            dst[3] = toU8(px[3]);
        }
    }
    outDoc.layers.push_back(std::move(res));
    outDoc.active = 0;
    return true;
}

} // namespace Merge
