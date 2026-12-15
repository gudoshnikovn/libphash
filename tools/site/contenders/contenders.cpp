// contenders: the native libraries the site compares libphash with, each with its default
// parameters, its own decoder and its own comparison (tools/site/measure/libraries.py).
//
//   contenders measure <reference> <file>...  one JSON line per file: each contender's
//                                             comparison of the file with the reference
//   contenders pairs <file>...                one JSON line per pair i < j ("a", "b" and
//                                             each contender's comparison)
//   contenders time <file>                    each contender's time from the file to its
//                                             hash, libphash's nine hashes included, as one
//                                             JSON object
//
// A comparison the library refuses, or a file it cannot hash, is null. Built against the
// pinned versions by build.sh.
#include <libphash.h>
#include <pHash.h>

#include <opencv2/core.hpp>
#include <opencv2/core/utility.hpp>
#include <opencv2/img_hash.hpp>
#include <opencv2/imgcodecs.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace {

struct Hash {
    bool ok = false;
    cv::Mat mat;                // OpenCV
    std::vector<uint8_t> bytes; // pHash
};

struct Contender {
    std::string key;
    std::function<Hash(const char *)> compute;
    std::function<double(const Hash &, const Hash &)> compare; // NaN: refused
};

Contender opencv(const char *key, cv::Ptr<cv::img_hash::ImgHashBase> hasher) {
    return {key,
            [hasher](const char *path) {
                Hash h;
                cv::Mat image = cv::imread(path);
                if (!image.empty()) {
                    hasher->compute(image, h.mat);
                    h.ok = true;
                }
                return h;
            },
            [hasher](const Hash &a, const Hash &b) { return hasher->compare(a.mat, b.mat); }};
}

std::vector<Contender> contenders() {
    using namespace cv::img_hash;
    std::vector<Contender> out = {
        opencv("opencv/ahash", AverageHash::create()),
        opencv("opencv/phash", PHash::create()),
        opencv("opencv/bmh", BlockMeanHash::create()),
        opencv("opencv/mhash", MarrHildrethHash::create()),
        opencv("opencv/radial", RadialVarianceHash::create()),
        opencv("opencv/color_moments", ColorMomentHash::create()),
    };
    out.push_back({"phash/phash",
                   [](const char *path) {
                       Hash h;
                       ulong64 v = 0;
                       if (ph_dct_imagehash(path, v) == 0) {
                           h.bytes.resize(sizeof v);
                           std::memcpy(h.bytes.data(), &v, sizeof v);
                           h.ok = true;
                       }
                       return h;
                   },
                   [](const Hash &a, const Hash &b) {
                       ulong64 x, y;
                       std::memcpy(&x, a.bytes.data(), sizeof x);
                       std::memcpy(&y, b.bytes.data(), sizeof y);
                       return (double)ph_hamming_distance(x, y);
                   }});
    out.push_back({"phash/mhash",
                   [](const char *path) {
                       Hash h;
                       int n = 0;
                       uint8_t *v = ph_mh_imagehash(path, n);
                       if (v != nullptr) {
                           h.bytes.assign(v, v + n);
                           h.ok = true;
                           free(v);
                       }
                       return h;
                   },
                   [](const Hash &a, const Hash &b) {
                       // ph_hammingdistance2() is the share of bits that differ.
                       auto *x = const_cast<uint8_t *>(a.bytes.data());
                       auto *y = const_cast<uint8_t *>(b.bytes.data());
                       int n = (int)a.bytes.size();
                       return std::round(ph_hammingdistance2(x, n, y, n) * n * 8);
                   }});
    out.push_back({"phash/radial",
                   [](const char *path) {
                       Hash h;
                       Digest d = {};
                       if (ph_image_digest(path, 1.0, 1.0, d) == 0) {
                           h.bytes.assign(d.coeffs, d.coeffs + d.size);
                           h.ok = true;
                       }
                       free(d.coeffs);
                       return h;
                   },
                   [](const Hash &a, const Hash &b) {
                       Digest x = {nullptr, const_cast<uint8_t *>(a.bytes.data()), (int)a.bytes.size()};
                       Digest y = {nullptr, const_cast<uint8_t *>(b.bytes.data()), (int)b.bytes.size()};
                       double pcc = 0;
                       return ph_crosscorr(x, y, pcc) < 0 ? NAN : pcc;
                   }});
    return out;
}

void value(const char *key, double v) {
    if (std::isfinite(v)) {
        std::printf(", \"%s\": %.17g", key, v);
    } else {
        std::printf(", \"%s\": null", key);
    }
}

double compare(const Contender &c, const Hash &a, const Hash &b) {
    return a.ok && b.ok ? c.compare(a, b) : NAN;
}

int mode_measure(int argc, char **argv) {
    auto all = contenders();
    std::vector<Hash> refs;
    for (auto &c : all) {
        refs.push_back(c.compute(argv[0]));
    }
    for (int i = 1; i < argc; i++) {
        std::printf("{\"file\": \"%s\"", argv[i]);
        for (size_t k = 0; k < all.size(); k++) {
            value(all[k].key.c_str(), compare(all[k], refs[k], all[k].compute(argv[i])));
        }
        std::printf("}\n");
    }
    return 0;
}

int mode_pairs(int argc, char **argv) {
    auto all = contenders();
    std::vector<std::vector<Hash>> hashes(all.size());
    for (size_t k = 0; k < all.size(); k++) {
        for (int i = 0; i < argc; i++) {
            hashes[k].push_back(all[k].compute(argv[i]));
        }
    }
    for (int i = 0; i < argc; i++) {
        for (int j = i + 1; j < argc; j++) {
            std::printf("{\"a\": %d, \"b\": %d", i, j);
            for (size_t k = 0; k < all.size(); k++) {
                value(all[k].key.c_str(), compare(all[k], hashes[k][i], hashes[k][j]));
            }
            std::printf("}\n");
        }
    }
    return 0;
}

// --8<-- [start:time]
// One warm-up run, then at least 5 runs and 1 second, at most 300: the rules of the
// site's own times (tools/site/stages/timing.c). Each run reads the file, decodes it and
// hashes it, as a program that hashes files does.
void time_case(const char *key, const std::function<bool()> &run, bool &first) {
    std::vector<double> ms;
    double total = 0;
    for (int k = -1; k < 300; k++) {
        auto t0 = std::chrono::steady_clock::now();
        if (!run()) {
            std::fprintf(stderr, "contenders: %s failed\n", key);
            std::exit(1);
        }
        double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        if (k >= 0) {
            ms.push_back(t * 1e3);
            total += t;
            if (ms.size() >= 5 && total >= 1.0) {
                break;
            }
        }
    }
    std::sort(ms.begin(), ms.end());
    std::printf("%s\"%s\": {\"min_ms\": %.6g, \"median_ms\": %.6g, \"runs\": %zu}", first ? "" : ", ",
                key, ms[0], ms[ms.size() / 2], ms.size());
    first = false;
}

int mode_time(const char *path) {
    cv::setNumThreads(1); // one thread, as libphash hashes one image
    std::printf("{");
    bool first = true;
    ph_context_t *ctx = nullptr;
    if (ph_create(&ctx) != PH_SUCCESS) {
        return 1;
    }
    for (int a = PH_ALGO_AHASH; a <= PH_ALGO_COLOR_MOMENTS; a++) {
        std::string key = std::string("libphash/") + ph_algorithm_name((ph_algorithm_t)a);
        time_case(key.c_str(), [&] {
            ph_digest_t d;
            return ph_load_from_file(ctx, path) == PH_SUCCESS &&
                   ph_compute_digest(ctx, (ph_algorithm_t)a, &d) == PH_SUCCESS;
        }, first);
    }
    ph_free(ctx);
    for (auto &c : contenders()) {
        time_case(c.key.c_str(), [&] { return c.compute(path).ok; }, first);
    }
    std::printf("}\n");
    return 0;
}
// --8<-- [end:time]

} // namespace

int main(int argc, char **argv) {
    if (argc >= 3 && std::strcmp(argv[1], "measure") == 0) {
        return mode_measure(argc - 2, argv + 2);
    }
    if (argc >= 2 && std::strcmp(argv[1], "pairs") == 0) {
        return mode_pairs(argc - 2, argv + 2);
    }
    if (argc == 3 && std::strcmp(argv[1], "time") == 0) {
        return mode_time(argv[2]);
    }
    if (argc == 2 && std::strcmp(argv[1], "versions") == 0) {
        std::printf("{\"opencv\": \"%s\", \"libphash\": \"%s\"}\n", CV_VERSION, ph_get_build_features()->description);
        return 0;
    }
    std::fprintf(stderr, "usage: contenders measure <reference> <file>... | pairs <file>... | "
                         "time <file> | versions\n");
    return 2;
}
