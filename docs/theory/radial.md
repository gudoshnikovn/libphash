---
title: 'Radial variance hash: the algorithm explained'
description: 'How the radial variance hash works: brightness variance along 180 lines through the center, compressed into 40 numbers; robustness to rotation, measured.'
image: assets/generated/social/radial.png
---

# Radial — Radial Variance Hash

Draw lines through the center of the image, one per degree, and measure how much the
brightness varies along each. The 180 variances form a profile of the image by angle:
high where a line crosses strong contrast, low where it runs along it. The digest is the
shape of that profile, compressed into 40 numbers. It describes how the picture is
organized around its center, not where its light and dark parts lie.

| | |
|---|---|
| **Call** | [`ph_compute_radial_hash()`](../api/digests.md#ph_compute_radial_hash), or [`PH_ALGO_RADIAL`](../api/algorithms.md#PH_ALGO_RADIAL) in [`ph_compute_digest()`](../api/algorithms.md#ph_compute_digest) |
| **Output** | digest of 40 bytes, compared with [`ph_radial_similarity()`](../api/compare.md#ph_radial_similarity), never bit by bit |
| **Source** | Christophe De Roover, Christophe De Vleeschouwer, Frédéric Lefèbvre and Benoît Macq, "Robust image hashing based on radial variance of pixels", 2005, as pHash implements it ([provenance](../algorithm-provenance.md#7-radial--radial-variance-hash)) |
--8<-- "docs/assets/generated/radial/cost-row.md"

## The steps

The defaults are 180 lines, a blur of σ = 1 and a gamma of 1.
[`ph_context_set_radial_params()`](../api/params.md#ph_context_set_radial_params) and
[`ph_context_set_gamma()`](../api/params.md#ph_context_set_gamma) set others,
[below](#parameters). Every picture on this page is computed by the library from the same
photograph, and the digest at the end is what `ph_compute_radial_hash()` returns for it.

![The stages of Radial on the example photograph: decoded, grayscale, blurred, and the lines through the center](../assets/generated/radial/pipeline.light.svg#only-light)
![The stages of Radial on the example photograph: decoded, grayscale, blurred, and the lines through the center](../assets/generated/radial/pipeline.dark.svg#only-dark)

**1. Grayscale.** Each pixel becomes one luminance value,

$$
Y = \left\lfloor \frac{38R + 75G + 15B}{128} \right\rfloor ,
$$

the same integer approximation of the ITU-R BT.601 weights as for every grayscale hash.
[`ph_context_set_gray_weights()`](../api/params.md#ph_context_set_gray_weights) changes them; [image preparation](preparation.md#grayscale) has why these weights.

**2. Reduce and blur.** When the shorter side exceeds 256 pixels, each output
pixel is the exact area-weighted mean of its source rectangle, rounded to the
nearest gray level. The shorter side becomes 256 and the longer side is scaled
by the same ratio and rounded to the nearest pixel. Smaller images keep their
size. A Gaussian blur with σ = 1 then runs along rows and columns, reaching
three pixels on either side. Edge pixels repeat beyond the frame.

**3. Gamma.** Each value $v$ becomes $\left(v / v_{\max}\right)^{\gamma} \cdot v_{\max}$,
where $v_{\max}$ is the brightest value of the blurred image, rounded to the nearest level.
At the default $\gamma = 1$ this is the identity, and the library skips it.

**4. Lines through the center.** For each angle $\theta_i = i \cdot 180° / 180$,
$i = 0 \dots 179$, the line crosses the center $((w-1)/2,(h-1)/2)$ of the
working grid. It runs from one edge to the opposite edge, including both
endpoints. Each line has $\min(4096,\max(w,h))$ evenly spaced samples by
default. Between pixel centers the value is bilinearly interpolated.
A horizontal line across a banner therefore includes both ends of the banner.

![The blurred photograph with every tenth line, two of them highlighted, and the gray levels along those two lines](../assets/generated/radial/projections.light.svg#only-light)
![The blurred photograph with every tenth line, two of them highlighted, and the gray levels along those two lines](../assets/generated/radial/projections.dark.svg#only-dark)

The highlighted lines are the ones with the largest and the smallest variance, and the
gray levels along them are on the right. The first runs from the dark soil to the bright
background, the whole range of the image; the second meets less contrast end to end.

**5. Variance along each line.** Over the $n$ points $p_1 \dots p_n$ read on line $i$,

$$
R_i = \frac{1}{n} \sum_k p_k^2 - \left( \frac{1}{n} \sum_k p_k \right)^2 ,
$$

the definition of the source. The 180 variances are the profile:

![The variance along each of the 180 lines, against its angle, with its mean dashed](../assets/generated/radial/profile.light.svg#only-light)
![The variance along each of the 180 lines, against its angle, with its mean dashed](../assets/generated/radial/profile.dark.svg#only-dark)

A line at $\theta$ and one at $\theta + 180°$ are the same line, so 180 angles cover every
direction once.

**6. Standardize.** With $\mu$ and $s$ the mean and the standard deviation of the 180
variances, each becomes

$$
x_i = \frac{R_i - \mu}{s} .
$$

This drops the overall level of the variances, which is the image's contrast, and keeps
their shape. If $\mu \le 10^{-6}$, or if $s$ is no more than 1 % of $\mu$
($s^2 \le 10^{-4} \mu^2$), the image has no angular structure, and the digest is 40 zero
bytes ([below](#no-angular-structure)).

**7. Transform.** A one-dimensional DCT-II, orthonormally scaled, gives the first 40
coefficients of the profile:

$$
X_k = c_k \sum_{i=0}^{179} x_i \cos\frac{\pi (2i + 1) k}{360},
\qquad c_0 = \sqrt{1/180},\; c_k = \sqrt{2/180},
\qquad k = 0 \dots 39 .
$$

Coefficient $k$ measures how much of the profile is a wave of $k/2$ cycles over the 180
degrees. $X_0$ is the profile's sum, zero after step 6. Forty coefficients keep the
waves up to 19.5 cycles, which is the outline of the profile without its finest wiggles:

![The standardized profile with the profile its 40 coefficients describe, and the 40 coefficients](../assets/generated/radial/dct.light.svg#only-light)
![The standardized profile with the profile its 40 coefficients describe, and the 40 coefficients](../assets/generated/radial/dct.dark.svg#only-dark)

**8. Quantize.** The coefficients are mapped onto bytes by their own range: with
$X_{\min}$ and $X_{\max}$ the smallest and the largest of the 40,

$$
\text{byte}_k = \left\lfloor 255 \cdot \frac{X_k - X_{\min}}{X_{\max} - X_{\min}} \right\rfloor .
$$

The largest coefficient always becomes 255 and the smallest 0. Multiplying the whole
profile by a constant changes no byte.

--8<-- "docs/assets/generated/radial/stage-numbers.md"

### No angular structure

A profile that hardly varies with the angle has no shape to describe. Standardizing it
would divide by a spread that is mostly rounding, and the digest would describe the
rounding: in the library's own measurement, such a digest correlates with that of the same
image plus a little noise at 0.4 to 0.7, where the digest of an image with structure
correlates at 0.94 or more. So below a spread of 1 % of the mean the library returns 40
zero bytes, and [`ph_radial_similarity()`](../api/compare.md#ph_radial_similarity)
refuses to compare it with anything, with
[`PH_ERR_NO_STRUCTURE`](../api/errors.md#PH_ERR_NO_STRUCTURE).

![Two synthetic images and the example photograph, each with its profile divided by its mean, against a band of 1 % around the mean](../assets/generated/radial/structure.light.svg#only-light)
![Two synthetic images and the example photograph, each with its profile divided by its mean, against a band of 1 % around the mean](../assets/generated/radial/structure.dark.svg#only-dark)

A blank image has zero variance. A centered disc can have angular structure
because a diagonal crosses more background than a horizontal line through
the same square frame. The relative bound also preserves faint stripes.

--8<-- "docs/assets/generated/radial/structure.md"

The bound and its measurement are in
[provenance § 7](../algorithm-provenance.md#7-radial--radial-variance-hash); what a
refused comparison means for a search is the caller's decision.

## Digest layout

Byte $k$ is coefficient $k$: byte 0 is the coefficient of the profile's mean, zero, and
lands wherever zero falls between $X_{\min}$ and $X_{\max}$; bytes 1 and 2 are the waves
of half a cycle and one cycle over the 180 degrees, and so on up to byte 39. In
hexadecimal ([`ph_digest_to_hex()`](../api/text.md#ph_digest_to_hex) writes byte 0
first) each pair of digits is one coefficient.

![The 40 coefficients with their smallest and largest marked, and the 40 bytes they become, each with its value in hexadecimal](../assets/generated/radial/bit-order.light.svg#only-light)
![The 40 coefficients with their smallest and largest marked, and the 40 bytes they become, each with its value in hexadecimal](../assets/generated/radial/bit-order.dark.svg#only-dark)

The bytes are numbers, not bits. Two digests are compared by
[`ph_radial_similarity()`](../api/compare.md#ph_radial_similarity): the Pearson
correlation of the two byte sequences, computed with the second shifted cyclically by
each of 0 to 39 places, and the largest of the 40. It runs from −1 to 1; 1 means the
same shape up to a shift.
[`PH_RADIAL_PCC_THRESHOLD`](../api/compare.md#PH_RADIAL_PCC_THRESHOLD), 0.9, is the cut
the source uses for "the same image". Hamming distance would count bits of numbers and
mean nothing, and the bit-vector functions refuse a digest of this kind.

## What changes the hash

The digest describes how contrast is spread over the directions through the center.
Anything that keeps that spread keeps the digest; anything that turns the image or
changes what lies near the center moves it.

![Peak correlation with the original under fifteen transforms, on the example photograph, with PH_RADIAL_PCC_THRESHOLD dashed](../assets/generated/radial/robustness.light.svg#only-light)
![Peak correlation with the original under fifteen transforms, on the example photograph, with PH_RADIAL_PCC_THRESHOLD dashed](../assets/generated/radial/robustness.dark.svg#only-dark)

- **Brightness, contrast and gamma** mostly scale the variances, and step 6 takes the
  scale out. What is left is a change in the profile's shape: where a brightening clips
  the light parts to white, or a strong gamma bends dark and light differently, the score
  approaches 0.9.
- **Recompression, noise and blur** change single pixels, which the blur of step 2 and
  the samples of each line average away.
- **Downscaling and cropping** change which parts of the image the lines cross.
  Area reduction brings large copies back to a common scale. Cropping moves the endpoints.
- **Rotation** turns every line onto another angle, and the score falls by a few
  hundredths per degree, below 0.9 within a few degrees. The section
  [Turning the image](#turning-the-image) explains why.

These are measurements on one photograph; the same edits over two whole corpora follow
below.

??? info "The numbers behind the chart"

    --8<-- "docs/assets/generated/radial/robustness-table.md"

??? info "How this was measured"

    Each transform is applied alone to the photograph above, and the edited copy is
    saved losslessly, as PPM (as a JPEG of the given quality for that panel). The library
    hashes the original and every copy, and compares each copy with the original by
    [`ph_radial_similarity()`](../api/compare.md#ph_radial_similarity), whose score is
    the number on the chart. Below is the code that ran, not a copy of it.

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

![Peak correlation with the original under fifteen transforms, median and middle half over each corpus](../assets/generated/radial/robustness-corpus.light.svg#only-light)
![Peak correlation with the original under fifteen transforms, median and middle half over each corpus](../assets/generated/radial/robustness-corpus.dark.svg#only-dark)

The short side of the synthetic images is 160 pixels. Halving them leaves
only 80 pixels across, so the blur covers twice as much of the picture.
Narrow stripes and checks can disappear. Both sets of rings have
measurable angular structure because the lines extend into the corners.

### Copies and different images

Robustness alone proves little: a hash that never changes is perfectly robust. What makes
a hash useful is that copies of an image land closer together than different images do.
Here a *copy* is an original after one moderate edit (one strength of each of the fifteen,
listed under "How this was measured"), and *different images* are every pair of distinct
originals in the corpus.

![Distribution of the peak correlation, for copies and for pairs of different images, in both corpora](../assets/generated/radial/separability.light.svg#only-light)
![Distribution of the peak correlation, for copies and for pairs of different images, in both corpora](../assets/generated/radial/separability.dark.svg#only-dark)

Copies pile up near 1. Different images do not spread around 0, as two unrelated
correlations would: the score is the best of 40 shifts, and the shape of most profiles,
a few broad waves, lets some shift line two of them up. The dashed line is the score that
accepts 95 % of the copies, and its label says how many different pairs it would accept
as well. *d′* sums up the gap in one number, the distance between the two means in units
of their spread.

In the [quality record](../benchmarks/quality.md), at a false-accept rate of
0.1%, Radial finds all 200 half-size copies and 199 of 200 cropped copies.
A border changes the ends of every line. Only 110 of 200 bordered copies
and 69 of 200 screenshots pass at that cutoff.

??? info "The numbers behind the charts"

    --8<-- "docs/assets/generated/radial/corpus-table.md"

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
16 % of the frame; the hue of every pixel turned, which recolors the picture; and a
quarter turn, a half turn and a mirror image. Whether a hash should notice them depends
on what it is for: a search for copies wants to ignore a recoloring, a search for
retouched pictures wants to catch the patch.

![The example photograph with a patch over 4 and 16 % of the frame, its hue turned by 90 and 180 degrees, turned by 90 and 180 degrees, and mirrored](../assets/generated/edits/examples.light.svg#only-light)
![The example photograph with a patch over 4 and 16 % of the frame, its hue turned by 90 and 180 degrees, turned by 90 and 180 degrees, and mirrored](../assets/generated/edits/examples.dark.svg#only-dark)

Each panel shows how far the edited images land from their originals over both corpora.
The dashed line is the threshold of the chart above, the one that accepts 95 % of the
copies, in each corpus's color: an edited image above it would be taken for a copy.

![Peak correlation with the original for a patch, a hue rotation, and turns and a mirror, median and middle half over each corpus, against the threshold that accepts 95 % of copies](../assets/generated/radial/edits.light.svg#only-light)
![Peak correlation with the original for a patch, a hue rotation, and turns and a mirror, median and middle half over each corpus, against the threshold that accepts 95 % of copies](../assets/generated/radial/edits.dark.svg#only-dark)

- **A patch** at the center is crossed by every one of the 180 lines, so it affects the whole
  variance profile. Radial notices it more than any part of the
  frame of the same size: on the photographs a patch over 9 % of the frame takes most
  edited images past the threshold.
- **Turning the hue** hardly moves the digest: the variances change little when the
  luminance does.
- **A half turn** leaves the digest where it was: every line maps onto itself. **A
  quarter turn** moves it as far as an unrelated image. **A mirror image** runs the
  profile backwards, which moves a photograph's digest far and leaves the symmetric
  patterns of the synthetic images in place; the next section has the reason.

??? info "The numbers behind the chart"

    --8<-- "docs/assets/generated/radial/edits-table.md"

??? info "How this was measured"

    The same measurement as for the copies, over the same images: each edit is applied
    alone to the original, the copy is saved losslessly, and the library compares it with
    the original. The threshold is the one of the chart above, computed from the copies.
    Below is the code of the edits.

    ```python title="tools/site/measure/transforms.py"
    --8<-- "tools/site/measure/transforms.py:content_edits"
    ```

### Turning the image

A half turn exchanges the endpoints of every line. The variance of those
samples stays the same. A quarter turn of a square moves the profile by 90
places. At other angles the profile only approximately shifts. Cropping and
the fill in newly exposed corners change what the ends of the lines see.

![The variance profile of the example photograph and of the photograph turned 15 degrees, and the second moved back into place](../assets/generated/radial/rotation-profile.light.svg#only-light)
![The variance profile of the example photograph and of the photograph turned 15 degrees, and the second moved back into place](../assets/generated/radial/rotation-profile.dark.svg#only-dark)

A shift of the profile is not a shift of its DCT
coefficients: moving a wave along changes how much of it each coefficient's cosine
catches, coefficient by coefficient. `ph_radial_similarity()` tries every cyclic shift of
the 40 bytes, as the source does, but shifting coefficient $k$ into the place of
coefficient $k + 1$ does not undo a turn. What remains is the tolerance of the
coefficients to a small change in the profile:

![Peak correlation of the rotated photograph with the original, for every whole degree from 0 to 180: computed on the digests, it falls below 0.9 within a few degrees and rises back at 180; the second curve compares the profiles](../assets/generated/radial/rotation.light.svg#only-light)
![Peak correlation of the rotated photograph with the original, for every whole degree from 0 to 180: computed on the digests, it falls below 0.9 within a few degrees and rises back at 180; the second curve compares the profiles](../assets/generated/radial/rotation.dark.svg#only-dark)

--8<-- "docs/assets/generated/radial/rotation-numbers.md"

On the [quality corpus](../benchmarks/quality.md), 85% of copies rotated by
2° pass at a false-accept rate of 0.1%. The cutoff for that result is about
0.925. The plots here use the reference threshold of 0.9. A larger turn can
move the coefficients enough to miss even when the profiles line up.

A mirror image is the same story: the line at $\theta$ becomes the line at
$180° - \theta$, so the profile runs backwards, and a profile read backwards has the same
even coefficients and the odd ones with their signs turned. A pattern symmetric about a
vertical axis has odd coefficients near zero, and its mirror image keeps the digest.
--8<-- "docs/assets/generated/radial/mirror.md"

??? info "The numbers behind the chart"

    --8<-- "docs/assets/generated/radial/rotation-table.md"

??? info "How this was measured"

    The photograph is turned by each whole degree from 1 to 180 with the rotation of the
    charts above; the tool computes the profile and the digest of each turned image,
    checks the digest against `ph_compute_radial_hash()`, and scores it against the
    original's with `ph_radial_similarity()`. The score on the profiles is the same
    formula applied to the 180 variances instead of the 40 bytes, computed in Python.
    The last column uses the public profile functions on the inscribed circle.

    ```python title="tools/site/pages/radial.py"
    --8<-- "tools/site/pages/radial.py:rotation"
    ```

    ```python title="tools/site/pages/radial.py"
    --8<-- "tools/site/pages/radial.py:similarity"
    ```

    ```c title="tools/site/stages/radial.c"
    --8<-- "tools/site/stages/radial.c:radial-profiles"
    ```

    The profile and the digest are computed from the stages as in the steps above, and
    each digest is checked against `ph_compute_radial_hash()`:

    ```c title="tools/site/stages/radial.c"
    --8<-- "tools/site/stages/radial.c:radial"
    ```

How the nine algorithms compare is on
[choosing an algorithm](choosing.md).

### Searching at any rotation

Use [`ph_compute_radial_profile()`](../api/digests.md#ph_compute_radial_profile)
when the same picture can appear at an arbitrary angle. It keeps one byte per
degree before the DCT. Each line spans the diameter of the centered inscribed
circle. Turning the picture then moves the same features along the angle axis
without bringing the corners into view. Resampling and blur can still change
the values. A crop that moves the center can disrupt the match, and differences
near the ends of a panorama may go unseen.

The working grid, blur, gamma, standardization and byte scaling follow Radial.
Each diameter has as many samples as the shorter working side has pixels.
The angle and sample counts are fixed. Store the whole
`ph_radial_profile_t` separately from the 40-byte digest, with the same preparation
settings for indexing and lookup: 180 bytes of `data`, the `revision` and three zero bytes.
The revision is [Radial's](../api/algorithms.md#ph_algorithm_revision), whose working image
the profile shares.

[`ph_radial_profile_similarity()`](../api/compare.md#ph_radial_profile_similarity)
tries all cyclic shifts and returns the highest Pearson correlation. Pass zero
for rotations alone or a nonzero third argument to try reflections too.
The latter doubles the number of shifts and can raise scores for unrelated
pictures. Measure a cutoff for the chosen policy on your own pairs. A constant
profile gives `PH_ERR_NO_STRUCTURE`, two profiles of different revisions
`PH_ERR_REVISION_MISMATCH`, and one without a revision, such as an all-zero struct,
`PH_ERR_INVALID_ARGUMENT`. Each leaves the score untouched.

## Cost

Grayscale conversion and area averaging read the source pixels. Blur runs on
the working grid with seven taps per axis at σ = 1. A 5472×3648 photograph
therefore needs a 384×256 blur and 180 × 384 bilinear samples. The transform
takes 40 sums of 180 terms. Very wide panoramas still cost more to blur.

??? info "How this was measured"

    --8<-- "docs/assets/generated/radial/timing-table.md"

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

[`ph_context_set_radial_params()`](../api/params.md#ph_context_set_radial_params) sets the
lines and the blur, and [`ph_context_set_gamma()`](../api/params.md#ph_context_set_gamma)
the gamma, which no other hash reads.

| Setting | Values | Default | Meaning |
|---|---|---|---|
| `projections` | 40 … 4096 | 180 | the number of lines, spread over 180° |
| `samples` | 0, 2 … 4096 | 0: longer working side, capped at 4096 | the points read on each line |
| `sigma` | above 0, up to 64/3 | 1 | the blur of step 2 |
| `gamma` | above 0.001, up to 1000 | 1 | the gamma of step 3 |

Digests are comparable only when computed with the same settings. All of them give the
same 40 bytes, so a comparison cannot tell that two digests were computed differently.

The bounds come from the steps. Fewer than 40 lines would give fewer than 40
coefficients. One point on a line has no variance, so every image would have no
structure; two is the least that can vary. At σ above 64/3 the blur's kernel would need
more than the 64 taps a side it holds. The upper bounds on lines and points stop a
setting taken from an untrusted source from costing seconds per call, past the point
where the digest stops changing ([below](#projections-and-samples)).

How each setting separates copies from different images is measured over both corpora,
with the copies of [the chart above](#copies-and-different-images).

### sigma

Sigma is measured after area averaging. A 512×512 image and a 2048×2048
copy both reach the blur at 256×256. A wider kernel smooths away more of the
fine structure that distinguishes nearby lines.

![The example photograph blurred at sigma 3.5, 1 and 8, and the three standardized profiles](../assets/generated/radial/sigma.light.svg#only-light)
![The example photograph blurred at sigma 3.5, 1 and 8, and the three standardized profiles](../assets/generated/radial/sigma.dark.svg#only-dark)

The profile keeps its broad shape at every σ: the lines cross the same large structures,
and step 6 takes out the overall drop in variance a wider blur brings. Its details move,
and with them the digest. Over the corpora:

--8<-- "docs/assets/generated/radial/sigma-corpus.md"

Of these three settings, σ = 1 separates copies from different images best
on both corpora. The difference is easiest to see on synthetic images. At
95% recall, widening the blur from 1 to 3.5 raises the share of different
pairs that pass from 34% to 49%. Narrow stripes and checks lose contrast
when the blur extends across several of them.

### projections and samples

More lines and more points per line estimate the same profile more finely. The
digest settles quickly; the time grows with the product of the two:

![Time against the number of lines and points, on a 400×400 and a 20 Mpx image, and how close the example's digest comes to that of the finest grid](../assets/generated/radial/grid.light.svg#only-light)
![Time against the number of lines and points, on a 400×400 and a 20 Mpx image, and how close the example's digest comes to that of the finest grid](../assets/generated/radial/grid.dark.svg#only-dark)

The dashed line marks the automatic sample count, which `samples = 0` selects. The other
settings in the table use a fixed point count.

--8<-- "docs/assets/generated/radial/grid-table.md"

--8<-- "docs/assets/generated/radial/grid-corpus.md"

### gamma

Gamma bends the gray levels before the lines read them: below 1 it lifts the dark parts,
above 1 it deepens them.

![The example photograph after the blur, with gamma 0.5, 1 and 2, and the three standardized profiles](../assets/generated/radial/gamma.light.svg#only-light)
![The example photograph after the blur, with gamma 0.5, 1 and 2, and the three standardized profiles](../assets/generated/radial/gamma.dark.svg#only-dark)

--8<-- "docs/assets/generated/radial/gamma-corpus.md"

Neither gamma separates differently from the default on either corpus. The default, 1,
is pHash's, and the library skips the step at it. The formula of step 3 is pHash's too, so
a gamma taken from a pHash configuration means the same here. Gamma is Radial's alone:
none of the implementations the library follows applies it to another hash, and no other
hash reads the setting.

??? info "How the settings were measured"

    Each original and its fifteen copies are hashed under every setting by
    `site_stages radial-variants`, through `ph_compute_radial_hash()`. The scores are
    computed from the digests by the same formula as `ph_radial_similarity()`, in Python
    (above, under [Turning the image](#turning-the-image)); the default's *d′* is checked
    against the corpus charts, which take the library's own scores. *d′*, the threshold
    and the share of different pairs are computed as for the corpus charts.

    ```python title="tools/site/measure/corpus.py"
    --8<-- "tools/site/measure/corpus.py:variants"
    ```

    ```c title="tools/site/stages/radial.c"
    --8<-- "tools/site/stages/radial.c:radial-variants-list"
    ```

    ```c title="tools/site/stages/radial.c"
    --8<-- "tools/site/stages/radial.c:radial-variants"
    ```

## Settings that affect it

Five context settings change the pixels Radial reads, besides its own parameters.

| Setting | Effect on Radial |
|---|---|
| [`ph_context_set_gray_weights()`](../api/params.md#ph_context_set_gray_weights) | the grayscale formula of step 1 |
| [`ph_context_set_load_grayscale()`](../api/loading.md#ph_context_set_load_grayscale) | a JPEG decoder converts to grayscale itself ([measured](preparation.md#the-decoders-grayscale)), which can move a value by one level |
| [`ph_context_set_auto_orient()`](../api/loading.md#ph_context_set_auto_orient) | on by default: the digest describes the image as displayed, after its EXIF rotation; a photograph stored on its side and read without it scores as an unrelated image |
| [`ph_context_set_alpha_mode()`](../api/loading.md#ph_context_set_alpha_mode) | how transparent pixels are composited before grayscale ([which background](preparation.md#which-background)) |
| [`ph_context_set_decode_scale()`](../api/loading.md#ph_context_set_decode_scale) | a JPEG read by libjpeg-turbo is decoded at ½, ¼ or ⅛ of its size ([measured](preparation.md#decoding-at-a-reduced-scale)); the working grid can change when the shorter decoded side falls below 256 pixels |

A level here and there is averaged away by the blur and the samples of a line.

--8<-- "docs/assets/generated/radial/load-grayscale.md"

## In code

Radial returns a digest, like mHash, BMH and the two color hashes. This example computes
all five for two images and compares each pair with the function its kind calls for,
Radial's through [`ph_radial_similarity()`](../api/compare.md#ph_radial_similarity),
which reports an image with no angular structure instead of a score, and shows that a
bit-vector comparison refuses a Radial digest:

```c title="examples/digest_and_metrics.c"
--8<-- "examples/digest_and_metrics.c"
```

## Revisions

--8<-- "docs/assets/generated/radial/revisions.md"

## Where it comes from

The radial variance hash is the algorithm of "Robust image hashing based on radial
variance of pixels" by Christophe De Roover, Christophe De Vleeschouwer, Frédéric
Lefèbvre and Benoît Macq (ICIP 2005), which improved the authors' earlier RASH. The paper
is paywalled; its steps are known from a workshop paper by the same authors, "Key-frame
radial projection for robust video hashing" (2005), and from Christoph Zauner's thesis
(2010), which describes pHash's implementation: the variance along 180 lines, a DCT of that profile,
the first 40 coefficients, and comparison by the peak of the cross-correlation. pHash
supplies the blur, the gamma, the standardization, the quantization and the threshold of
0.9. The library uses the whole line, as the source defines it, with bilinear samples in
place of a one-pixel strip. It also reduces large images, and takes σ = 1, which pHash's
authors suggest. The comparison uses symmetric
Pearson correlation. See [provenance § 7](../algorithm-provenance.md#7-radial--radial-variance-hash).

--8<-- "docs/assets/generated/timing/footnote.md"
