// The Scheme wrapper owns every output buffer. No allocator crosses the ABI.
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <webp/decode.h>
#include <webp/encode.h>
#define STBI_MAX_DIMENSIONS 16384
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#define STBI_WRITE_NO_STDIO
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
#ifdef _WIN32
#define API __declspec(dllexport)
#else
#define API __attribute__((visibility("default")))
#endif

typedef unsigned char Byte;
static int fits(int w, int h, int budget) {
    return w > 0 && h > 0 && w <= 16384 && h <= 16384 &&
           budget > 0 && budget <= 2097152 && w <= budget/h;
}

static uint32_t u16(const Byte *b, int le) {
    return b[!le] | ((uint32_t)b[le] << 8);
}
static uint32_t u32(const Byte *b, int le) {
    return u16(b + (le ? 0 : 2), le) | (u16(b + (le ? 2 : 0), le) << 16);
}
static int orientation(const Byte *p, size_t n) {
    if (n >= 6 && !memcmp(p, "Exif\0\0", 6)) { p += 6; n -= 6; }
    if (n < 10) return 1;
    int le = !memcmp(p, "II", 2);
    if ((!le && memcmp(p, "MM", 2)) || u16(p+2, le) != 42) return 1;
    uint32_t off = u32(p+4, le);
    if (off < 8 || off > n - 2) return 1;
    size_t entries = u16(p+off, le);
    if (entries > (n - off - 2)/12) return 1;
    for (size_t i = 0; i < entries; ++i) {
        const Byte *e = p + off + 2 + i*12;
        if (u16(e, le) == 274 && u16(e+2, le) == 3 && u32(e+4, le) == 1) {
            unsigned v = u16(e+8, le);
            return v >= 1 && v <= 8 ? (int)v : 1;
        }
    }
    return 1;
}

static int exif(const Byte *p, size_t n, int webp) {
    if (!webp && n > 2 && p[0] == 255 && p[1] == 216) {
        size_t pos = 2;
        while (pos < n && p[pos++] == 255) {
            while (pos < n && p[pos] == 255) ++pos;
            if (n - pos < 3) break;
            Byte id = p[pos++];
            size_t len = u16(p+pos, 0);
            if (id == 218 || len < 2 || len > n-pos) break;
            if (id == 225 && len >= 8 && !memcmp(p+pos+2, "Exif\0\0", 6))
                return orientation(p+pos+2, len-2);
            pos += len;
        }
    } else {
        for (size_t pos = webp ? 12 : 8; pos + 8 <= n;) {
            size_t len = u32(p+pos+(webp ? 4 : 0), webp);
            if (len > n-pos-8) break;
            if (!memcmp(p+pos+(webp ? 0 : 4), webp ? "EXIF" : "eXIf", 4))
                return orientation(p+pos+8, len);
            pos += 8 + len + (webp ? (len & 1) : 4);
        }
    }
    return 1;
}

#include "photo.h"

API int moi_picture_info(const Byte *src, int n, int budget, int *out) {
    if (n < 8 || n > 16777216) return 0;
    int w, h, channels;
    int webp = n >= 12 && !memcmp(src,"RIFF",4) && !memcmp(src+8,"WEBP",4);
    if (webp ? !WebPGetInfo(src,n,&w,&h) : !stbi_info_from_memory(src,n,&w,&h,&channels)) return 0;
    if (!fits(w,h,budget)) return 0;
    out[0] = w; out[1] = h; out[2] = exif(src,n,webp);
    return webp ? 3 : src[0] == 255 ? 2 : 1;
}

API int moi_picture_read(const Byte *src, int n, Byte *dst, int cap) {
    int info[3], w, h, channels;
    int kind = moi_picture_info(src,n,cap/4,info);
    if (!kind || 4*info[0]*info[1] != cap) return 0;
    if (kind == 3) return WebPDecodeRGBAInto(src,n,dst,cap,info[0]*4) != NULL;
    Byte *data = stbi_load_from_memory(src,n,&w,&h,&channels,4);
    if (!data) return 0;
    int ok = w == info[0] && h == info[1];
    if (ok) memcpy(dst,data,cap);
    stbi_image_free(data);
    return ok;
}

typedef struct { Byte *bytes; int used, cap; } Sink;
static void append(void *ctx, void *data, int n) {
    Sink *s = ctx;
    if (s->used < 0 || n < 0 || n > s->cap - s->used) { s->used = -1; return; }
    memcpy(s->bytes+s->used,data,n);
    s->used += n;
}
API int moi_picture_write(const Byte *src, int w, int h, int kind, int quality, Byte *dst, int cap) {
    if (!fits(w,h,2097152) || quality < 1 || quality > 100 || cap < 1) return 0;
    Sink s = {dst, 0, cap};
    if (kind == 1) {
        if (!stbi_write_png_to_func(append,&s,w,h,4,src,w*4)) return 0;
    } else if (kind == 2) {
        if (!stbi_write_jpg_to_func(append,&s,w,h,4,src,quality)) return 0;
    } else if (kind == 3) {
        Byte *data = NULL;
        size_t len = quality == 100 ? WebPEncodeLosslessRGBA(src,w,h,w*4,&data)
                                   : WebPEncodeRGBA(src,w,h,w*4,(float)quality,&data);
        if (len && len <= (size_t)cap) append(&s,data,(int)len);
        WebPFree(data);
    } else return 0;
    return s.used;
}
