// Run "measure generate" once, then "measure <file>" in a fresh process
// for each fixture. The high-water mark includes the input and output buffers.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <webp/encode.h>
#include <png.h>
#include <jpeglib.h>
#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
static size_t peak(void) {
    PROCESS_MEMORY_COUNTERS counters;
    if (!GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof counters)) exit(2);
    return counters.PeakWorkingSetSize;
}
#else
#include <sys/resource.h>
static size_t peak(void) {
    struct rusage usage;
    if (getrusage(RUSAGE_SELF,&usage)) exit(2);
#ifdef __APPLE__
    return usage.ru_maxrss;
#else
    return (size_t)usage.ru_maxrss*1024;
#endif
}
#endif

int moi_picture_probe(const unsigned char *, int, int, int *);
int moi_picture_fit(const unsigned char *, int, int, unsigned char *, int, int, int);

static int generate(const char *file, int w, int h, int kind) {
    unsigned char *pixels = malloc(4*w*h);
    FILE *f = fopen(file,"wb");
    if (!pixels || !f) return 1;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            unsigned char *p = pixels+4*(y*w+x);
            p[0] = x/8; p[1] = y/8; p[2] = ((x^y)%256)/2; p[3] = 255;
        }
    }
    if (kind == 1 || kind == 5) {
        png_structp p = png_create_write_struct(PNG_LIBPNG_VER_STRING,NULL,NULL,NULL);
        png_infop info = png_create_info_struct(p);
        if (!info) return 1;
        if (setjmp(png_jmpbuf(p))) return 1;
        png_init_io(p,f);
        png_set_IHDR(p,info,w,h,8,PNG_COLOR_TYPE_RGBA,kind == 5,0,0);
        png_write_info(p,info);
        int passes = png_set_interlace_handling(p);
        for (int pass = 0; pass < passes; ++pass)
            for (int y = 0; y < h; ++y) png_write_row(p,pixels+4*w*y);
        png_write_end(p,info);
        png_destroy_write_struct(&p,&info);
    } else if (kind == 2 || kind == 4) {
        struct jpeg_compress_struct c;
        struct jpeg_error_mgr error;
        c.err = jpeg_std_error(&error);
        jpeg_create_compress(&c);
        jpeg_stdio_dest(&c,f);
        c.image_width = w; c.image_height = h;
        c.input_components = 4; c.in_color_space = JCS_EXT_RGBA;
        jpeg_set_defaults(&c);
        jpeg_set_quality(&c,90,TRUE);
        if (kind == 4) jpeg_simple_progression(&c);
        jpeg_start_compress(&c,TRUE);
        while (c.next_scanline < c.image_height) {
            unsigned char *row = pixels + 4*w*c.next_scanline;
            jpeg_write_scanlines(&c,&row,1);
        }
        jpeg_finish_compress(&c);
        jpeg_destroy_compress(&c);
    } else {
        unsigned char *data = NULL;
        size_t len = WebPEncodeRGBA(pixels,w,h,4*w,90,&data);
        if (!len || fwrite(data,1,len,f) != len) return 1;
        WebPFree(data);
    }
    free(pixels);
    return fclose(f) != 0;
}
int main(int argc, char **argv) {
    if (argc != 2) return 1;
    if (!strcmp(argv[1],"generate"))
        return generate("screen.png",1440,2960,1) || generate("photo.jpg",4000,3000,2) ||
            generate("photo.webp",4000,3000,3) || generate("progressive.jpg",4000,3000,4) ||
            generate("interlaced.png",1440,2960,5);
    int info[3];
    size_t initial = peak();
    FILE *f = fopen(argv[1],"rb");
    if (!f || fseek(f,0,SEEK_END)) return 1;
    long n = ftell(f);
    if (n <= 0 || n > 16777216) return 2;
    rewind(f);
    unsigned char *data = malloc(n);
    if (!data || fread(data,1,n,f) != (size_t)n) return 3;
    fclose(f);
    int kind = moi_picture_probe(data,n,16777216,info);
    if (kind < 1 || moi_picture_probe(data,n,2097152,info) != -3) return 4;
    int w = 400, h = info[1]*w/info[0];
    unsigned char *dst = malloc(w*h*4);
    if (!dst) return 5;
    clock_t start = clock();
    for (int i = 0; i < 5; ++i) {
        if (moi_picture_fit(data,n,16777216,dst,w*h*4,w,h) != kind) return 6;
    }
    double ms = 200.0 * (clock()-start)/CLOCKS_PER_SEC;
    printf("%s %dx%d -> %dx%d, %ld bytes, peak %zu bytes (initial %zu), %.2f ms/decode\n",
           argv[1],info[0],info[1],w,h,n,peak(),initial,ms);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            int sx = (2*x+1)*info[0]/(2*w), sy = (2*y+1)*info[1]/(2*h);
            unsigned char *p = dst+4*(y*w+x);
            if (p[3] != 255 || (kind == 1 && (p[0] != (unsigned char)(sx/8) ||
                p[1] != (unsigned char)(sy/8) || p[2] != ((sx^sy)%256)/2))) return 7;
        }
    }
    free(data);
    free(dst);
    return 0;
}
