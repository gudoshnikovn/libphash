---
title: 'pHash: the DCT perceptual hash algorithm explained'
description: 'How pHash works, step by step: a 32×32 image, the discrete cosine transform, the 8×8 low-frequency block cut at its median; robustness and cost, measured.'
image: assets/generated/social/phash.png
---

# pHash — Perceptual Hash

Shrink the image to 32×32, describe it as a sum of cosine patterns with the discrete
cosine transform, and keep the 64 coarsest of them. Each bit records whether its pattern
is present more strongly than the typical one. Where aHash and dHash compare pixels,
pHash compares frequencies: the hash describes the large-scale layout of light and dark,
and the detail finer than that never reaches it.

| | |
|---|---|
| **Call** | [`ph_compute_phash()`](../api/hash64.md#ph_compute_phash), or [`PH_HASH_PHASH`](../api/hash64.md#PH_HASH_PHASH) in [`ph_compute_multi()`](../api/hash64.md#ph_compute_multi) |
| **Output** | 64-bit hash, compared with [`ph_hamming_distance()`](../api/compare.md#ph_hamming_distance) |
| **Source** | the pHash library by Evan Klinger and David Starkweather, as documented by Christoph Zauner, 2010 ([provenance](../algorithm-provenance.md#3-phash--dct-based-hash)) |
--8<-- "docs/assets/generated/phash/cost-row.md"

## The steps

The steps below are those of the default sizes, a 32×32 grid and an 8×8 block;
[`ph_context_set_phash_params()`](../api/params.md#ph_context_set_phash_params) sets
others, [below](#parameters). Every picture on this page is computed by the library from
the same photograph, and the hash at the end is what `ph_compute_phash()` returns for it.

![The five stages of pHash on the example photograph](../assets/generated/phash/pipeline.light.svg#only-light)
![The five stages of pHash on the example photograph](../assets/generated/phash/pipeline.dark.svg#only-dark)

**1. Grayscale.** Each pixel becomes one luminance value,

$$
Y = \left\lfloor \frac{38R + 75G + 15B}{128} \right\rfloor ,
$$

the same integer approximation of the ITU-R BT.601 weights as for every grayscale hash.
[`ph_context_set_gray_weights()`](../api/params.md#ph_context_set_gray_weights) changes them; [image preparation](preparation.md#grayscale) has why these weights.

**2. Reduce to 32×32.** The image is divided into a 32×32 grid of equal areas, regardless
of its aspect ratio, and each cell becomes the exact mean of the pixels it covers, rounded
to the nearest integer: the same area average as
[aHash's 8×8](ahash.md#the-steps), on a finer grid.

**3. Transform.** The two-dimensional type-II DCT rewrites the 32×32 values $X_{y,x}$ as
1024 coefficients $F_{u,v}$, one for each cosine pattern with $u$ half-periods down the
image and $v$ across it:

$$
F_{u,v} = c_u\, c_v \sum_{y=0}^{31} \sum_{x=0}^{31} X_{y,x}
\cos\frac{\pi u\,(2y+1)}{64} \cos\frac{\pi v\,(2x+1)}{64} ,
\qquad c_0 = \sqrt{\tfrac{1}{32}},\; c_{k>0} = \sqrt{\tfrac{2}{32}} .
$$

The scaling makes the transform orthonormal: the grid is exactly the sum of the 1024
patterns, each weighted by its coefficient. $F_{0,0}$, the *DC* coefficient, is the flat
pattern, $32$ times the mean brightness; every other one, an *AC* coefficient, is positive
where the image looks like its pattern and negative where it looks like the pattern's
negative. The library computes it as two passes of matrix products in single precision,
in a fixed order and with no vector path, so every build gives the same coefficients bit
for bit.

Here are the 64 patterns the hash keeps, $u$ and $v$ from 0 to 7. The top-left one is
flat; going right, the pattern alternates faster across the image, going down, faster
down it.

![The 64 cosine patterns of the 8×8 block: horizontal frequency 0 to 7 across, vertical frequency 0 to 7 down](../assets/generated/phash/basis.light.svg#only-light){ width="480" }
![The 64 cosine patterns of the 8×8 block: horizontal frequency 0 to 7 across, vertical frequency 0 to 7 down](../assets/generated/phash/basis.dark.svg#only-dark){ width="480" }

**4. Keep the low frequencies.** Of the 1024 coefficients, only the 8×8 block in the top
left corner goes into the hash, $F_{u,v}$ for $u, v = 0 \dots 7$. These are the patterns
with at most three and a half periods across the image: they say where the image is
light and where dark at the scale of its main shapes. On the example they are also the
largest coefficients, as the brighter corner of the map of all 1024 shows.

![The magnitude of all 32×32 DCT coefficients of the example on a log scale, with the 8×8 block outlined](../assets/generated/phash/dct-map.light.svg#only-light){ width="480" }
![The magnitude of all 32×32 DCT coefficients of the example on a log scale, with the 8×8 block outlined](../assets/generated/phash/dct-map.dark.svg#only-dark){ width="480" }

Recompression, noise and resizing change the image mostly in fine detail, which lives in
the coefficients outside the block. That is what pHash is built on.

**5. Threshold.** The threshold is the median $m$ of the 63 AC coefficients of the block,
raised by a tenth of a percent of their range:

$$
t = m + 0.001 \left( \max_{i \ge 1} F_i - \min_{i \ge 1} F_i \right) ,
\qquad
b_i = \begin{cases} 1 & F_i > t \\ 0 & F_i \le t \end{cases}
\qquad i = 0 \dots 63 ,
$$

with the block read row by row, $F_i = F_{\lfloor i/8 \rfloor,\, i \bmod 8}$. With 63
values the median is the 32nd smallest of them, so at most 31 AC bits are set: those
above the median, less any the margin catches.
DC takes part in the comparison but not in choosing $t$: it is the largest coefficient of
any ordinary image, so its bit is always 1. Why the margin, and why DC is left out of the
median but not out of the hash, is below.

![The 8×8 block of coefficients, with the cells above the threshold highlighted and DC outlined](../assets/generated/phash/block.light.svg#only-light){ width="480" }
![The 8×8 block of coefficients, with the cells above the threshold highlighted and DC outlined](../assets/generated/phash/block.dark.svg#only-dark){ width="480" }

**6. Pack the bits.** Coefficient $i$ sets bit $i$, so DC goes into the least
significant bit:

$$
h = \sum_{i=0}^{63} b_i \cdot 2^{\,i} .
$$

![The 64 bits of pHash on the example photograph as an 8×8 grid, a cell filled where its bit is set: where the coefficient is above the threshold](../assets/generated/phash/bits.light.svg#only-light){ width="420" }
![The 64 bits of pHash on the example photograph as an 8×8 grid, a cell filled where its bit is set: where the coefficient is above the threshold](../assets/generated/phash/bits.dark.svg#only-dark){ width="420" }

### Why a margin above the median

Every bit is a comparison with the median, so a coefficient that lies close to the median
is decided by whatever nudges it. On a photograph few do. On an image whose low
frequencies hold little — a smooth gradient, a regular pattern, a near-flat field — most
AC coefficients are close to zero, and so is their median: there, a bare median would
decide many bits by rounding. The margin moves the threshold just above that crowd and
sends all of it to 0 together.

Here are the 63 AC coefficients of the example and of the image of the tests' synthetic
corpus where they crowd the most, sorted, as distances from their median in units of
their range. The shaded band is the margin, and the coefficients in it are orange; the
scale is linear inside the band and logarithmic outside, so both the band and the spread
of the rest show.

![The 63 AC coefficients of two images sorted by value, as distances from their median, with the margin shaded](../assets/generated/phash/margin.light.svg#only-light)
![The 63 AC coefficients of two images sorted by value, as distances from their median, with the margin shaded](../assets/generated/phash/margin.dark.svg#only-dark)

--8<-- "docs/assets/generated/phash/margin-table.md"

On the photograph only the median itself lies in the band, and the margin changes no bit.
On the synthetic image nearly every coefficient does, and without the margin those bits
would be the float residue of a transform of zeros. Measured over 800 photographs, the
margin halves the share of different images that land within the distance that accepts
95 % of copies; the numbers, and the cost of it, are in
[provenance § 3](../algorithm-provenance.md#3-phash--dct-based-hash).

## Bit layout

Bit $i$ is coefficient $i$ of the block, row by row, from the least significant bit up.
In hexadecimal the hash therefore reads the block backwards: the last hex digit holds DC
and the next three coefficients of the top row, the first hex digit the last four of the
bottom row. Since the DC bit is set, the last hex digit is odd for any ordinary image.
--8<-- "docs/assets/generated/phash/dc.md"

![Which bit each coefficient of the block sets](../assets/generated/phash/bit-order.light.svg#only-light){ width="420" }
![Which bit each coefficient of the block sets](../assets/generated/phash/bit-order.dark.svg#only-dark){ width="420" }

## What changes the hash

The hash describes the coarse layout of light and dark. An edit that leaves the main
shapes where they are leaves the low frequencies, and the hash, alone; one that moves the
shapes moves every coefficient at once.

![Bits that differ from the original under fifteen transforms, on the example photograph](../assets/generated/phash/robustness.light.svg#only-light)
![Bits that differ from the original under fifteen transforms, on the example photograph](../assets/generated/phash/robustness.dark.svg#only-dark)

- **Recompression, resizing, blur and noise** act on fine detail, outside the block: the
  hash does not move, or moves by a bit at the strongest settings.
- **Brightness and contrast** scale the AC coefficients, and the median and the margin
  with them, so the bits stay until values start to clip at white. **Gamma** bends the
  values instead of scaling them, and moves a few bits.
- **Rotation and cropping** shift the shapes against the cosine patterns, and every
  coefficient changes with them. pHash follows them at least as steeply as aHash: it is
  not the algorithm for collections where images are rotated or reframed.

These are measurements on one photograph; the same edits over two whole corpora follow
below.

??? info "The numbers behind the chart"

    --8<-- "docs/assets/generated/phash/robustness-table.md"

??? info "How this was measured"

    Each transform is applied alone to the photograph above, and the edited copy is
    saved losslessly, as PPM (as a JPEG of the given quality for that panel). The library
    hashes the original and every copy, and compares each copy with the original by
    [`ph_similarity_digest()`](../api/compare.md#ph_similarity_digest). The chart shows
    $64 \times (1 - \text{similarity})$, which is the Hamming distance: how many of the
    64 bits the edit flipped. Below is the code that ran, not a copy of it.

    The edits, in Python with Pillow:

    ```python title="tools/site/measure/transforms.py"
    --8<-- "tools/site/measure/transforms.py:transforms"
    ```

    Writing the copies and handing them to the measuring tool:

    ```python title="tools/site/measure/robustness.py"
    --8<-- "tools/site/measure/robustness.py:measure"
    ```

    The measuring tool, linked against the library: it computes every algorithm's digest
    of the original, then of each copy, and compares the two by that algorithm's own
    metric.

    ```c title="tools/site/stages/measure.c"
    --8<-- "tools/site/stages/measure.c:measure"
    ```

    ```c title="tools/site/stages/measure.c"
    --8<-- "tools/site/stages/measure.c:compare"
    ```

    The number on the chart:

    ```python title="tools/site/measure/metric.py"
    --8<-- "tools/site/measure/metric.py:bits"
    ```

    To reproduce, `make site` builds the tool and redraws every figure. The tool can also
    be run by hand on any pair of images; it prints one JSON line per variant, with each
    algorithm's comparison:

    ```sh
    cmake --preset release && cmake --build --preset release --target site_stages
    build/release/site_stages measure reference.png variant.png …
    ```

### Over two corpora

The same fifteen edits, applied to every image of two corpora: 200 public-domain photographs
from Wikimedia Commons ([the list](../project/corpus.md)), and the 24 generated images the
library's tests measure ([methodology](../methodology.md#the-corpus)), which are not
photographs. Each line is the median over the corpus and the band around it holds the
middle half of its images.

![Bits that differ from the original under fifteen transforms, median and middle half over each corpus](../assets/generated/phash/robustness-corpus.light.svg#only-light)
![Bits that differ from the original under fifteen transforms, median and middle half over each corpus](../assets/generated/phash/robustness-corpus.dark.svg#only-dark)

On the photographs the picture is the single image's: rotation and cropping are the edits
that matter, and they move pHash's median further than aHash's; everything else moves it
by a few bits at most. The synthetic images are where pHash is weakest. Many of them are
regular patterns, checks, stripes and rings, whose block holds a few large coefficients
and many near zero, and there a degree of rotation, noise or heavy recompression moves
many bits.

### Copies and different images

Robustness alone proves little: a hash that never changes is perfectly robust. What makes
a hash useful is that copies of an image land closer together than different images do.
Here a *copy* is an original after one moderate edit (one strength of each of the fifteen,
listed under "How this was measured"), and *different images* are every pair of distinct
originals in the corpus.

![Distribution of bits that differ, for copies and for pairs of different images, in both corpora](../assets/generated/phash/separability.light.svg#only-light)
![Distribution of bits that differ, for copies and for pairs of different images, in both corpora](../assets/generated/phash/separability.dark.svg#only-dark)

Copies pile up at a few bits, different images spread around 32, half of the 64, where two
unrelated hashes are expected to fall. The dashed line is the distance that accepts 95 % of
the copies, and its label says how many different pairs it would accept as well. *d′* sums
up the gap in one number, the distance between the two means in units of their spread.

On photographs this is pHash's strength. Its copies sit a little further from the
original than aHash's, but different photographs land more tightly around 32 than with any of the other
64-bit hashes: the coarse layout of light and dark varies from photograph to photograph
the way independent bits would. The gap between copies and different images is the widest
of the four, and the threshold accepts the fewest pairs of different photographs. On the
synthetic images, where many hashes are decided by a few coefficients, the gap is the
narrowest of the four.

??? info "The numbers behind the charts"

    --8<-- "docs/assets/generated/phash/corpus-table.md"

??? info "How this was measured"

    For each corpus, every image goes through the fifteen edits above, and each copy is
    compared with its original exactly as on the single photograph. Every pair of
    distinct originals is compared too, by `site_stages pairs`. Below is the code that
    ran.

    The photographs are downloaded once and checked against the SHA-256 the manifest
    records for each:

    ```python title="tools/site/fetch_corpus.py"
    --8<-- "tools/site/fetch_corpus.py:fetch"
    ```

    Measuring a corpus, or taking the result from the cache when nothing that decides it
    has changed:

    ```python title="tools/site/measure/corpus.py"
    --8<-- "tools/site/measure/corpus.py:corpus"
    ```

    Comparing every pair of originals:

    ```c title="tools/site/stages/measure.c"
    --8<-- "tools/site/stages/measure.c:pairs"
    ```

    The edits that make a copy, and the numbers on the second chart:

    ```python title="tools/site/measure/separability.py"
    --8<-- "tools/site/measure/separability.py:copies"
    ```

    ```python title="tools/site/measure/separability.py"
    --8<-- "tools/site/measure/separability.py:separability"
    ```

    The synthetic corpus is generated by `make_base()` in
    `tests/src/synthetic_corpus.h`, the same code the tests use. `make site` measures
    both corpora and draws every figure.

### Edits that change the picture

The edits above are those a copy goes through. The ones here change what the picture
shows: a patch of the image's own top-left corner pasted over its center, covering 1 to
16 % of the frame; the hue of every pixel turned, which recolors the picture; and a
quarter turn, a half turn and a mirror image. Whether a hash should notice them depends
on what it is for: a search for copies wants to ignore a recoloring, a search for
retouched pictures wants to catch the patch.

![The example photograph with a patch over 4 and 16 % of the frame, its hue turned by 90 and 180 degrees, turned by 90 and 180 degrees, and mirrored](../assets/generated/edits/examples.light.svg#only-light)
![The example photograph with a patch over 4 and 16 % of the frame, its hue turned by 90 and 180 degrees, turned by 90 and 180 degrees, and mirrored](../assets/generated/edits/examples.dark.svg#only-dark)

Each panel shows how far the edited images land from their originals over both corpora.
The dashed line is the threshold of the chart above, the one that accepts 95 % of the
copies, in each corpus's color: an edited image below it would be taken for a copy.

![Bits that differ from the original for a patch, a hue rotation, and turns and a mirror, median and middle half over each corpus, against the threshold that accepts 95 % of copies](../assets/generated/phash/edits.light.svg#only-light)
![Bits that differ from the original for a patch, a hue rotation, and turns and a mirror, median and middle half over each corpus, against the threshold that accepts 95 % of copies](../assets/generated/phash/edits.dark.svg#only-dark)

- **A patch** moves pHash further than the area hashes. Every DCT coefficient of the block
  is a sum over the whole 32×32 grid, so a change anywhere reaches all 64 of them;
  over 16 % of the frame about one edited photograph in five no longer passes for a copy.
- **Turning the hue** hardly moves the hash on photographs, whose muted colors keep their
  luminance under a hue rotation. On the flat, saturated colors of the synthetic images
  it moves the hash far.
- **A turn or a mirror image** moves the hash as far as an unrelated image. A mirror
  reverses the sign of every cosine pattern that is odd from left to right, half the
  block, so it lands as far as a turn.

??? info "The numbers behind the chart"

    --8<-- "docs/assets/generated/phash/edits-table.md"

??? info "How this was measured"

    The same measurement as for the copies, over the same images: each edit is applied
    alone to the original, the copy is saved losslessly, and the library compares it with
    the original. The threshold is the one of the chart above, computed from the copies.
    Below is the code of the edits.

    ```python title="tools/site/measure/transforms.py"
    --8<-- "tools/site/measure/transforms.py:content_edits"
    ```

### What the DCT buys

pHash reads the same area grid as aHash, four times finer, and differs in what it
thresholds: aHash the 64 cells, pHash the 64 coarsest of the grid's 1024 cosine patterns.
Here are both, edit by edit, over both corpora, as the mean number of bits that differ
from the original:

![Mean bits that differ from the original for aHash and pHash under rotation, crop, gamma, noise and JPEG quality, over the photographs and the synthetic images](../assets/generated/phash/vs-ahash.light.svg#only-light)
![Mean bits that differ from the original for aHash and pHash under rotation, crop, gamma, noise and JPEG quality, over the photographs and the synthetic images](../assets/generated/phash/vs-ahash.dark.svg#only-dark)

- **Rotation and cropping move pHash further.** A shift moves the shapes against every
  cosine pattern at once, where it carries only the cells near an edge across aHash's
  mean.
- **Gamma moves pHash a little more** at the strongest settings: a tone curve changes the
  shape of the brightness, not only its scale, and the patterns follow.
- **Recompression and noise leave both alone on photographs.** On the synthetic images
  they move pHash far more: their low frequencies hold little (see the
  [margin](#why-a-margin-above-the-median)), and noise reaches the coefficients that
  crowd the threshold.

So the DCT does not make copies closer: on every corpus they sit further from the
original than aHash's, and the threshold that keeps 95 % of them is higher. What it buys
is in the different images. On the photographs the gap between copies and different
images is much wider than aHash's, and the threshold lets only 4 of the 19,900 pairs of
different photographs through; on the synthetic images the order is reversed:

--8<-- "docs/assets/generated/phash/vs-ahash-separability.md"

??? info "The numbers behind the chart"

    Mean bits that differ from the original, over each corpus:

    --8<-- "docs/assets/generated/phash/vs-ahash-table.md"

??? info "How this was measured"

    The values are those of the corpus charts above, from the same cached measurement,
    for both algorithms; the figure and the table take their mean over the corpus
    instead of the median, since the median of a small edit is 0 for both.

How the nine algorithms compare is on
[choosing an algorithm](choosing.md).

## Cost

pHash costs what aHash does, on a small image and on a large one (the times are in the
table at the top of the page). The 32×32 grid comes from the same cached area pass over
the grayscale image as aHash's, wHash's and BMH's, which is what grows with the image;
the transform that follows works on 1024 values whatever the image's size, and computes
only the 64 coefficients of the block, not all 1024.

??? info "How this was measured"

    --8<-- "docs/assets/generated/phash/timing-table.md"

    Each case runs once to warm up, then until it has run at least five times and for at
    least a second; the time is the minimum. The grayscale image and the area grid the
    library caches are dropped before every run, so each run is the first hash on a
    loaded image. The cases, and the timing loop:

    ```c title="tools/site/stages/timing.c"
    --8<-- "tools/site/stages/timing.c:time"
    ```

    The times are measured again only when the library, the tool or the machine changes:

    ```python title="tools/site/measure/timing.py"
    --8<-- "tools/site/measure/timing.py:timing"
    ```

## Parameters

[`ph_context_set_phash_params()`](../api/params.md#ph_context_set_phash_params) sets two
sizes:

| Parameter | Range | Default | Meaning |
|---|---|---|---|
| `dct_size` | `reduction_size` … 32 | 32 | the side of the grid of step 2 and of the transform |
| `reduction_size` | 4 … 8 | 8 | the side of the block of step 4; the hash has `reduction_size`² bits |

Hashes are comparable only when computed with the same parameters.

### reduction_size

A smaller `reduction_size` keeps fewer patterns: the threshold is the median of that
block's AC coefficients, and the bits go into the low `reduction_size`² bits of the
hash, row by row, the rest staying 0. Here is the example at both ends of the range:

![The 4×4 and the 8×8 block of the example's coefficients, with the bits each sets and the resulting hash](../assets/generated/phash/reduction.light.svg#only-light)
![The 4×4 and the 8×8 block of the example's coefficients, with the bits each sets and the resulting hash](../assets/generated/phash/reduction.dark.svg#only-dark)

The 4×4 block is the top-left corner of the 8×8 one, but its median is its own and its
bits are packed four to a row, so the two hashes do not share a bit layout. Over both
corpora, with the sizes 2 and 3 computed the same way, although the library refuses them:

![d′ and the share of different pairs within the threshold against reduction_size from 2 to 8, for both corpora](../assets/generated/phash/reduction-corpus.light.svg#only-light)
![d′ and the share of different pairs within the threshold against reduction_size from 2 to 8, for both corpora](../assets/generated/phash/reduction-corpus.dark.svg#only-dark)

- **On the photographs every smaller block separates worse.** Fewer patterns leave
  fewer ways for two photographs to differ: *d′* falls at each step down, and at 4 the
  threshold that keeps 95 % of the copies lets through a tenth of the different pairs,
  where at 8 it lets through 4 of 19,900.
- **Below 4 the hash is degenerate.** A 2×2 block leaves three AC bits, and most
  photographs share one of a handful of hashes; a 3×3 block still lets many different
  photographs collide. That is why 4 is the lower bound.
- **On the synthetic images the size hardly matters.** *d′* stays level from 4 to 8;
  the 4×4 block lets the fewest different pairs through there, and the most on the
  photographs.

??? info "The numbers behind the chart"

    --8<-- "docs/assets/generated/phash/reduction-corpus-table.md"

??? info "How this was measured"

    Every original of both corpora and its fifteen copies (those of the separability chart
    above) is hashed by `site_stages phash-variants` at every block size from 2 to 8 and
    at every `dct_size` of the next section. Each hash is computed from the block as in
    the steps above and, where the library accepts the parameters, checked against
    [`ph_compute_phash()`](../api/hash64.md#ph_compute_phash) with them. *d′* and the
    threshold are computed as for the corpus charts, over `reduction_size`² bits.

    ```c title="tools/site/stages/phash.c"
    --8<-- "tools/site/stages/phash.c:phash"
    ```

    ```c title="tools/site/stages/phash.c"
    --8<-- "tools/site/stages/phash.c:phash-variants"
    ```

    ```python title="tools/site/measure/corpus.py"
    --8<-- "tools/site/measure/corpus.py:variants"
    ```

    ```python title="tools/site/measure/separability.py"
    --8<-- "tools/site/measure/separability.py:variants"
    ```

### dct_size

`dct_size` is the side of the grid of step 2, and so of the transform; the block of step
4 is taken from whatever transform that is. At 32 the 8×8 block holds the lowest eighth
of the frequencies the grid can hold, and the detail finer than them lies in the
coefficients outside it. At 8 the block is the whole transform of an 8×8 grid, the grid
aHash reads, and whatever an edit changes in that grid reaches the hash. Here is the
example at four sizes:

![The example photograph's grid at dct_size 8, 16, 24 and 32, with the bits of the default block at each, the bits that differ from dct_size 32 outlined](../assets/generated/phash/dct-sizes.light.svg#only-light)
![The example photograph's grid at dct_size 8, 16, 24 and 32, with the bits of the default block at each, the bits that differ from dct_size 32 outlined](../assets/generated/phash/dct-sizes.dark.svg#only-dark)

On the example only the coarsest grid changes the hash. Over both corpora, with the mean
bits that the copies of three edits of fine detail move:

--8<-- "docs/assets/generated/phash/dct-corpus-table.md"

- **A smaller grid separates a little worse**, most on the synthetic images, and at 8
  the copies made by recompression, blur and noise move further: the block then takes
  the fine detail in.
- **It costs the same.** The time goes into the area pass over the image, which reads
  every pixel whatever the grid; the transform of at most 32×32 values is a small part
  of it. The times are in the table under [Cost](#cost).

The default, 32, is therefore also the best of the range.

## Settings that affect it

Five context settings change the pixels pHash reads.

| Setting | Effect on pHash |
|---|---|
| [`ph_context_set_gray_weights()`](../api/params.md#ph_context_set_gray_weights) | the grayscale formula of step 1 |
| [`ph_context_set_load_grayscale()`](../api/loading.md#ph_context_set_load_grayscale) | a JPEG decoder converts to grayscale itself ([measured](preparation.md#the-decoders-grayscale)), which can move a value by one level |
| [`ph_context_set_auto_orient()`](../api/loading.md#ph_context_set_auto_orient) | on by default: the hash describes the image as displayed, after its EXIF rotation |
| [`ph_context_set_alpha_mode()`](../api/loading.md#ph_context_set_alpha_mode) | how transparent pixels are composited before grayscale ([which background](preparation.md#which-background)) |
| [`ph_context_set_decode_scale()`](../api/loading.md#ph_context_set_decode_scale) | a JPEG read by libjpeg-turbo is decoded at ½, ¼ or ⅛ of its size ([measured](preparation.md#decoding-at-a-reduced-scale)); the 32×32 grid averages the smaller image into the same cells, and every hash stays within the threshold for copies at every scale |

A level here and there in the 32×32 grid moves every coefficient a little, and can tip
only one that lies near the threshold.

--8<-- "docs/assets/generated/phash/load-grayscale.md"

## In code

Loading an image and printing its pHash, with the decoder's grayscale, since pHash reads
nothing else:

```c title="examples/basic_hash.c"
--8<-- "examples/basic_hash.c"
```

## Revisions

--8<-- "docs/assets/generated/phash/revisions.md"

## Where it comes from

pHash has no paper. It is what the pHash library's `ph_dct_imagehash()` computes, written
by Evan Klinger and David Starkweather; the two careful descriptions of it, Christoph
Zauner's thesis (2010) and Neal Krawetz's "Looks Like It" (2011), are third parties
describing that code. The construction goes back to a DCT video hash by Coskun and Sankur
(2004). This implementation follows the code where it is
unambiguous: the 32×32 reduction, the type-II DCT with Zauner's matrix, the 8×8 block at
DCT(0,0), the median taken over the 63 AC coefficients only, and the strict `>`.

In that code DC keeps its bit and has no vote on the median, and since it is above that
median for any ordinary image, its bit is set and the hash is effectively 63 bits wide.
Zauner describes a block that starts at DCT(1,1) instead, as pHash's code had it from 2008
until May 2026.
Moving the block to (1,1) would give all 64 bits information; measured, it trades the
dead bit for coefficients that separate copies from different images worse, and the
block stays where pHash's code has it.

Three things differ from `ph_dct_imagehash()`. pHash smooths the image with a 7×7 mean
filter and then picks the nearest pixels; the exact area average here is a low-pass step of the same kind.
The margin of step 5 is this library's own, so the hash values are not pHash's. And the
bit order is this library's: the
[reverse of pHash's](../algorithm-provenance.md#bit-order-against-phash-and-imagehash). The comparison, with the
numbers behind each choice, is in
[provenance § 3](../algorithm-provenance.md#3-phash--dct-based-hash).

--8<-- "docs/assets/generated/timing/footnote.md"
