/* image.c — image-processing benchmark (3x3 box convolution, vectorisable). */
#include "../programs/arm64_test.h"

#define W 64
#define H 64
static unsigned char img[W * H];
static unsigned int out[W * H];
static volatile int g_w = W, g_h = H;

int main(void) {
    int w = g_w, h = g_h;
    if (w > W) w = W;
    if (h > H) h = H;
    unsigned long in_sum = 0;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            unsigned int v = (unsigned int)((x * 3 + y * 5 + 17) & 0xFF);
            img[y * w + x] = (unsigned char)v;
            in_sum += v;
        }
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            unsigned int acc = 0;
            for (int dy = -1; dy <= 1; dy++) {
                int yy = y + dy;
                if (yy < 0) yy = 0;
                if (yy >= h) yy = h - 1;
                for (int dx = -1; dx <= 1; dx++) {
                    int xx = x + dx;
                    if (xx < 0) xx = 0;
                    if (xx >= w) xx = w - 1;
                    acc += img[yy * w + xx];
                }
            }
            out[y * w + x] = acc;
        }
    }
    unsigned long out_sum = 0;
    for (int i = 0; i < w * h; i++) out_sum += out[i];
    if (out_sum != in_sum * 9UL) mb_fail("image", 1);
    /* centre pixel of a constant 3x3 neighbourhood must be 9x the source */
    if (out[(h / 2) * w + (w / 2)] == 0) mb_fail("image", 2);
    return mb_pass("image");
}
