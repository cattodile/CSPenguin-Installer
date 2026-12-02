/* clip-image: pictures out of Clip Studio Paint's .clip files, for file managers and image viewers
 *     clip-image thumbnail FILE.clip OUT.png SIZE     from the preview that Clip Studio saved in the file
 *     clip-image export FILE.clip OUT.png             in full size, all layers put together
 *     clip-image check FILE.clip...                   the share that had to be taken from the preview */
#include "clipfile.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <new>
#include <png.h>
#include <string>

struct Picture { int w = 0, h = 0; std::vector<uint8_t> px; };

static bool read_png(const std::vector<uint8_t> &file, Picture &p)
{
    png_image i{};
    i.version = PNG_IMAGE_VERSION;
    if (file.empty() || !png_image_begin_read_from_memory(&i, file.data(), file.size())) return false;
    i.format = PNG_FORMAT_RGBA;
    p.w = i.width, p.h = i.height;
    p.px.resize(PNG_IMAGE_SIZE(i));
    return png_image_finish_read(&i, nullptr, p.px.data(), 0, nullptr);
}

static bool write_png(const char *name, const Picture &p)
{
    png_image i{};
    i.version = PNG_IMAGE_VERSION, i.width = p.w, i.height = p.h, i.format = PNG_FORMAT_RGBA, i.flags = PNG_IMAGE_FLAG_FAST;
    return png_image_write_to_file(&i, name, 0, p.px.data(), 0, nullptr);
}

static Picture smaller(const Picture &p, int size)
{
    double f = double(size) / std::max(p.w, p.h);
    if (f >= 1) return p;
    Picture o;
    o.w = std::max(1, int(p.w * f + .5)), o.h = std::max(1, int(p.h * f + .5));
    o.px.resize(size_t(o.w) * o.h * 4);
    for (int y = 0; y < o.h; y++)
        for (int x = 0; x < o.w; x++) {                 // mean of the points it covers
            int x0 = int(int64_t(x) * p.w / o.w), x1 = std::max(x0 + 1, int(int64_t(x + 1) * p.w / o.w)), y0 = int(int64_t(y) * p.h / o.h), y1 = std::max(y0 + 1, int(int64_t(y + 1) * p.h / o.h));
            int64_t s[3] = {}, a = 0, n = int64_t(x1 - x0) * (y1 - y0);
            for (int j = y0; j < y1; j++)
                for (int i = x0; i < x1; i++) {
                    const uint8_t *q = &p.px[(size_t(j) * p.w + i) * 4];
                    for (int c = 0; c < 3; c++) s[c] += q[c] * q[3];
                    a += q[3];
                }
            uint8_t *q = &o.px[(size_t(y) * o.w + x) * 4];
            for (int c = 0; c < 3; c++) q[c] = uint8_t(a ? (s[c] + a / 2) / a : 0);
            q[3] = uint8_t((a + n / 2) / n);
        }
    return o;
}

static int run(int argc, char **argv)
{
    std::string what = argc > 2 ? argv[1] : "";
    if (what == "check") {
        for (int i = 2; i < argc; i++) {
            auto begin = std::chrono::steady_clock::now();
            auto c = ClipFile::open(argv[i]);
            if (!c) { printf("%s: not a .clip file\n", argv[i]); continue; }
            Picture full{c->width, c->height, std::vector<uint8_t>(size_t(c->width) * c->height * 4)}, small;
            c->render(full.px.data(), size_t(full.w) * 4);
            double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
            double d = read_png(c->preview, small) ? c->complete(full.px.data(), size_t(full.w) * 4, small.px.data(), size_t(small.w) * 4) : -1;
            printf("%.4f\t%.2f s\t%dx%d\t%s\t%s\n", d, s, c->width, c->height, c->why.c_str(), argv[i]);
            fflush(stdout);
        }
        return 0;
    }
    if ((what != "thumbnail" || argc != 5) && (what != "export" || argc != 4)) {
        fprintf(stderr, "clip-image thumbnail FILE.clip OUT.png SIZE\nclip-image export FILE.clip OUT.png\nclip-image check FILE.clip...\n");
        return 2;
    }
    int size = 0;
    for (const char *s = argc > 4 ? argv[4] : ""; *s >= '0' && *s <= '9' && size < 100000; s++) size = size * 10 + *s - '0';
    size = std::max(size, 1);
    auto c = ClipFile::open(argv[2]);
    Picture p;
    if (!c) { fprintf(stderr, "%s: not a .clip file\n", argv[2]); return 1; }
    bool have = read_png(c->preview, p);
    if (what == "export") {
        Picture full{c->width, c->height, std::vector<uint8_t>(size_t(c->width) * c->height * 4)};
        bool good = c->render(full.px.data(), size_t(full.w) * 4);
        double share = have ? c->complete(full.px.data(), size_t(full.w) * 4, p.px.data(), size_t(p.w) * 4) : 0;
        if (!good || share > 0) fprintf(stderr, "%s: %.1f %% from the smaller preview%s%s\n", argv[2], share * 100, good ? "" : ", ", c->why.c_str());
        p = std::move(full);
    } else if (!have) return 1;
    else p = smaller(p, size);
    if (!write_png(argv[3], p)) { fprintf(stderr, "%s: cannot be written\n", argv[3]); return 1; }
    return 0;
}

int main(int argc, char **argv)
{
    try { return run(argc, argv); }
    catch (const std::bad_alloc &) { fprintf(stderr, "the picture is too large for the memory\n"); return 1; }
}
