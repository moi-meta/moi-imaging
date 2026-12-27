#include <string.h>
typedef unsigned char Byte;
int moi_picture_info(const Byte*, int, int, int*);
int moi_picture_read(const Byte*, int, Byte*, int);
int moi_picture_probe(const Byte*, int, int, int*);
int moi_picture_fit(const Byte*, int, int, Byte*, int, int, int);
int moi_picture_write(const Byte*, int, int, int, int, Byte*, int);
int main(void) {
    Byte pixels[] = {255,10,20,255,40,90,120,128}, result[8], data[4096];
    int info[3];
    for (int kind = 1; kind <= 3; kind++) {
        int n = moi_picture_write(pixels,2,1,kind,100,data,sizeof data);
        if (n <= 0 || moi_picture_info(data,n,2,info) != kind || info[0] != 2 || info[1] != 1) return 1;
        if (moi_picture_info(data,n,1,info) || moi_picture_read(data,n,result,4)) return 2;
        if (!moi_picture_read(data,n,result,8)) return 3;
        if (kind != 2 && memcmp(pixels,result,8)) return 4;
        if (moi_picture_probe(data,n,2,info) != kind || moi_picture_probe(data,n,1,info) != -3) return 5;
        if (moi_picture_fit(data,n,2,result,8,2,1) != kind) return 6;
        if (kind != 2 && memcmp(pixels,result,8)) return 7;
        if (moi_picture_fit(data,n,2,result,7,2,1) >= 0 ||
            moi_picture_fit(data,n,2,result,8,1,2) >= 0 ||
            moi_picture_fit(data,n-2,2,result,8,2,1) >= 0 ||
            moi_picture_fit(data,n,1,result,4,1,1) != -3) return 8;
        if (moi_picture_fit(data,n,2,result,4,1,1) != kind) return 9;
        if (kind == 1 && memcmp(pixels+4,result,4)) return 10;
    }
    return 0;
}
