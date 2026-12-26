/* Synchronous RGBA8 kernels. The Scheme wrapper owns and checks every
   buffer, including the zeroed column workspace. No retained pointers. */
#include <stdint.h>
#include <string.h>

enum { SCALE = 65536 };

static uint8_t sample_byte(int64_t numerator, int64_t denominator) {
    if (numerator <= 0) return 0;
    if (numerator >= 255 * denominator) return 255;
    return (uint8_t)((numerator + denominator / 2) / denominator);
}

static void moi_picture_tone(uint8_t *pixels, int count, int gain, int bias) {
    uint8_t table[256];
    for (int i = 0; i < 256; ++i) table[i] = sample_byte(i * gain + bias, SCALE);
    for (int i = 0; i < count; ++i, pixels += 4) {
        for (int k = 0; k < 3; ++k) pixels[k] = table[pixels[k]];
    }
}

static void moi_picture_matrix(uint8_t *p, int count, const uint8_t *bytes) {
    int32_t matrix[20];
    memcpy(matrix, bytes, sizeof matrix);
    for (int i = 0; i < count; ++i, p += 4) {
        uint8_t out[4];
        for (int k = 0; k < 4; ++k) {
            const int32_t *m = matrix + 5 * k;
            int64_t v = m[4];
            for (int j = 0; j < 4; ++j) v += (int64_t)m[j] * p[j];
            out[k] = sample_byte(v, SCALE);
        }
        memcpy(p, out, 4);
    }
}

/* Each column fits in 32 bits (16384 * 255 * 255). A full window
   needs 64 bits. Do not divide between the horizontal and vertical sums. */
static void accumulate_row(uint32_t *col, const uint8_t *p, int w, int sign) {
    for (int x = 0; x < w; ++x, p += 4, col += 4) {
        int a = sign * p[3];
        for (int k = 0; k < 3; ++k) col[k] += a * p[k];
        col[3] += a;
    }
}

static int span(int center, int radius, int length) {
    int lo = center - radius, hi = center + radius + 1;
    return (hi < length ? hi : length) - (lo > 0 ? lo : 0);
}

/* Radius is clipped to the actual neighborhood, even for one-pixel
   strips. A negative strength requests blur, otherwise apply an unsharp
   mask with radius one, preserving the original coverage. */
static void moi_picture_box(const uint8_t *src, uint8_t *dst, int w, int h,
                            int radius, int strength, uint32_t *col) {
    for (int y = 0; y < h && y < radius; ++y)
        accumulate_row(col, src + 4 * w * y, w, 1);
    for (int y = 0; y < h; ++y) {
        if (y + radius < h) accumulate_row(col, src + 4 * w * (y + radius), w, 1);
        if (y > radius) accumulate_row(col, src + 4 * w * (y - radius - 1), w, -1);
        int height = span(y, radius, h);
        int64_t sum[4] = {0};
        for (int x = 0; x < w && x < radius; ++x)
            for (int k = 0; k < 4; ++k) sum[k] += col[4 * x + k];
        for (int x = 0; x < w; ++x, dst += 4) {
            for (int k = 0; k < 4; ++k) {
                if (x + radius < w) sum[k] += col[4 * (x + radius) + k];
                if (x > radius) sum[k] -= col[4 * (x - radius - 1) + k];
            }
            int64_t a = sum[3];
            if (strength < 0) {
                dst[3] = sample_byte(a, height * span(x, radius, w));
                for (int k = 0; k < 3; ++k)
                    dst[k] = dst[3] ? sample_byte(sum[k], a) : 0;
            } else {
                const uint8_t *p = src + 4 * (y * w + x);
                dst[3] = p[3];
                for (int k = 0; k < 3; ++k) {
                    int64_t delta = (p[k] * a - sum[k]) * strength;
                    dst[k] = p[3] ? sample_byte(p[k] * a * SCALE + delta, a * SCALE) : p[k];
                }
            }
        }
    }
}

/* Straight RGBA source-over. Defer rounding both alpha weights until
   the final division, including at transparent edges and low opacity. */
static void moi_picture_over(uint8_t *dst, int w, int h, const uint8_t *src,
                             int fw, int fh, int left, int top, int opacity) {
    int x0 = left > 0 ? left : 0, x1 = left + fw < w ? left + fw : w;
    int y0 = top > 0 ? top : 0, y1 = top + fh < h ? top + fh : h;
    for (int y = y0; y < y1; ++y) {
        uint8_t *d = dst + 4 * (w * y + x0);
        const uint8_t *s = src + 4 * (fw * (y - top) + x0 - left);
        for (int x = x0; x < x1; ++x, d += 4, s += 4) {
            int64_t alpha = s[3] * opacity;
            if (!alpha) continue;
            int64_t front = 255 * alpha;
            int64_t back = d[3] * (255 * SCALE - alpha);
            int64_t total = front + back;
            for (int k = 0; k < 3; ++k)
                d[k] = sample_byte(s[k] * front + d[k] * back, total);
            d[3] = sample_byte(total, 255 * SCALE);
        }
    }
}
