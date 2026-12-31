---
title: 'Hash quality record'
description: 'Recall by copy edit at a fixed false-accept rate, same-listing viewpoint recall and secondary metrics on photographic and synthetic corpora.'
---

# Hash quality record

Regenerate the checked-in report with `make quality`. The [machine-readable record](quality.json)
has sample counts, algorithm revisions, decoder commits and unrounded metrics.

| Run | Conditions |
|---|---|
| Date (UTC) | 2026-12-31 |
| Machine | Apple M3 Pro (11 logical cores), macOS arm64 27.2.1 |
| Library source | `f97ed61a8d996f79df9ed4fff4d01b6a5bfe6793` |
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
| dHash | bits that differ | ≤ `10` | 0.096% | 88.600% (2,658/3,000) | 2.857% (10/350) |
| pHash | bits that differ | ≤ `13` | 0.077% | 91.000% (2,730/3,000) | 2.571% (9/350) |
| wHash | bits that differ | ≤ `3` | 0.053% | 80.767% (2,423/3,000) | 2.857% (10/350) |
| mHash | bits that differ | ≤ `115` | 0.098% | 71.933% (2,158/3,000) | 2.857% (10/350) |
| BMH | bits that differ | ≤ `23` | 0.093% | 87.000% (2,610/3,000) | 3.429% (12/350) |
| Radial | peak correlation | ≥ `0.9245620672093853` | 0.100% | 90.733% (2,722/3,000) | 3.143% (11/350) |
| ColorHash | histogram intersection | ≥ `0.9622641509433963` | 0.096% | 53.567% (1,607/3,000) | 4.857% (17/350) |
| ColorMoments | L2 distance, channel levels | ≤ `5.668333519017074` | 0.100% | 67.367% (2,021/3,000) | 8.000% (28/350) |

### Recall by edit at FAR ≤ 10⁻³

| Moderate edit | Strength | aHash | dHash | pHash | wHash | mHash | BMH | Radial | ColorHash | ColorMoments |
|---|---|---|---|---|---|---|---|---|---|---|
| JPEG quality | 50 (quality) | 100.000% | 100.000% | 100.000% | 100.000% | 96.500% | 100.000% | 100.000% | 69.500% | 94.500% |
| Downscale | 0.5 (scale) | 100.000% | 100.000% | 100.000% | 100.000% | 100.000% | 100.000% | 100.000% | 87.500% | 96.000% |
| Rotation | 2 (degrees) | 86.500% | 98.500% | 99.500% | 70.000% | 0.500% | 100.000% | 85.000% | 98.500% | 99.500% |
| Brightness | 1.15 (factor) | 99.500% | 99.500% | 100.000% | 97.500% | 99.000% | 99.500% | 100.000% | 5.000% | 3.500% |
| Contrast | 1.15 (factor) | 100.000% | 100.000% | 100.000% | 100.000% | 98.000% | 100.000% | 100.000% | 16.500% | 26.500% |
| Gamma | 1.2 (exponent) | 97.000% | 100.000% | 100.000% | 98.500% | 99.000% | 100.000% | 100.000% | 8.000% | 18.000% |
| Gaussian blur | 1 (radius, px) | 100.000% | 100.000% | 100.000% | 99.500% | 100.000% | 100.000% | 100.000% | 67.000% | 85.500% |
| Noise | 5 (σ, gray levels) | 100.000% | 100.000% | 100.000% | 100.000% | 90.500% | 100.000% | 100.000% | 17.500% | 98.500% |
| Crop | 5 (border removed, %) | 64.000% | 99.000% | 100.000% | 48.000% | 1.500% | 93.500% | 99.500% | 84.500% | 88.500% |
| Overlay text | 4 (text height, % of the picture) | 97.000% | 100.000% | 100.000% | 94.000% | 100.000% | 100.000% | 98.500% | 100.000% | 98.500% |
| Border | 5 (border added, %) | 4.000% | 16.000% | 35.500% | 4.500% | 0.000% | 10.000% | 55.000% | 0.000% | 1.000% |
| Screenshot | 0.5 (scale) | 0.000% | 16.000% | 30.000% | 0.500% | 0.000% | 2.000% | 34.500% | 0.000% | 12.500% |
| Aspect change | 0.9 (width factor) | 100.000% | 100.000% | 100.000% | 100.000% | 100.000% | 100.000% | 88.500% | 99.500% | 100.000% |
| WebP quality | 75 (quality) | 100.000% | 100.000% | 100.000% | 99.500% | 97.000% | 100.000% | 100.000% | 89.500% | 95.000% |
| AVIF quality | 50 (quality) | 100.000% | 100.000% | 100.000% | 99.500% | 97.000% | 100.000% | 100.000% | 60.500% | 93.000% |

### Secondary photo metrics

| Algorithm | d′ | Threshold at 95% recall | FAR at 90% | FAR at 95% | FAR at 99% | At distance 0 | Within 2 bits | Eligible negatives |
|---|---|---|---|---|---|---|---|---|
| aHash | 3.314 | `20.0` | 3.137% | 16.236% | 64.963% | 33 | 87 | 227,035/227,035 |
| dHash | 5.044 | `16.0` | 0.163% | 0.670% | 7.150% | 3 | 10 | 227,035/227,035 |
| pHash | 5.698 | `16.0` | 0.064% | 0.210% | 1.307% | 3 | 10 | 227,035/227,035 |
| wHash | 3.224 | `20.0` | 4.897% | 17.991% | 66.447% | 41 | 110 | 227,035/227,035 |
| mHash | 2.443 | `293.0` | 39.309% | 77.687% | 98.206% | 0 | 0 | 227,035/227,035 |
| BMH | 4.146 | `59.0` | 0.578% | 2.911% | 15.464% | 7 | 16 | 227,035/227,035 |
| Radial | 4.575 | `0.8625844573553684` | 0.081% | 0.493% | 14.858% | 0 | — | 227,035/227,035 |
| ColorHash | 3.734 | `0.8135964093410902` | 1.325% | 1.635% | 8.743% | 1 | — | 227,035/227,035 |
| ColorMoments | 3.221 | `22.180019095355` | 0.973% | 2.996% | 11.336% | 0 | — | 227,035/227,035 |

## Synthetic corpus

These 24 generated originals exercise the hashes on structured and
degenerate inputs. The negative pool contains all pairs of distinct originals.

| Algorithm | d′ | Threshold at 95% recall | FAR at 90% | FAR at 95% | FAR at 99% | At distance 0 | Within 2 bits | Eligible negatives | All-zero digests |
|---|---|---|---|---|---|---|---|---|---|
| aHash | 2.982 | `30.0` | 7.971% | 34.420% | 97.826% | 5 | 5 | 276/276 | 0/24 |
| dHash | 3.157 | `24.0` | 7.246% | 14.855% | 48.188% | 1 | 2 | 276/276 | 1/24 |
| pHash | 2.587 | `24.0` | 14.493% | 25.000% | 81.159% | 4 | 4 | 276/276 | 0/24 |
| wHash | 3.114 | `32.0` | 3.623% | 76.449% | 97.101% | 5 | 5 | 276/276 | 2/24 |
| mHash | 2.518 | `278.0` | 6.159% | 23.913% | 94.928% | 0 | 0 | 276/276 | 0/24 |
| BMH | 3.972 | `86.0` | 2.536% | 6.884% | 68.478% | 3 | 3 | 276/276 | 0/24 |
| Radial | 2.719 | `0.5596035782343671` | 5.435% | 34.058% | 60.870% | 0 | — | 276/276 | 0/24 |
| ColorHash | 3.753 | `0.6073131955484896` | 4.348% | 6.159% | 34.783% | 3 | — | 276/276 | 0/24 |
| ColorMoments | 2.800 | `43.844998701480336` | 5.072% | 6.522% | 11.957% | 3 | — | 276/276 | 0/24 |
