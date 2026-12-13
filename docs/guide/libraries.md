---
title: 'libphash compared with other perceptual hashing libraries'
description: 'Copies found at a fixed false-accept rate and time per hash: libphash beside imagehash, OpenCV img_hash, the original pHash and pdqhash, on one corpus.'
---

# Compared with other libraries

Several libraries compute hashes of the same families as libphash. This page measures
them side by side, on the photographs, edits and operating point of the
[hash quality record](../benchmarks/quality.md), so that a row for another library and a
row for libphash answer the same question: of the copies a search should find, how many
does it find while it accepts at most one pair of different pictures in a thousand. A
second table gives what each costs, from an image file to its hash.

The contenders:

| Library | Version | Hashes | Decodes with |
|---|---|---|---|
| [imagehash](https://github.com/JohannesBuchner/imagehash) | 4.3.2 | aHash, dHash, pHash, wHash, ColorHash | Pillow |
| [OpenCV img_hash](https://docs.opencv.org/5.x/d4/d93/group__img__hash.html) | 5.1.0 | aHash, pHash, BMH, mHash, Radial, ColorMoments | its own bundled decoders (`cv::imread`) |
| [pHash](https://github.com/aetilius/pHash), the original library | commit `e5bdad1` | pHash (DCT), mHash, Radial | CImg, through libjpeg and libpng |
| [pdqhash](https://github.com/faustomorales/pdqhash-python) | 0.2.9 | PDQ, Meta's 256-bit DCT hash | Pillow |

Each runs with its own default parameters and compares two hashes with its own
function: the bits that differ for a bit hash, the peak cross-correlation for Radial and
the L2 distance for ColorMoments. imagehash's ColorHash is a different algorithm from
libphash's under the same name: 14 hue and saturation bins of 3 bits, compared bit by bit.
The versions are pinned in `tools/site/contenders/`.

## Copies found at FAR ≤ 10⁻³

![Nine small panels, one per hash family, each placing every library's version of the hash by the share of copies it finds at a false-accept rate of one in a thousand against its time from a 20-megapixel JPEG to the hash, on a logarithmic axis; libphash is the highlighted point](../assets/generated/libraries/quality-cost.light.svg#only-light)
![Nine small panels, one per hash family, each placing every library's version of the hash by the share of copies it finds at a false-accept rate of one in a thousand against its time from a 20-megapixel JPEG to the hash, on a logarithmic axis; libphash is the highlighted point](../assets/generated/libraries/quality-cost.dark.svg#only-dark)

Higher is better, and further left is cheaper. In each panel, a point above and to the
left of libphash's would be a library that finds more copies for less time.

What the panels show, family by family:

- **pHash.** libphash and imagehash find the same copies: both reduce to 32×32 and keep
  the 8×8 lowest frequencies of the DCT. OpenCV's and the original pHash find fewer, and
  lose them on rotation and crop. pdqhash's PDQ, a 256-bit hash of the same idea, finds a
  few more, most of them in the bordered and screenshot copies, at several times the
  cost.
- **aHash and dHash.** imagehash uses Pillow’s Lanczos filter for both grids.
  libphash averages by area for aHash and follows that step with Lanczos3 for
  dHash. Both dHash implementations find about 89% of copies.
- **wHash.** In revision 1, 47 product photographs on white backgrounds shared
  an all-zero hash. Their 1,081 pairs exceeded the false-positive budget even at
  distance zero. Revision 2 keeps cells equal to the median together and sets
  their bits only when that brings the total closer to 32. This preserves the
  outlines of products on white backgrounds. At a distance of at most three bits,
  libphash now finds 80.6% of copies. At 95% recall, the false-positive rate
  rises from 16.1% to 18.1%. Imagehash removes the image mean
  by default, which can split ties through floating-point rounding.
- **mHash.** OpenCV's finds more copies, keeping the turned and cropped ones that
  libphash's and pHash's lose. Its kernel is not the Marr–Hildreth operator:
  `getMHKernel()` computes `(2 - a) * exp(a / 2)` where pHash's `GetMHKernel()` computes
  `(2 - A) * exp(-A / 2)` ([mHash](../theory/mhash.md) has the operator), which makes
  the filter a smoothing one instead of an edge detector. libphash and pHash, which follow
  the operator, find the same share.
- **BMH and Radial.** BMH with overlapping blocks finds 87% of copies.
  Radial revision 2 finds 90.7% of the copies against OpenCV's 84.3%. OpenCV
  keeps more of the rotations (90.5% versus 85%), while libphash keeps more
  aspect changes (88.5% versus 30%). The original
  pHash's Radial finds almost none: its `ph_crosscorr()` divides by the variance of the
  first digest alone, not by the geometric mean of both, so its score is not bounded by 1,
  and many pairs of different photographs score higher than the copies do.
- **ColorHash and ColorMoments.** imagehash's ColorHash, 42 bits of coarse hue
  and saturation bins, gives thousands of different pairs the same hash and finds no
  copies. OpenCV's ColorMoments finds more copies than libphash's, most of them among the
  brightness, border and screenshot edits, and fewer among JPEG and noise.

??? info "The numbers behind the chart"

    The share of copies found at each library's own cutoff for FAR ≤ 10⁻³, over all
    moderate edits ("Copies") and edit by edit:

    --8<-- "docs/assets/generated/libraries/recall-table.md"

??? info "How this was measured"

    The copies are the 200 photographs of the [photo corpus](../project/corpus.md), each
    after one moderate edit at a time (the strengths in the
    [quality record](../benchmarks/quality.md)); the negatives are every pair of different
    photographs of that corpus and the [product-photo corpus](../project/products.md),
    227,035 pairs. For each library, the cutoff is the loosest one that accepts at most
    one negative pair in a thousand, and a copy it cannot hash or compare counts as missed:
    the same functions as the quality record, applied to each library's own values. The
    Python libraries hash a file as below; OpenCV and pHash run from C++ in
    `tools/site/contenders/contenders.cpp`, with their own decoders and comparisons.

    ```python title="tools/site/measure/libraries.py"
    --8<-- "tools/site/measure/libraries.py:python"
    ```

    ```sh
    make libraries      # builds the pinned libraries, writes docs/benchmarks/libraries.json
    ```

## Time from a file to a hash

--8<-- "docs/assets/generated/libraries/time-table.md"

Most of the time on the large photograph is the decoding, which every library pays: at
20 megapixels the cheap hashes of libphash, OpenCV and imagehash cost about the same. The
differences are in the work after it. The timing record and the time axis of
the chart above still use revision 1 of Radial and wHash. For Radial revision 2, see the
[hash-only measurements](../theory/radial.md#cost).

The JPEG timings use full resolution. With libjpeg-turbo you can
[request a smaller decode](performance.md#making-it-cheaper) before hashing.
That saves work even for aHash, but changes the input pixels. The quality scores
above do not establish recall for that setting. See the
[paired timings and digest differences](../theory/preparation.md#decoding-at-a-reduced-scale)
before choosing a scale.

??? info "How this was measured"

    One thread; each run reads the file, decodes it and hashes it, as a program that
    hashes files does. One warm-up run, then at least five runs and one second; the table
    gives the shortest. The files are the site's two example photographs.

    ```cpp title="tools/site/contenders/contenders.cpp"
    --8<-- "tools/site/contenders/contenders.cpp:time"
    ```

    ```python title="tools/site/measure/libraries.py"
    --8<-- "tools/site/measure/libraries.py:time"
    ```

--8<-- "docs/assets/generated/libraries/footnote.md"
