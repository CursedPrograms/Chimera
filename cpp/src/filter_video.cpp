// Chimera - Video filters ported from PhotoCraft:
//   - De-Interlace (crates/algo/src/video.rs deinterlace)
//   - NTSC Colors (crates/algo/src/video.rs ntsc)
#include "filters.h"
#include <algorithm>
#include <cmath>
#include <cstring>

// after PhotoCraft (crates/algo/src/video.rs deinterlace)
void fxDeInterlace(Work& w, FxBox b, bool eliminateEven, bool interpolate) {
    if (w.w <= 0 || w.h <= 0) return;
    const Work src = w;
    const int W = w.w, H = w.h;
    const int bx0 = std::max(0, b.x0), by0 = std::max(0, b.y0);
    const int bx1 = std::min(W, b.x1), by1 = std::min(H, b.y1);
    if (bx1 <= bx0 || by1 <= by0) return;

    for (int y = by0; y < by1; ++y) {
        // 1-based line parity relative to b.y0: offset 0 is line 1 (odd).
        const bool oddLine = ((y - b.y0) % 2) == 0;
        if (oddLine == eliminateEven) continue;

        const bool hasAbove = y > b.y0;
        const bool hasBelow = y + 1 < b.y1;
        int rows[2] = {y, y};
        int cnt = 0;
        if (interpolate && hasAbove && hasBelow) {
            rows[0] = y - 1; rows[1] = y + 1; cnt = 2;
        } else if (hasAbove) {
            rows[0] = y - 1; cnt = 1;
        } else if (hasBelow) {
            rows[0] = y + 1; cnt = 1;
        } else {
            continue;
        }
        const float k = 1.0f / (float)cnt;
        for (int x = bx0; x < bx1; ++x) {
            float acc[4] = {0, 0, 0, 0};
            for (int r = 0; r < cnt; ++r) {
                const int ry = std::clamp(rows[r], 0, H - 1);
                const float* sp = &src.px[((size_t)ry * W + x) * 4];
                const float a = sp[3];
                acc[0] += sp[0] * a * k;
                acc[1] += sp[1] * a * k;
                acc[2] += sp[2] * a * k;
                acc[3] += a * k;
            }
            if (acc[3] > 1e-7f) {
                acc[0] /= acc[3]; acc[1] /= acc[3]; acc[2] /= acc[3];
            } else {
                acc[0] = acc[1] = acc[2] = 0.0f;
            }
            std::memcpy(w.at(x, y), acc, 16);
        }
    }
}

// after PhotoCraft (crates/algo/src/video.rs ntsc)
void fxNtscColors(Work& w) {
    if (w.w <= 0 || w.h <= 0) return;
    // Composite-signal limits (-20..120 IRE relative to 7.5..100 IRE luma range).
    static const float NTSC_MAX = (120.0f - 7.5f) / 92.5f;
    static const float NTSC_MIN = (-20.0f - 7.5f) / 92.5f;
    const size_t n = (size_t)w.w * w.h;
    for (size_t idx = 0; idx < n; ++idx) {
        float* px = &w.px[idx * 4];
        const float r = px[0], g = px[1], b = px[2];
        const float yy = 0.299f * r + 0.587f * g + 0.114f * b;
        const float ii = 0.595716f * r - 0.274453f * g - 0.321263f * b;
        const float qq = 0.211456f * r - 0.522591f * g + 0.311135f * b;
        const float chroma = std::sqrt(ii * ii + qq * qq);
        if (chroma <= 1e-7f) continue;
        float k = 1.0f;
        if (yy + chroma > NTSC_MAX) k = std::min(k, std::max(0.0f, (NTSC_MAX - yy) / chroma));
        if (yy - chroma < NTSC_MIN) k = std::min(k, std::max(0.0f, (yy - NTSC_MIN) / chroma));
        if (k >= 1.0f) continue;
        const float i2 = ii * k, q2 = qq * k;
        px[0] = yy + 0.9563f * i2 + 0.6210f * q2;
        px[1] = yy - 0.2721f * i2 - 0.6474f * q2;
        px[2] = yy - 1.1070f * i2 + 1.7046f * q2;
    }
}
