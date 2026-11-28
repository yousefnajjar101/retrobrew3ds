#include "imgutil.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "stb_image.h"
#include "stb_image_write.h"

#define MAX_PIXELS (2600 * 1600) /* decoded RGBA must fit in RAM comfortably */

void img_safe_name(const char *id, char *out, size_t n) {
    size_t i = 0;
    for (; id[i] && i + 1 < n; i++) {
        char c = id[i];
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || c == '-' || c == '_';
        out[i] = ok ? c : '_';
    }
    out[i] = 0;
}

bool img_read_file(const char *path, size_t max_bytes, unsigned char **out, size_t *len) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n <= 0 || (size_t)n > max_bytes) { fclose(f); return false; }
    unsigned char *b = (unsigned char *)malloc((size_t)n);
    if (!b) { fclose(f); return false; }
    size_t got = fread(b, 1, (size_t)n, f);
    fclose(f);
    if (got != (size_t)n) { free(b); return false; }
    *out = b;
    *len = got;
    return true;
}

u8 *img_decode_fit(const unsigned char *data, size_t len, int maxw, int maxh, int *ow, int *oh) {
    int w, h, comp;
    if (len > 0x7fffffff || !stbi_info_from_memory(data, (int)len, &w, &h, &comp)) return NULL;
    if ((long long)w * h > MAX_PIXELS) return NULL;
    u8 *src = stbi_load_from_memory(data, (int)len, &w, &h, &comp, 4);
    if (!src) return NULL;

    float s = fminf((float)maxw / w, (float)maxh / h);
    if (s >= 1.0f) { *ow = w; *oh = h; return src; }

    int nw = (int)(w * s + 0.5f), nh = (int)(h * s + 0.5f);
    if (nw < 1) nw = 1;
    if (nh < 1) nh = 1;
    u8 *dst = (u8 *)malloc((size_t)nw * nh * 4);
    if (!dst) { stbi_image_free(src); return NULL; }
    for (int dy = 0; dy < nh; dy++) {
        int y0 = dy * h / nh, y1 = (dy + 1) * h / nh;
        if (y1 <= y0) y1 = y0 + 1;
        for (int dx = 0; dx < nw; dx++) {
            int x0 = dx * w / nw, x1 = (dx + 1) * w / nw;
            if (x1 <= x0) x1 = x0 + 1;
            u32 r = 0, g = 0, b = 0, a = 0, n = 0;
            for (int y = y0; y < y1; y++) {
                const u8 *p = src + ((size_t)y * w + x0) * 4;
                for (int x = x0; x < x1; x++, p += 4) {
                    r += p[0]; g += p[1]; b += p[2]; a += p[3]; n++;
                }
            }
            u8 *q = dst + ((size_t)dy * nw + dx) * 4;
            q[0] = (u8)(r / n); q[1] = (u8)(g / n); q[2] = (u8)(b / n); q[3] = (u8)(a / n);
        }
    }
    stbi_image_free(src);
    *ow = nw;
    *oh = nh;
    return dst;
}

void img_save_png(const char *path, const u8 *px, int w, int h) {
    char tmp[200];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    if (stbi_write_png(tmp, w, h, 4, px, w * 4)) {
        remove(path);
        if (rename(tmp, path) != 0) remove(tmp);
    } else {
        remove(tmp);
    }
}
