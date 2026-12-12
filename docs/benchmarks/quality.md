---
title: 'Hash quality record'
description: 'Recall by copy edit at a fixed false-accept rate, same-listing viewpoint recall and secondary metrics on photographic and synthetic corpora.'
---

# Hash quality record

Regenerate the checked-in report with `make quality`. The [machine-readable record](quality.json)
has sample counts, algorithm revisions, decoder commits and unrounded metrics.

| Run | Conditions |
|---|---|
| Date (UTC) | 2026-12-12 |
| Machine | Apple M3 Pro (11 logical cores), macOS arm64 27.2.1 |
| Library source | `efea9bf7659d2e8a9a54a5a4a78edb29798a12ac` |
| Library build | `version=2.0.3 jpeg=libjpeg-turbo png=libpng webp=libwebp zlib=zlib-ng threads=on simd=neon mock=off` |
| Compiler | Apple LLVM 21.0.0 (clang-2100.4.1.1) |
| Python packages | Python 3.14.7, Pillow 12.3.0, NumPy 2.5.3 |
| Pillow codecs | jpg 6.2, webp 1.6.0, avif 1.4.2 |
| Commons mirror commit | `c625fbedd46f3303c3f4278d6e20969de369b522` (200 images) |
| ABO mirror commit | `8969aa7af09b3e400395669ae35d3936fb446a90` (475 images) |

## Method

Each Commons original is paired with each moderate edit at the strength shown in the
table. The same edits, pixel preparation and comparison functions drive the site's
algorithm charts. The cutoff uses both photo corpora and accepts at most one in 1,000
comparable negatives. Tied values enter together. A dash in the cutoff column means
the admissible rule accepts no matches. Recall counts every attempted positive pair
and treats refused comparisons as misses. FAR uses the eligible negative pairs.

The secondary metrics use comparable pairs for both classes. Distance zero is the
metric's exact match score (similarity 1 or distance 0). The two-bit collision count
applies to Hamming metrics. All-zero counts use the digest bytes of each synthetic original.

## Photographs

The negative pool contains 227,035
attempted pairs (19,900 within Commons, 95,000 across
corpora and 112,135 within ABO). The 350
same-listing ABO pairs form the separate viewpoint scenario. Another
90 pairs from different listings of the same model are excluded.

### Operating point at FAR ≤ 10⁻³

| Algorithm | Metric | Cutoff | Observed FAR | Moderate copies | Same-listing views |
|---|---|---|---|---|---|
| aHash | bits that differ | ≤ `3` | 0.059% | 83.200% (2,496/3,000) | 3.429% (12/350) |
| dHash | bits that differ | ≤ `6` | 0.081% | 84.467% (2,534/3,000) | 3.143% (11/350) |
| pHash | bits that differ | ≤ `13` | 0.077% | 91.000% (2,730/3,000) | 2.571% (9/350) |
| wHash | bits that differ | ≤ `3` | 0.052% | 80.633% (2,419/3,000) | 2.857% (10/350) |
| mHash | bits that differ | ≤ `114` | 0.096% | 71.867% (2,156/3,000) | 2.857% (10/350) |
| BMH | bits that differ | ≤ `20` | 0.100% | 82.600% (2,478/3,000) | 3.143% (11/350) |
| Radial | peak correlation | ≥ `0.9245620672093853` | 0.100% | 90.733% (2,722/3,000) | 3.143% (11/350) |
| ColorHash | histogram intersection | ≥ `0.9622641509433963` | 0.096% | 53.567% (1,607/3,000) | 4.857% (17/350) |
| ColorMoments | L2 distance, channel levels | ≤ `11.875390618575457` | 0.100% | 62.533% (1,876/3,000) | 8.000% (28/350) |

### Recall by edit at FAR ≤ 10⁻³

| Moderate edit | Strength | aHash | dHash | pHash | wHash | mHash | BMH | Radial | ColorHash | ColorMoments |
|---|---|---|---|---|---|---|---|---|---|---|
| JPEG quality | 50 (quality) | 100.000% | 100.000% | 100.000% | 100.000% | 96.500% | 99.500% | 100.000% | 69.500% | 97.500% |
| Downscale | 0.5 (scale) | 100.000% | 100.000% | 100.000% | 100.000% | 100.000% | 100.000% | 100.000% | 87.500% | 85.000% |
| Rotation | 2 (degrees) | 86.500% | 75.500% | 99.500% | 68.500% | 0.500% | 79.500% | 85.000% | 98.500% | 98.500% |
| Brightness | 1.15 (factor) | 99.500% | 98.000% | 100.000% | 97.500% | 98.500% | 98.500% | 100.000% | 5.000% | 0.500% |
| Contrast | 1.15 (factor) | 100.000% | 99.500% | 100.000% | 100.000% | 98.000% | 99.500% | 100.000% | 16.500% | 5.500% |
| Gamma | 1.2 (exponent) | 97.000% | 99.500% | 100.000% | 98.500% | 98.500% | 100.000% | 100.000% | 8.000% | 1.000% |
| Gaussian blur | 1 (radius, px) | 100.000% | 100.000% | 100.000% | 99.500% | 100.000% | 99.500% | 100.000% | 67.000% | 63.500% |
| Noise | 5 (σ, gray levels) | 100.000% | 99.500% | 100.000% | 100.000% | 90.500% | 100.000% | 100.000% | 17.500% | 100.000% |
| Crop | 5 (border removed, %) | 64.000% | 79.000% | 100.000% | 48.000% | 1.500% | 60.500% | 99.500% | 84.500% | 89.000% |
| Overlay text | 4 (text height, % of the picture) | 97.000% | 100.000% | 100.000% | 93.500% | 100.000% | 99.500% | 98.500% | 100.000% | 95.000% |
| Border | 5 (border added, %) | 4.000% | 8.500% | 35.500% | 4.500% | 0.000% | 2.500% | 55.000% | 0.000% | 0.000% |
| Screenshot | 0.5 (scale) | 0.000% | 7.500% | 30.000% | 0.500% | 0.000% | 0.500% | 34.500% | 0.000% | 4.500% |
| Aspect change | 0.9 (width factor) | 100.000% | 100.000% | 100.000% | 100.000% | 100.000% | 100.000% | 88.500% | 99.500% | 100.000% |
| WebP quality | 75 (quality) | 100.000% | 100.000% | 100.000% | 99.500% | 97.000% | 99.500% | 100.000% | 89.500% | 99.500% |
| AVIF quality | 50 (quality) | 100.000% | 100.000% | 100.000% | 99.500% | 97.000% | 100.000% | 100.000% | 60.500% | 98.500% |

### Secondary photo metrics

| Algorithm | d′ | Threshold at 95% recall | FAR at 90% | FAR at 95% | FAR at 99% | At distance 0 | Within 2 bits | Eligible negatives |
|---|---|---|---|---|---|---|---|---|
| aHash | 3.314 | `20.0` | 3.137% | 16.236% | 64.963% | 33 | 87 | 227,035/227,035 |
| dHash | 4.424 | `15.0` | 0.526% | 2.195% | 9.503% | 6 | 32 | 227,035/227,035 |
| pHash | 5.698 | `16.0` | 0.064% | 0.210% | 1.307% | 3 | 10 | 227,035/227,035 |
| wHash | 3.223 | `20.0` | 4.918% | 18.071% | 66.536% | 41 | 110 | 227,035/227,035 |
| mHash | 2.442 | `293.0` | 40.876% | 77.499% | 98.146% | 0 | 0 | 227,035/227,035 |
| BMH | 3.817 | `72.0` | 1.768% | 6.953% | 44.845% | 42 | 60 | 227,035/227,035 |
| Radial | 4.575 | `0.8625844573553684` | 0.081% | 0.493% | 14.858% | 0 | — | 227,035/227,035 |
| ColorHash | 3.734 | `0.8135964093410902` | 1.325% | 1.635% | 8.743% | 1 | — | 227,035/227,035 |
| ColorMoments | 2.525 | `72.83799681002269` | 4.794% | 11.186% | 28.944% | 0 | — | 227,035/227,035 |

## Synthetic corpus

These 24 generated originals exercise the hashes on structured and
degenerate inputs. The negative pool contains all pairs of distinct originals.

| Algorithm | d′ | Threshold at 95% recall | FAR at 90% | FAR at 95% | FAR at 99% | At distance 0 | Within 2 bits | Eligible negatives | All-zero digests |
|---|---|---|---|---|---|---|---|---|---|
| aHash | 2.982 | `30.0` | 7.971% | 34.420% | 97.826% | 5 | 5 | 276/276 | 0/24 |
| dHash | 3.344 | `18.0` | 7.609% | 12.681% | 18.841% | 2 | 2 | 276/276 | 0/24 |
| pHash | 2.587 | `24.0` | 14.493% | 25.000% | 81.159% | 4 | 4 | 276/276 | 0/24 |
| wHash | 3.045 | `32.0` | 3.623% | 76.449% | 97.464% | 5 | 5 | 276/276 | 2/24 |
| mHash | 2.486 | `281.0` | 6.884% | 26.812% | 96.014% | 0 | 0 | 276/276 | 0/24 |
| BMH | 4.250 | `81.0` | 2.536% | 3.986% | 77.899% | 2 | 4 | 276/276 | 0/24 |
| Radial | 2.719 | `0.5596035782343671` | 5.435% | 34.058% | 60.870% | 0 | — | 276/276 | 0/24 |
| ColorHash | 3.753 | `0.6073131955484896` | 4.348% | 6.159% | 34.783% | 3 | — | 276/276 | 0/24 |
| ColorMoments | 1.973 | `86.10678000875751` | 15.217% | 42.029% | 75.000% | 3 | — | 276/276 | 0/24 |
