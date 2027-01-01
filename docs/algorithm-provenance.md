---
title: 'Algorithm provenance: where each image hash comes from'
description: 'Where each of the nine hashes in libphash comes from, what its source specifies, what this implementation does, and every known divergence between the two.'
---

# Algorithm provenance

Where each of the nine hashes in `libphash` comes from, what its source specifies, what
this implementation does, and where the two differ. Tags such as [Z10](references.md#z10) are entries of
[References](references.md), which has the full citations; how the library is checked
against these sources is in [Verification methodology](methodology.md).

## Attribution at a glance

**Rank** is the [trust ranking](#source-trust-ranking) of the source the implementation
follows. **Read** says whether the original was read, and what was used where it was not.

| Algorithm | Author | Source | Rank | Read | Departs from the source |
|---|---|---|---|---|---|
| [aHash](#1-ahash--average-hash) | Neal Krawetz | [K11](references.md#k11), a blog post | 3 | yes | no |
| [dHash](#2-dhash--difference-hash) | David Oftedal; described by Neal Krawetz | [K13](references.md#k13), a blog post | 3 | yes | no |
| [pHash](#3-phash--dct-based-hash) | Evan Klinger, David Starkweather; coefficients after Coskun & Sankur | [pHash](references.md#phash)'s code; described in [Z10](references.md#z10) and [K11](references.md#k11); origin [CS04](references.md#cs04) | 3 | yes | a margin above the median; no 7×7 prefilter |
| [wHash](#4-whash--wavelet-hash) | Dmitry Petrov, in Johannes Buchner's ImageHash | [IH](references.md#ih)'s code and [Pe16](references.md#pe16), a blog post; no paper | 3 | yes | resampling, default scale, ties |
| [mHash](#5-mhash--marrhildreth-hash) | Evan Klinger, David Starkweather; operator by Marr & Hildreth | [pHash](references.md#phash)'s code; operator [MH80](references.md#mh80) | 3; 1 | code yes; [MH80](references.md#mh80) no, through [Z10](references.md#z10) | arithmetic of the blur and the resize |
| [BMH](#6-bmh--block-mean-value-hash) | Bian Yang, Fan Gu, Xiamu Niu | [YGN06](references.md#ygn06), method 2 | 4 | no, through [Z10](references.md#z10) | no preset size; no keyed permutation |
| [Radial](#7-radial--radial-variance-hash) | De Roover, De Vleeschouwer, Lefèbvre, Macq | [DR05](references.md#dr05); [DR05b](references.md#dr05b) and [St05](references.md#st05) by the same group | 1 | [DR05](references.md#dr05) no, through [DR05b](references.md#dr05b) and [Z10](references.md#z10) | large images reduced; bilinear samples; symmetric score |
| [ColorHash](#8-colorhash--color-histogram) | Michael Swain, Dana Ballard (method) | [SB91](references.md#sb91) | 4 | no, through secondary descriptions | quantization is the library's; no conformance claimed |
| [ColorMoments](#9-colormoments) | Markus Stricker, Markus Orengo | [SO95](references.md#so95) | 4 | no, through [Ke05](references.md#ke05) | opponent axes instead of HSV; L2 distance |

Each section below has the same parts: the author and the source, what the source
specifies, what this implementation does, and a **delta** table of every difference. Its
classes:

- **conforms**: does what the source states.
- **matches pHash's code**: follows the program that defines the algorithm, or the step of
  it, where no paper states it.
- **pinned**: the source leaves a choice open, and the library fixes it for a reason
  recorded here.
- **deliberate**: differs from the source, for a reason recorded here.
- **undefined**: the source does not say, so there is nothing to conform to.

## Sources and how they are used

### Source trust ranking

A rank answers **who defined this algorithm**, not what genre the document belongs to. A
thesis by the algorithm's author decides what the algorithm is; a thesis describing somebody
else's program is a third-party account of it. Strongest first:

1. A peer-reviewed paper, thesis or technical report **by the algorithm's author**.
2. A preprint or unrefereed write-up by the author.
3. **Code or a post published by the author.** This is the top rank where there is no paper,
   as for aHash, dHash, pHash's two hashes and wHash: there the implementation or the post
   *is* the algorithm.
4. A third-party description or implementation: a thesis about code its author did not
   write, a restatement of a paper, another library.

When two sources disagree, the stronger one wins. A rank 4 source is a hint about where to
look and never proof that this code is correct. Where a paper could not be read, the
algorithm carries the rank of what was read in its place.

### Reading other people's implementations

Several algorithms are pinned down by reading programs: pHash (GPL-3.0), ImageHash (BSD) and
OpenCV's `img_hash` (Apache-2.0). This library is MIT and contains **no third-party hashing
code**. Those projects are read the way a paper is read: for what the method is, which
constants it uses, what its defaults are and what it does in an edge case. Those are facts,
and each is cited precisely enough to check.

What is not taken: source text, the structure of a function, or documentation prose. Where
these pages need to say what another program does, they say it in words, and every hash in
`src/hashes/` is written from such a description or from a paper. The decoders under
`vendor/` and the vendored stb headers are separate, under their own licenses.

### What could not be read directly

Everything attributed to these papers comes from the source named beside it:

| Paper | Used instead | Rank of that |
|---|---|---|
| [YGN06](references.md#ygn06), for BMH | [Z10](references.md#z10) §3.1.4, which reproduces all four methods | 4 |
| [DR05](references.md#dr05), for Radial | [DR05b](references.md#dr05b) section 2, where the same authors describe the image hash; [Z10](references.md#z10) §3.1.3 and §3.2.3 | 1; 4 |
| [MH80](references.md#mh80), for mHash's operator | [Z10](references.md#z10) §3.1.2 and pHash's code | 4 |
| [SB91](references.md#sb91), for ColorHash | secondary descriptions of the method | 4 |
| [SO95](references.md#so95), for ColorMoments | [Ke05](references.md#ke05), student coursework | 4 |

## Constants no source defines

Most sources leave the grayscale formula, the resampling filter, the tie at the threshold
and the bit layout open. This section gathers the choices that cut across algorithms.

**Grayscale.** `PH_GRAY_R/G/B` = 38/75/15 over 128 (`src/image/image.h`), an integer
approximation of the ITU-R BT.601 luma coefficients (0.299/0.587/0.114), cited as an
external standard because no source asks for a particular formula. The seven algorithms that
reduce to grayscale use it: aHash, dHash, pHash, wHash, mHash, BMH and Radial. A caller can
[set other weights](api/params.md#ph_context_set_gray_weights). The closer approximation
77/150/29 over 256 separates copies from different images no better: level on photographs,
and no better for any of the seven on the synthetic corpus
([measured](theory/preparation.md#why-38-75-and-15)).

**Alpha.** No source hashes transparent images. The color stored under alpha 0 is invisible
and arbitrary, so an image with alpha is composited onto mid-gray at load time
([why gray](theory/preparation.md#transparency)).

**Resampling.** aHash, pHash, wHash and BMH reduce by an exact area average, dHash by an
area average followed by Lanczos3, mHash by a Gaussian combined with the Mitchell filter.
The sections below give the reasons.

**Threshold and bit order.** Bit order does not affect a distance between two hashes of this
library. It decides what a hash looks like in hexadecimal and whether it can be compared
with another program's.

| Algorithm | Bit set when | Bit order | Basis of the order |
|---|---|---|---|
| aHash | `>=` the mean | most significant first, row by row | The source's own: "left to right, top to bottom using big-endian". ImageHash has the same. |
| dHash | left `<` right | most significant first, row by row | The same source and statement. ImageHash has the same. |
| pHash | `>` the median plus a margin | least significant first: coefficient *i*, row by row, is bit *i* | This library's. The reverse of pHash's and ImageHash's order, [below](#bit-order-against-phash-and-imagehash). |
| wHash | above the median, ties kept together | least significant first: block *i*, row by row, is bit *i* | This library's. The reverse of ImageHash's order, [below](#bit-order-against-phash-and-imagehash). |
| mHash | `>` the window's mean | most significant first within each byte, windows in raster order | pHash's `ph_mh_imagehash()` packs the same way. |
| BMH | `>=` the median | least significant first within each byte, blocks in raster order | This library's: [Z10](references.md#z10) equation 3.9 defines a sequence of bits, not bytes. |

ColorHash (108 one-byte bins), ColorMoments (nine signed 16-bit numbers) and Radial (40
quantized coefficients) are not bit-packed.

### Bit order against pHash and ImageHash

Both other programs walk the 8×8 block in the same order as this library, row by row with
the horizontal frequency along a row, but put the first value in the most significant bit:

- pHash's `ph_dct_imagehash()` shifts the hash left after each coefficient, so coefficient
  *i* is bit 63 − *i*.
- ImageHash writes its 8×8 array of bits, for `phash` and `whash` alike, as one binary
  number that starts with the first element.

This library puts value *i* in bit *i*. **For the same 64 decisions its number is the
64-bit reversal of theirs**: a block whose only set bits are 0, 3 and 7 is
`0x0000000000000089` here and `0x9100000000000000` there. Reversing the bits makes the
layouts agree, not the hashes: the filters, pHash's margin and wHash's ties still decide
some bits differently.

pHash's order has itself varied. Its version 0.9.7 packed the DCT hash least significant bit
first, as this library does;
[a commit of August 2019](https://github.com/aetilius/pHash/commit/7f5d4719bd6122ae690e969ac2ec68be33e9d639)
turned it around. Hashes stored by different versions of pHash are not comparable with one
another either.

---

## 1. aHash — Average Hash

**Author:** Neal Krawetz. **Source:** "Looks Like It" ([K11](references.md#k11)), a blog post. There is no
paper; the post is the author's own description, rank 3.

**What the source specifies:**

1. "Reduce size": shrink to 8×8, ignoring the aspect ratio.
2. "Reduce color": convert to grayscale.
3. "Average the colors": "compute the mean value of the 64 colors".
4. "Compute the bits": "each bit is simply set based on whether the color value is above or
   below the mean".
5. "Construct the hash": "The order does not matter, just as long as you are consistent. (I
   set the bits from left to right, top to bottom using big-endian.)"

It names no resampling filter, no grayscale formula, and no rule for a pixel equal to the
mean.

**What this implementation does** (`src/hashes/ahash.c`): grayscale, an exact area average to
8×8, a bit set when the pixel is at or above the exact mean of the 64 bytes
(`pixel * 64 >= sum`), the first pixel in the most significant bit.

**Delta:**

| Difference | Class | Note |
|---|---|---|
| Exact area average | undefined | The source says only "shrink". Each of the 64 values is the mean of the part of the image it covers, which is what the word means when nothing more is said. ImageHash uses Lanczos. How it compares with other filters: [aHash](theory/ahash.md#why-an-exact-area-average). |
| Grayscale weights | pinned | See [above](#constants-no-source-defines). |
| A pixel equal to the mean sets its bit | pinned | "Above or below" leaves the tie open. `>=` is the direction of the one source here that states one, [Z10](references.md#z10) equation 3.9 for BMH. ImageHash uses `>`. |
| Mean compared exactly | conforms | A mean truncated to an integer would move every pixel equal to it onto the tie, which on a low-contrast image sets nearly all 64 bits. |

**Verdict: conforms**, bit order included.

---

## 2. dHash — Difference Hash

**Authors:** David Oftedal proposed it in a comment on [K11](references.md#k11); Neal Krawetz named, described
and evaluated it. **Source:** "Kind of Like That" ([K13](references.md#k13)), a blog post, rank 3. Oftedal's
version used an 8×8 image and compared the last pixel of a row with the first; the 9×8
version is Krawetz's.

**What the source specifies:**

1. Shrink to **9×8**, 72 pixels, ignoring the aspect ratio.
2. Convert to grayscale.
3. "The 9 pixels per row yields 8 differences between adjacent pixels. Eight rows of eight
   differences becomes 64 bits."
4. "I use a '1' to indicate that P[x] < P[x+1] and set the bits from left to right, top to
   bottom using big-endian."

**What this implementation does** (`src/hashes/dhash.c`): grayscale, an area average to
36×32, Lanczos3 to 9×8, a bit set when a pixel is darker than its right neighbor, the first
comparison in the most significant bit.

**Delta:**

| Difference | Class | Note |
|---|---|---|
| Area average, then Lanczos3 | undefined | The source leaves the filter open. Lanczos3 keeps local gradients; the area average before it fixes the cost of filtering. See [dHash](theory/dhash.md#why-lanczos3-not-an-area-average). |
| Grayscale weights | pinned | See [above](#constants-no-source-defines). |

**Verdict: conforms**, down to the direction of the comparison and the bit order.

---

## 3. pHash — DCT-based hash

**Authors:** Evan Klinger and David Starkweather. The algorithm is `ph_dct_imagehash()` of
their [pHash](references.md#phash) library; it has **no paper**, so the code is the primary source, rank 3. Two
third parties describe it: Zauner's thesis ([Z10](references.md#z10) §3.2.1) and Krawetz's post ([K11](references.md#k11)).

**Where the coefficients come from.** Zauner says the hash is inspired by the video hash of
Coskun and Sankur. Their paper ([CS04](references.md#cs04)) smooths frames with a 7×7 averaging filter, reduces
them to 32×32, takes a 3-D DCT, and selects 64 low-frequency coefficients, leaving out the
lowest ones "since these were observed to contain little discriminatory information". A bit
is 1 where the coefficient is at or above the median of the 64. pHash's hash is the same
construction on one image.

**What pHash's code does:** luminance, a 7×7 mean filter, a resize to 32×32 with CImg's
default, the nearest pixel, the 2-D DCT-II as two matrix products, the 8×8 block at
**(0,0)**, the median of the block's **63 AC coefficients**, and a strict `>` against it for
all 64.

**What the two descriptions say.** Zauner writes that "64 low-frequency DCT coefficients,
omitting the lowest frequency coefficients, are selected", with "the coefficient DCT(1, 1)
being the upper left corner of the matrix", and gives the threshold as equation 3.10:

> h_i = 0 if C_i < m, 1 if C_i ≥ m,

with m the median of the 64. Krawetz keeps the top-left 8×8 and compares with the **mean**,
"excluding the first term since the DC coefficient can be significantly different from the
other values and will throw off the average". He quotes Starkweather: the hash is based on
the coefficients "starting at the second from lowest, leaving out the first DC term".

Zauner and Starkweather describe the pHash of their time. From
[October 2008](https://github.com/aetilius/pHash/commit/c2de8dec2d70b494bee7363c182d2bcc0d5f50f6)
the code took the block from (1,1) to (8,8) and the median of all 64;
[a commit of May 2026](https://github.com/aetilius/pHash/commit/bc839fe3e6bc748609871af98730c9d528fc0270)
moved the block to (0,0) and took DC out of the median. Only the `≥` of equation 3.10 is not
the code's: every version compares with `>`.

**What this implementation does** (`src/hashes/phash.c`): grayscale, an exact area average to
32×32, the DCT-II by two matrix products, the coefficients (0,0) to (7,7), the median over
the 63 AC coefficients, and a bit set when a coefficient is above that median plus 0.1 % of
the range of the AC coefficients.

**Delta**, against pHash's code:

| Difference | Class | Note |
|---|---|---|
| Block at (0,0), DC left out of the median | matches pHash's code | The DC term is a sum of non-negative values and larger than any AC term, so its bit is 1 for any ordinary image and the hash is effectively 63 bits wide. The block at (1,1) is discussed below. |
| `>`, not `≥` | matches pHash's code | The two differ only on an exact tie with the threshold. |
| DCT matrix with row 0 scaled by √(1/N) | matches pHash's code | [Z10](references.md#z10) equation 3.3 gives √(2/N) for every row; row 0 needs √(1/N) for the matrix to be orthonormal. It scales the DC term and the coefficients of the first row and column. |
| Median plus 0.1 % of the AC range | deliberate | Below. pHash's threshold is the bare median, so the values differ from pHash's. |
| Exact area average, no 7×7 mean filter | deliberate | pHash needs the filter because its resize then picks single pixels. The area average reads every pixel, a low-pass step of its own. |
| Bit order | pinned | The [reverse of pHash's](#bit-order-against-phash-and-imagehash). |
| Grayscale weights | pinned | See [above](#constants-no-source-defines). |

### The DC term

Krawetz's reason for leaving DC out, that it would throw off the average, holds for a mean
and not for a median. DC is the largest of the 64 values. Sorted as v0 to v63, the median of
all 64 is (v31 + v32)/2 and the median without DC is v31; no coefficient lies strictly
between them, so the same bits are set either way, except when v31 and v32 are so close that
rounding decides.

The margin is another matter: it is a fraction of the range of the values that set the
median. With DC among them the range, and with it the margin, would be several times larger
and would send most AC bits to 0, pulling the hashes of different images together.

Taking the block at (1,1) would put information into all 64 bits. On the synthetic corpus it
separates copies from different images worse, with the margin and without: one more row and
column of higher frequencies costs more robustness than the dead bit is worth.

### Coefficients crowding the median

Every bit is a comparison with the median, so a coefficient close to it is decided by
whatever nudges it. On an image with little low-frequency structure most AC coefficients are
near zero, and so is their median. In `photo_complex.png` of `tests/data`, 55 of the 63 AC
coefficients lie within 0.1 % of their range from the median.

The margin, `PH_PHASH_MEDIAN_MARGIN`, raises the threshold above that crowd and sends it to
0 as a block. Measured over 800 photographs (the record is beside the constant in
`src/hashes/hashes.h`):

| Margin | d′ | False pairs at 95 % of copies | Moved 11 bits or more by ±1 level of noise |
|---|---|---|---|
| none, as pHash | 3.67 | 14.2 % | 140 of 800 |
| **0.1 %** | **4.00** | **6.8 %** | **98** |
| 0.2 % | 4.01 | 6.5 % | 92 |
| 0.5 % | 3.77 | 8.2 % | 75 |

On the synthetic corpus d′ rises from 2.69 to 3.17. The cost is that three near-flat images
of its 24 share a hash, and that the values are not pHash's.

---

## 4. wHash — Wavelet hash

**Author:** Dmitry Petrov, who wrote `whash` and
[contributed it](https://github.com/JohannesBuchner/imagehash/commit/da9386da76d3d32f6ba41160c7ef284102df36fc)
to Johannes Buchner's ImageHash in June 2016. **Sources:** that code ([IH](references.md#ih)) and his blog post
"Wavelet image hash in Python" ([Pe16](references.md#pe16)), rank 3. There is **no paper**.

**What the source does** (`whash` with its defaults): grayscale; a Lanczos resize to
`image_scale`, the largest power of two not above the shorter side and at least the hash
size; values divided by 255; with `remove_max_haar_ll`, on by default, the single coarsest
value of a full Haar decomposition set to zero, which the post describes as removing the
contrast of the image; a Haar decomposition down to 8×8; the median of that low band; a bit
set when the value is above it.

**What this implementation does** (`src/hashes/whash.c`): only the final 8×8 low band reaches
the hash, and after *k* levels of the orthonormal transform a value of it is the sum of a
2ᵏ×2ᵏ block divided by 2ᵏ. A threshold at the median does not see the common factor, so the
code compares integer block sums and runs no transform; the bits are those of the band in
exact arithmetic. Two modes:

- `PH_WHASH_FAST` (default): an exact area average to 16×16, the sums of 2×2 blocks.
- `PH_WHASH_FULL`: a box reduction to the largest power of two not above the shorter side,
  at least 8, and the sums of blocks an eighth of that side.

The band is the image averaged over an 8×8 grid, so the hash comes close to aHash's grid
with a median threshold ([measured](theory/whash.md#what-the-wavelet-adds)).

**Delta:**

| Difference | Class | Note |
|---|---|---|
| `remove_max_haar_ll` has no effect | deliberate | Zeroing the coarsest value subtracts the image's mean from every sample, and nothing else. It lowers all 64 values and their median alike, so no comparison changes, here or in ImageHash, apart from rounding. The setting is kept for callers that mirror ImageHash's configuration. `test_whash_matches_the_integer_reference` checks both settings. |
| The default scale is 16×16 | deliberate | One cheap reduction for any image. `PH_WHASH_FULL` follows the source's rule. |
| Area average and box, not Lanczos | deliberate | The low band is a block average, and an averaging filter is the same kind of step. |
| Ties at the median stay together | deliberate | The group of values equal to the median is set only if that brings the count of ones closer to 32. A strict comparison loses outlines on a white background ([measured](guide/libraries.md)). |
| Bit order | pinned | The [reverse of ImageHash's](#bit-order-against-phash-and-imagehash). |
| Grayscale weights | pinned | See [above](#constants-no-source-defines). |

With no paper to conform to, the algorithm is judged by
[measured properties](methodology.md#measurable-properties): d′ is 4.01 in
`tests/src/test_hash_properties.c`.

**Not the source: Venkatesan et al. 2000.** "Robust Image Hashing" ([VKJM00](references.md#vkjm00)) is an earlier
wavelet hash and a different algorithm. It tiles the subbands of a three-level Haar
decomposition at random under a secret key, takes averages in the coarse subband and
variances in the others, rounds them at random to 3-bit values, and shortens the result with
error-correction decoders. Neither ImageHash's `whash` nor this one has a key, a tiling or a
decoder.

It could not replace the source either. The paper leaves out the distribution of the tiles,
the quantizer, the parameters of the Reed–Muller decoder and the whole of its last step; "a
formal analysis of the steps involved in the hash computation will appear elsewhere". And
its randomness is the point of it, where deduplication needs
[the same value everywhere](methodology.md#the-premise-what-problem-this-library-solves).

---

## 5. mHash — Marr–Hildreth hash

**Two sources cover different halves of it.**

The **operator** is the Laplacian of Gaussian of Marr and Hildreth ([MH80](references.md#mh80), not read): the
sampled Mexican hat `(2 − A)·exp(−A/2)`, `A` being the squared distance from the center in
units of the scale.

The **hash** built on it is `ph_mh_imagehash()` of [pHash](references.md#phash), by Evan Klinger and David
Starkweather. It has no paper: "The pHash implementation has not been proposed previously"
([Z10](references.md#z10) §3.2.2). pHash's code is therefore the primary source for the construction, rank 3.

**What the code specifies:** luminance; a blur at σ = 1; a resize to 512×512; histogram
equalization over 256 levels; correlation with the kernel at α = 2 and level 1; the response
normalized and summed over 16×16 blocks into a 31×31 grid; nine bits for each 3×3 window of
that grid at stride 4, each set where the block is above the window's mean. That is 64
windows, **576 bits, 72 bytes**.

**What this implementation does** (`src/hashes/mhash.c`): the same construction with the same
parameters.

| Difference | Class | Note |
|---|---|---|
| Blur and resize are one filter, a Gaussian combined with Mitchell | deliberate | pHash blurs with CImg's recursive Deriche filter, then resizes with cubic interpolation. One combined kernel rounds once and needs no full-size copy of the image. |
| Block sums through an integral image | deliberate, no effect on the definition | Below. |
| The response is not normalized | deliberate, without effect | The block sums are affine in the response and the window's mean is affine in the block sums, so `value > mean` does not change under a positive scale and a shift. |
| No zero-crossings | matches pHash's code | Marr and Hildreth find edges as the zero-crossings of the filtered image. Neither pHash nor this library looks for one: the operator is theirs, the edge detector is not implemented. |
| Grayscale weights | pinned | See [above](#constants-no-source-defines). |

The digests are therefore not bit for bit pHash's. The construction and every parameter are
reproduced; CImg's arithmetic is not.

### Folding the block sum into the kernel

The definition filters every pixel and sums the response over each 16×16 block. A kernel
weight does not depend on the pixel, so it moves out of the inner sum:

> B(by,bx) = Σ<sub>ky,kx</sub> K[ky][kx] · Σ<sub>(y,x) ∈ block</sub> I(y+ky−half, x+kx−half)

What remains inside is a 16×16 box over the image, which an integral image answers in four
lookups: 31·31·289 multiply-adds instead of 496·496·289, 256 times fewer. The inner sums are
exact integers. `test_mh_block_sums_match_the_direct_definition()` checks the result against
the definition evaluated in double, and the [mHash page](theory/mhash.md#folding-the-block-sum-into-the-kernel)
compares the digests over two corpora.

### Parameters, and why the defaults are pHash's

`ph_context_set_mhash_params()` exposes α and level, pHash's own two parameters, which set
the kernel's width, and the size the image is normalized to, which pHash fixes at 512. The
ratio between the kernel's width and the picture decides what the hash sees, and both knobs
move it.

The defaults are α = 2, level 1 and 512 because they define the hash: with them the
construction is pHash's. They are not the result of a measurement, and another setting can
separate a given collection better.

OpenCV's `MarrHildrethHash` has the opposite sign in the exponent of the Gaussian factor. The
outer weights then dominate the block sum, which becomes close to a negated local average.
This library keeps the decaying exponent of the operator and of pHash; the
[mHash page](theory/mhash.md#why-opencv-keeps-more-shifted-copies) measures what the sign
does.

The hash describes where detail lies, and a small local edit moves it no more than a rescale
does ([measured](theory/mhash.md#a-small-edit-against-a-rescale)). It is not a tool for
noticing small edits.

---

## 6. BMH — Block Mean Value hash

**Authors:** Bian Yang, Fan Gu and Xiamu Niu. **Source:** "Block Mean Value Based Image
Perceptual Hashing" ([YGN06](references.md#ygn06)), 2006. The paper was not read; what follows is the account of
it in [Z10](references.md#z10) §3.1.4, rank 4.

**What the source specifies.** Method 1:

1. Convert to grayscale and normalize to a preset size.
2. Divide the pixels into N non-overlapping blocks, N being the bit length.
3. Encrypt the block indices with a secret key, which permutes the scanning order. The paper
   names no cipher.
4. Take the mean of each block, and the **median** M_d of those means.
5. Equation 3.9: `h(i) = 0 if M_i < M_d, 1 if M_i ≥ M_d`.

**Method 2** differs only in the blocks, which overlap by half their size. Methods 3 and 4
add rotations of the blocks. This library implements method 2, without step 3.

**What this implementation does** (`src/hashes/bmh.c`): grayscale; an exact area average to
N + 1 cells along each axis, 17×17 by default; the sum of 2×2 cells at every position, which
gives N² blocks that overlap by half; a bit set when a sum is at or above their median.

**Delta:**

| Difference | Class | Note |
|---|---|---|
| Blocks overlap by half | conforms | Method 2. |
| The threshold is the median of the blocks, with `≥` | conforms | Equation 3.9. The median keeps the bits balanced when no values tie. |
| The upper of the two central values is the median of an even count | undefined | With `≥`, exactly half of the blocks are at or above it, ties aside. Ties can unbalance the digest: an image with more than half of its blocks at its darkest value sets every bit ([the median and ties](theory/bmh.md#the-median-and-ties)). |
| No preset size: the image is averaged straight to the cells | deliberate | A cell is the exact average of the pixels it covers. Summing four cells avoids a second rounding and keeps quarter-level differences. |
| No keyed permutation | deliberate | It is a security step, not a perceptual one, and would need [a shared secret](methodology.md#the-premise-what-problem-this-library-solves). Zauner's implementation omits it too. |
| Bits packed least significant first in each byte | pinned | The source defines a sequence of bits, not bytes. |
| Grayscale weights | pinned | See [above](#constants-no-source-defines). |

**Other implementations.** Zauner wrote `ph_bmb_imagehash()` for his thesis, methods 1 and 2
on a 256×256 image with a median threshold. pHash carried it from
[February 2011](https://github.com/aetilius/pHash/commit/43dbc9bc5a0b7c73ba02c1c4895ded1d7292771e)
to [August 2019](https://github.com/aetilius/pHash/commit/138bc0b11e4bf8e17480ea279cfdb7567c61c19e).
OpenCV's `BlockMeanHash` also resizes to 256×256, and thresholds at the arithmetic **mean**
of the image, which it keeps in a variable named `median`. This library follows the paper's
rule, so its digests differ from OpenCV's.

---

## 7. Radial — Radial variance hash

**Authors:** Christophe De Roover, Christophe De Vleeschouwer, Frédéric Lefèbvre and Benoît
Macq. **Source:** "Robust image hashing based on radial variance of pixels" ([DR05](references.md#dr05)), 2005,
which pHash implements ([Z10](references.md#z10) §3.2.3). The paper was not read. The same authors describe the
hash in a workshop paper of the same year ([DR05b](references.md#dr05b)), which was, so the steps rest on
rank 1.

Lefèbvre, Macq and Legat's earlier RASH ([LML02](references.md#lml02)) keeps one point of each projection and is a
different hash. Standaert et al. ([St05](references.md#st05)) report its weaknesses and define the line and the
variance along it.

**What the sources specify.** For **180 angles** α = 0, 1, …, 179, the variance of the pixels
on Γ(α), the line through the center, one pixel wide ([Z10](references.md#z10) definition 3.6):

> R[α] = ( Σ I²(x,y) / #Γ(α) ) − ( Σ I(x,y) / #Γ(α) )²

Then the DCT of that vector, whose "first 40 coefficients form our proposed robust image
feature vector" ([DR05b](references.md#dr05b)). Two hashes are compared by the **peak of their
cross-correlation**; [DR05b](references.md#dr05b) finds 0.85 a good threshold on its images. None of these papers
says how the coefficients become bytes, and none normalizes the size of the image
([Z10](references.md#z10) §3.2.3).

**What pHash adds:** a blur and a gamma before the projections, the standardization of the
variance vector, the quantization to 40 bytes by the minimum and maximum of the
coefficients, and a default threshold of 0.90. `ph_image_digest()` has no default for σ and
γ; its authors suggest 1 for both. `ph_compare_images()` defaults to σ = 3.5 and γ = 1.

**What this implementation does** (`src/hashes/radial.c`): grayscale, reduced by an exact
area average to a short side of at most 256; a Gaussian blur (σ = 1) and a gamma (1) on that
grid; the variance along 180 lines through the center, from evenly spaced bilinear samples,
by default as many as the longer side of the grid has pixels, at most 4096; the vector
standardized to zero mean and unit variance; its DCT-II, the first 40 coefficients mapped
onto 0–255 by their own minimum and maximum. `ph_radial_similarity()` compares two digests
by the peak of the cross-correlation over cyclic shifts.

**Delta:**

| Difference | Class | Note |
|---|---|---|
| 180 angles, variance, DCT, first 40 coefficients | conforms | |
| The whole line, from edge to edge of the frame | conforms | pHash samples a length equal to the longer side at every angle, which stops short of the corners near the diagonals. |
| Bilinear samples, the same number on every line | deliberate | The source counts the pixels of a strip one pixel wide, a number that varies with the angle. |
| Large images reduced to a short side of at most 256 | deliberate | The source sets no size. The reduction makes σ mean the same on large images. |
| σ = 1 and γ = 1 | matches pHash's suggestion | For `ph_image_digest()`. Here σ applies on the reduced grid. |
| Gamma normalized by the image's maximum and scaled back by it | deliberate | pHash normalizes by the maximum too, but scales back to 255 and truncates. Scaling back by the maximum makes γ = 1 an exact identity; the constant factor itself drops out in the standardization. |
| Standardized before the DCT | matches pHash's code | Otherwise coefficient 0, the sum of the variances, would always be the largest: one byte without information, which would squeeze the rest of the range. |
| Coefficients quantized by their minimum and maximum | matches pHash's code | It keeps the sign and makes the digest independent of the scale of the variance vector. |
| Peak of the cross-correlation | conforms | The suggested threshold is pHash's 0.90. |
| Symmetric score | deliberate | pHash divides by the spread of the first digest alone, so its score depends on the order of the two. This is the Pearson correlation. |
| All-zero digest where the profile has no structure | pinned | No source discusses such input. The bounds are a mean variance of 1e-6 gray levels², and a spread across angles of 1 % of the mean. Without them standardization would stretch rounding noise over the whole byte range. `PH_RADIAL_MIN_RELATIVE_SPREAD` in `src/hashes/hashes.h` has the measurement, and `ph_radial_similarity()` refuses such a digest with `PH_ERR_NO_STRUCTURE`. |
| Grayscale weights | pinned | See [above](#constants-no-source-defines). |

In `tests/src/test_hash_properties.c`, with a distance of (1 − score)/2, copies lie at 0.009
on average, different images at 0.261, and d′ is **3.40**.

### What "robust to rotation" amounts to here, measured

Turning the image shifts the variance vector, and the DCT mixes its positions, so a shift of
the 40 bytes cannot undo a turn. What remains is a tolerance of a few degrees, and the half
turn, which reverses every line and keeps its variance. On a square synthetic image a quarter
turn shifts the vector by exactly 90 of 180 positions, which the DCT
hides from the digest.

On `tests/data/photo.jpeg`, `test_radial_rotation_on_a_photograph` holds the score at or
above the threshold of 0.90 at 1°, 2°, 3° and 180°, and below it at 15° and 90°. See
[the rotation sweep](theory/radial.md#turning-the-image).

The [rotation search profile](theory/radial.md#searching-at-any-rotation) is this library's
extension, not part of the source. It keeps the lines inside the inscribed circle and
compares the quantized variances directly, without a DCT.

---

## 8. ColorHash — color histogram

**Authors:** Michael Swain and Dana Ballard, for the method. The quantization is this
library's. **Source:** "Color Indexing" ([SB91](references.md#sb91)), 1991. The paper was not read, nor was
Swain's technical report (TR 360, Rochester, 1990); the method comes from secondary
descriptions, rank 4, and **no conformance to the paper is claimed**. The honest description
is *a color histogram with histogram intersection, after Swain and Ballard (1991),
implemented from secondary descriptions*.

**What the secondary descriptions say:** quantize the color space, count the pixels in each
bin, and compare two histograms by their intersection,

> H(t, r) = Σ min(t_i, r_i) / Σ r_i,

which is 1 for identical histograms and falls towards 0 as they diverge. It counts what the
two images have in common, so a changed background costs only the part that differs. The
opponent axes of the method are `rg = R − G`, `by = 2B − R − G` and `wb = R + G + B`.

**What this implementation does** (`src/hashes/color_histogram.c`): those three axes at
6 × 6 × 3 = **108 bins**, one byte for each bin, scaled against the largest, compared by
`ph_histogram_intersection()`.

**Delta:**

| Difference | Class | Note |
|---|---|---|
| 6 × 6 × 3 bins | pinned | A digest holds 128 bytes, and the descriptions of the paper speak of thousands of bins. The choice is below. |
| Bins scaled against the largest bin, not the pixel count | deliberate | An average bin of the 108 holds under 1 % of the image, two or three of 255 levels as a share of the whole. The comparison divides by each digest's own sum, so the scale drops out. |
| Each histogram divided by its own total | deliberate | The formula divides by the reference's, which makes the score depend on the order of the two when their totals differ. |

Two limits belong to the method. The layout of the image is discarded: a rotation by 90° does
not move the digest at all. And a small local edit changes the digest at most in proportion
to its area ([measured](theory/color-hash.md#edits-that-change-the-picture)).

### Choosing the quantization

The quantization was chosen by measurement among sixteen candidates: RGB cubes, HSV, and the
opponent axes at several resolutions. 6×6×3 separates copies from different images at a d′
of **4.01** on the synthetic corpus, and 3.87 on a second one at another resolution. Two
candidates scored at or near the top without an axis for lightness, and were rejected:

| Opponent bins | d′ | |
|---|---|---|
| **6×6×3** | **4.01** | the library's |
| 6×6×1 | 4.28 | a black and a white image get the same digest |
| 9×9×1 | 3.92 | the same |
| 5×5×5 | 2.83 | tells black from dark gray, which 6×6×3 does not |

A corpus of colorful pictures cannot show that fault; `test_color_hash_separates_flat_colours()`
does.

**What 6×6×3 cannot separate:** flat colors of the same chroma whose total intensity falls in
the same third, such as black and dark gray, or light gray and white.

**What it separates too finely:** with six bins on a chroma axis, neutral gray is the corner
of four bins, not the middle of one. A tint of one level moves a near-gray pixel to another
bin, and an image with large neutral areas can lose much of its histogram to it
([measured](theory/color-hash.md#gray-on-a-corner)).

---

## 9. ColorMoments

**Authors:** Markus Stricker and Markus Orengo. **Source:** "Similarity of color images"
([SO95](references.md#so95)), 1995. The paper was not read. The formulas come from Noah Keen's course notes
([Ke05](references.md#ke05)), rank 4 and student coursework: the weakest basis of the nine. Anything changed on
the strength of it is to be checked against the paper first.

**What the source specifies**, by that restatement: three moments for each color channel i
over N pixels p_ij,

- mean `E_i = (1/N) Σ p_ij`
- standard deviation `σ_i = sqrt( (1/N) Σ (p_ij − E_i)² )`
- skewness `s_i = cbrt( (1/N) Σ (p_ij − E_i)³ )`

which makes nine numbers. They are taken in HSV, "although alternative encoding could just as
easily be used", and compared by a weighted sum of absolute differences,
`d = Σ_i w_i1|ΔE_i| + w_i2|Δσ_i| + w_i3|Δs_i|`, with the weights left to the user.

**What this implementation does** (`src/hashes/color_moments.c`): those three formulas on
orthogonal opponent axes, (R − G)/√2, (R + G − 2B)/√6 and the intensity at a quarter of its
weight, (R + G + B)/(4√3). The sums are exact integers, so the only rounding is in the final
division and roots. Each value is stored as a **signed 16-bit big-endian number in units of
1/128**, 18 bytes in all.

**Delta:**

| Difference | Class | Note |
|---|---|---|
| The three moments, the skewness with its sign | conforms | The sign is the direction of the asymmetry; without it two mirrored distributions would be equal. `test_colour_moments_digest_keeps_the_skew_sign` holds it. |
| Opponent axes | deliberate | The restatement allows another encoding. A quarter of the intensity's weight makes the digest less sensitive to brightness. |
| 16-bit fixed point, scale 128 | pinned | No source says how to store the numbers. Every one of them is below 209 in magnitude, so the range fits. |
| L2 distance over the nine numbers | deliberate | With the weights left to the user there is no default to conform to. `ph_l2_distance()` decodes the 16-bit numbers and returns the distance in channel levels. |
