// The destination is bounded independently of the encoded source. Decode in
// stored order. Scheme applies EXIF to the small result, never to the full input.
#include <stdio.h>
#include <setjmp.h>
#include <jpeglib.h>
#include <jerror.h>
#include <png.h>

enum { PHOTO_INVALID = -1, PHOTO_UNSUPPORTED = -2, PHOTO_OVER_BUDGET = -3 };
enum { PHOTO_MAX_INPUT = 16777216, PHOTO_MAX_SIDE = 16384 };

static int allowed(int w, int h, int budget) {
    if (w < 1 || h < 1) return PHOTO_INVALID;
    if (w > PHOTO_MAX_SIDE || h > PHOTO_MAX_SIDE || w > budget / h) return PHOTO_OVER_BUDGET;
    return 1;
}

// Sample centers, like imaging/resize. The largest product is below 2^30.
static int center(int x, int input, int output) {
    return ((2*x+1)*input)/(2*output);
}

typedef struct {
    struct jpeg_error_mgr base;
    jmp_buf jump;
} PhotoError;

static void jpeg_abort_photo(j_common_ptr c) {
    int code = c->err->msg_code;
    int reason = code == JERR_OUT_OF_MEMORY || code == JERR_NO_BACKING_STORE ||
                 code == JERR_IMAGE_TOO_BIG ? PHOTO_OVER_BUDGET :
                 code == JERR_SOF_UNSUPPORTED || code == JERR_BAD_PRECISION ? PHOTO_UNSUPPORTED : PHOTO_INVALID;
    longjmp(((PhotoError *)c->err)->jump, -reason);
}
static void jpeg_message(j_common_ptr c, int level) {
    // libjpeg normally synthesizes an EOI for truncated images.
    if (level < 0) longjmp(((PhotoError *)c->err)->jump, -PHOTO_INVALID);
}

static int jpeg_photo(struct jpeg_decompress_struct *c, const Byte *src, int n,
                      int budget, int *out, Byte *dst, int w, int h) {
    PhotoError error;
    c->err = jpeg_std_error(&error.base);
    error.base.error_exit = jpeg_abort_photo;
    error.base.emit_message = jpeg_message;
    switch (setjmp(error.jump)) {
        case 0: break;
        case -PHOTO_UNSUPPORTED: return PHOTO_UNSUPPORTED;
        case -PHOTO_OVER_BUDGET: return PHOTO_OVER_BUDGET;
        default: return PHOTO_INVALID;
    }
    jpeg_create_decompress(c);
    jpeg_mem_src(c, src, (unsigned long)n);
    jpeg_read_header(c, TRUE);
    int status = allowed(c->image_width,c->image_height,budget);
    if (status < 0) return status;
    if (c->data_precision != 8 || c->num_components == 4) return PHOTO_UNSUPPORTED;
    if (!dst) {
        out[0] = c->image_width;
        out[1] = c->image_height;
        return 2;
    }
    if (w > (int)c->image_width || h > (int)c->image_height) return PHOTO_INVALID;
    // Use the smallest scaled IDCT that can still supply all requested samples.
    c->scale_denom = 8;
    for (c->scale_num = 1; c->scale_num < 8; ++c->scale_num) {
        jpeg_calc_output_dimensions(c);
        if ((int)c->output_width >= w && (int)c->output_height >= h) break;
    }
    c->out_color_space = JCS_EXT_RGBA;
    // Multiscan files require coefficient storage. Deny requests for a backing store.
    c->mem->max_memory_to_use = 64L * 1024 * 1024;
    jpeg_start_decompress(c);
    int sw = c->output_width, sh = c->output_height, next = 0;
    if (sw < w || sh < h || c->output_components != 4) return PHOTO_UNSUPPORTED;
    JSAMPARRAY row = (*c->mem->alloc_sarray)((j_common_ptr)c,JPOOL_IMAGE,sw*4,1);
    while (c->output_scanline < c->output_height) {
        int y = c->output_scanline;
        if (jpeg_read_scanlines(c,row,1) != 1) return PHOTO_INVALID;
        if (next < h && y == center(next,sh,h)) {
            for (int x = 0; x < w; ++x)
                memcpy(dst + (next*w+x)*4, row[0] + center(x,sw,w)*4, 4);
            ++next;
        }
    }
    return jpeg_finish_decompress(c) && next == h ? 2 : PHOTO_INVALID;
}

typedef struct { const Byte *bytes; size_t left; } PhotoSource;
static void PNGCBAPI png_bytes(png_structp png, png_bytep dst, size_t count) {
    PhotoSource *p = png_get_io_ptr(png);
    if (count > p->left) png_error(png,"truncated PNG");
    memcpy(dst,p->bytes,count);
    p->bytes += count;
    p->left -= count;
}
static void PNGCBAPI png_abort_photo(png_structp png, png_const_charp message) {
    (void)message;
    png_longjmp(png,1);
}
static void PNGCBAPI png_skip_warning(png_structp png, png_const_charp message) {
    (void)png;
    (void)message;
}

static int png_photo(const Byte *src, int n, int sw, int sh, Byte *dst, int w, int h) {
    PhotoSource stream = { src, (size_t)n };
    png_structp p = png_create_read_struct(PNG_LIBPNG_VER_STRING,NULL,png_abort_photo,png_skip_warning);
    if (!p) return PHOTO_OVER_BUDGET;
    png_infop info = png_create_info_struct(p);
    Byte *row = calloc((size_t)sw,4);
    int result = PHOTO_OVER_BUDGET;
    if (!row || !info) goto done;
    if (setjmp(png_jmpbuf(p))) { result = PHOTO_INVALID; goto done; }
    png_set_read_fn(p,&stream,png_bytes);
    png_set_user_limits(p,PHOTO_MAX_SIDE,PHOTO_MAX_SIDE);
    png_set_keep_unknown_chunks(p,PNG_HANDLE_CHUNK_NEVER,NULL,-1);
    png_read_info(p,info);
    int color = png_get_color_type(p,info);
    int depth = png_get_bit_depth(p,info);
    if (depth == 16) png_set_strip_16(p);
    if (color == PNG_COLOR_TYPE_PALETTE) png_set_palette_to_rgb(p);
    if (color == PNG_COLOR_TYPE_GRAY && depth < 8) png_set_expand_gray_1_2_4_to_8(p);
    if (png_get_valid(p,info,PNG_INFO_tRNS)) png_set_tRNS_to_alpha(p);
    else if (!(color & PNG_COLOR_MASK_ALPHA)) png_set_add_alpha(p,255,PNG_FILLER_AFTER);
    if (!(color & PNG_COLOR_MASK_COLOR)) png_set_gray_to_rgb(p);
    int passes = png_set_interlace_handling(p);
    png_read_update_info(p,info);
    if (png_get_rowbytes(p,info) != (size_t)sw*4 || png_get_image_height(p,info) != (unsigned)sh)
        png_error(p,"unexpected PNG dimensions");
    for (int pass = 0; pass < passes; ++pass) {
        int next = 0;
        for (int y = 0; y < sh; ++y) {
            png_read_row(p,row,NULL);
            if (next >= h || y != center(next,sh,h)) continue;
            // Each Adam7 sample belongs to exactly one pass. Ignore all stale row bytes.
            if (passes == 1 || PNG_ROW_IN_INTERLACE_PASS(y,pass)) {
                for (int x = 0; x < w; ++x) {
                    int sx = center(x,sw,w);
                    if (passes == 1 || PNG_COL_IN_INTERLACE_PASS(sx,pass))
                        memcpy(dst + (next*w+x)*4,row + sx*4,4);
                }
            }
            ++next;
        }
    }
    png_read_end(p,NULL);
    result = 1;
done:
    png_destroy_read_struct(&p,&info,NULL);
    free(row);
    return result;
}

static int read_photo(const Byte *src, int n, int budget, int *out, Byte *dst, int w, int h) {
    if (n < 8 || !src || !out) return PHOTO_INVALID;
    if (n > PHOTO_MAX_INPUT || budget < 1 || budget > PHOTO_MAX_INPUT) return PHOTO_OVER_BUDGET;
    if (src[0] == 255 && src[1] == 216) {
        struct jpeg_decompress_struct c = {0};
        int result = jpeg_photo(&c,src,n,budget,out,dst,w,h);
        jpeg_destroy_decompress(&c);
        return result;
    }
    if (!png_sig_cmp(src,0,8)) {
        if (n < 33 || u32(src+8,0) != 13 || memcmp(src+12,"IHDR",4)) return PHOTO_INVALID;
        uint32_t sw = u32(src+16,0), sh = u32(src+20,0);
        if (sw > PHOTO_MAX_SIDE || sh > PHOTO_MAX_SIDE) return PHOTO_OVER_BUDGET;
        int status = allowed(sw,sh,budget);
        if (status < 0) return status;
        for (size_t pos = 33; pos+12 <= (size_t)n;) {
            size_t len = u32(src+pos,0);
            if (len > n-pos-12) return PHOTO_INVALID;
            if (!memcmp(src+pos+4,"acTL",4)) return PHOTO_UNSUPPORTED;
            if (!memcmp(src+pos+4,"IDAT",4)) break;
            pos += len+12;
        }
        out[0] = sw; out[1] = sh;
        if (!dst) return 1;
        if (w > (int)sw || h > (int)sh) return PHOTO_INVALID;
        return png_photo(src,n,sw,sh,dst,w,h);
    }
    if (n >= 12 && !memcmp(src,"RIFF",4) && !memcmp(src+8,"WEBP",4)) {
        WebPDecoderConfig config;
        if (u32(src+4,1) != (uint32_t)(n-8) || !WebPInitDecoderConfig(&config)) return PHOTO_INVALID;
        if (WebPGetFeatures(src,n,&config.input) != VP8_STATUS_OK) return PHOTO_INVALID;
        if (config.input.has_animation) return PHOTO_UNSUPPORTED;
        int sw = config.input.width, sh = config.input.height;
        int status = allowed(sw,sh,budget);
        if (status < 0) return status;
        out[0] = sw; out[1] = sh;
        if (!dst) return 3;
        if (w > sw || h > sh) return PHOTO_INVALID;
        config.options.use_scaling = w != sw || h != sh;
        config.options.scaled_width = w;
        config.options.scaled_height = h;
        config.output.colorspace = MODE_RGBA;
        config.output.is_external_memory = 1;
        config.output.u.RGBA.rgba = dst;
        config.output.u.RGBA.stride = w*4;
        config.output.u.RGBA.size = (size_t)w*h*4;
        VP8StatusCode rc = WebPDecode(src,n,&config);
        WebPFreeDecBuffer(&config.output);
        return rc == VP8_STATUS_OK ? 3 : rc == VP8_STATUS_OUT_OF_MEMORY ? PHOTO_OVER_BUDGET : PHOTO_INVALID;
    }
    if (!memcmp(src,"GIF8",4) || !memcmp(src,"BM",2) || !memcmp(src,"II*\0",4) ||
        !memcmp(src,"MM\0*",4) || (n >= 12 && !memcmp(src+4,"ftyp",4))) return PHOTO_UNSUPPORTED;
    return PHOTO_INVALID;
}

API int moi_picture_probe(const Byte *src, int n, int budget, int *out) {
    int kind = read_photo(src,n,budget,out,NULL,0,0);
    if (kind > 0) out[2] = exif(src,n,kind == 3);
    return kind;
}
API int moi_picture_fit(const Byte *src, int n, int budget, Byte *dst, int cap, int w, int h) {
    int info[3];
    if (!dst || !fits(w,h,2097152) || cap != 4*w*h) return PHOTO_INVALID;
    return read_photo(src,n,budget,info,dst,w,h);
}
