// Замер декодирования на НАСТОЯЩЕМ кадре с камеры YI M1.
// Синтетические полосы сжимаются лучше реального изображения, поэтому
// цифры на них оптимистичны. Здесь берётся кадр, снятый с камеры.
#include <turbojpeg.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <algorithm>

int main(int argc, char **argv) {
    const char *path = argc > 1 ? argv[1] : "real.jpg";
    FILE *f = fopen(path, "rb");
    if (!f) { printf("нет файла %s\n", path); return 1; }
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    std::vector<unsigned char> jpg(sz);
    if (fread(jpg.data(), 1, sz, f) != (size_t)sz) { printf("ошибка чтения\n"); return 1; }
    fclose(f);

    tjhandle h = tjInitDecompress();
    int w, hh, subsamp, cs;
    tjDecompressHeader3(h, jpg.data(), sz, &w, &hh, &subsamp, &cs);
    printf("кадр: %dx%d, %ld байт\n\n", w, hh, sz);

    struct Variant { const char *name; int fmt; int flags; };
    Variant vars[] = {
        { "RGBA, точный DCT",  TJPF_RGBA, 0 },
        { "RGBA, быстрый DCT", TJPF_RGBA, TJFLAG_FASTDCT },
        { "RGB,  быстрый DCT", TJPF_RGB,  TJFLAG_FASTDCT },
    };

    for (auto &v : vars) {
        std::vector<unsigned char> out((size_t)w * hh * tjPixelSize[v.fmt]);
        // прогрев
        for (int i = 0; i < 10; i++)
            tjDecompress2(h, jpg.data(), sz, out.data(), w, 0, hh, v.fmt, v.flags);

        std::vector<double> t;
        for (int i = 0; i < 200; i++) {
            auto a = std::chrono::steady_clock::now();
            tjDecompress2(h, jpg.data(), sz, out.data(), w, 0, hh, v.fmt, v.flags);
            auto b = std::chrono::steady_clock::now();
            t.push_back(std::chrono::duration<double, std::milli>(b - a).count());
        }
        std::sort(t.begin(), t.end());
        double mean = 0; for (double x : t) mean += x; mean /= t.size();
        printf("%-20s  среднее %6.2f мс (%4.1f%% бюджета)  медиана %6.2f  худшее %6.2f\n",
               v.name, mean, mean / 33.0 * 100, t[t.size()/2], t.back());
    }
    tjDestroy(h);
    printf("\nбюджет на кадр при 30 к/с: 33.3 мс\n");
    return 0;
}
