---
title: 'Verification methodology: how the hashes are checked'
description: 'What libphash treats as a correct hash and how it checks it: the premise, the criterion for a defect, formula checks on intermediate values, and the corpora.'
---

# Verification methodology

What this project treats as correct and how it checks it, so that a disagreement about a
hash value has somewhere to be resolved. What each algorithm's source says and where the
library differs from it is in [Algorithm provenance](algorithm-provenance.md); the sources
themselves are listed in [References](references.md).

## The premise: what problem this library solves

Everything below follows from one premise:
**`libphash` is a deduplication library for a collection its operator controls.** Finding
copies and near-copies, clustering, cache keys. There is no adversary in its threat model.

The premise decides what "correct" can mean here. It also answers two questions.

**Why not a keyed algorithm from the literature.** Much of the peer-reviewed work on image
hashing is about *authentication*, a perceptual analogue of a message authentication code.
Venkatesan et al. ([VKJM00](references.md#vkjm00)) state the goal as "to make hash values
on a set of distinct inputs pairwise independent", even when an adversary generates the
inputs, and their hash takes a secret key; they call randomized rounding "the crucial
source of randomness (or entropy) in the hash function's output". Monga and Evans
([ME06](references.md#me06)) quantize probabilistically, with randomness a secret key can
seed, for the same purpose.

Deduplication needs the opposite: the same image must give the same value on every machine
that ever sees it, years apart, with no shared secret. Pinning the key of such an algorithm
to a public constant does not adapt it. It removes the property the paper is about, and
what remains is a descriptor the paper does not vouch for.

**What stands in for a paper where there is none.** wHash comes from its author's code and
blog post, and ColorHash follows a paper that could not be read. For these two there is no
specification to conform to, so they are judged by measurement: whether the hash is a good
descriptor is a question the [properties below](#measurable-properties) answer.

**What the premise forbids.** No claim, anywhere in this repository, that a hash resists
deliberate manipulation. [Perceptual hashing](theory/perceptual-hashing.md#what-a-perceptual-hash-is-not)
states the exclusion for users and cites the attack, which covers learned hashes too. A
different threat model would reopen this section before any algorithm is chosen.

## The criterion for a defect

A difference is a defect when it **contradicts a formula or step stated by the primary
source**, or when it **measurably worsens one of the properties below**. Which source is
primary is decided by the [source trust ranking](algorithm-provenance.md#source-trust-ranking).

A difference from a third-party implementation is not, on its own, a defect. BMH is the
worked example: OpenCV's implementation thresholds at the mean of the image, the paper at
the median of the blocks, and a comparison with OpenCV could only have reported the
paper's rule as a fault.

Cross-checking against another library is a signal that something moved, never a criterion
for whether it should have. The build gates on formula checks, on the measured properties
and on golden hashes, which catch an unintended change of value.

## Checking formulas, not outputs

Where a source states a formula, the check is on the **intermediate quantity**, on
synthetic input whose correct answer is computed by hand or by an independent definition. A
mismatch there is unambiguous. A mismatch in the final bits of a photograph's hash is not:
it could be the resampler, the grayscale weights, rounding, or the algorithm.

| Algorithm | What is checked | Where |
|---|---|---|
| pHash | The DCT-II matrix against Zauner's equation 3.3 (row 0 scaled to make it orthonormal), its orthonormality, and the 2-D transform against a direct evaluation of the definition, a constant image and a single cosine | `test_formula_conformance.c` |
| wHash | Both modes bit for bit against an integer reference with its own block sums and median, on images whose sides need no resampler | `test_whash.c` |
| mHash | The kernel against the formula of the operator, and the block sums against the definition evaluated pixel by pixel in double | `test_mhash.c` |
| BMH | Block means against an exact area-weighted mean, on multiples of the grid and off them, and the threshold at the median | `test_formula_conformance.c` |
| Radial | The variance along a line, the 1-D DCT against its definition, and the similarity against the definition of the correlation | `test_radial.c`, `test_formula_conformance.c` |
| ColorHash | The bin of every color, the counts against a plain count, and the intersection | `test_color_hash.c` |
| ColorMoments | Mean, standard deviation and skewness against a distribution with hand-computed moments, one of them with a negative third moment | `test_formula_conformance.c` |

Where the code departs from a source on purpose, the test says so in a comment and asserts
the implemented behavior.

## Measurable properties

For everything a source does not specify, correctness is replaced by three measurable
properties:

- **Robustness**: the same image after a benign transformation hashes close by.
- **Discrimination**: different images hash far apart.
- **Separability**: the two distributions above do not overlap. This is the one that
  matters; either of the first two is trivial alone (a constant hash is perfectly robust).

Separability is reported by two numbers, over the copies of each image and all pairs of
different images of a corpus:

- ***d′*** is the gap between the two mean distances in units of their pooled spread,
  $\sqrt{(\sigma_1^2 + \sigma_2^2)/2}$. Higher is better. It sums up both distributions,
  but not their tails.
- **False pairs at 95 % of copies** is the share of pairs of different images that the
  threshold accepting 95 % of the copies lets through as well. Lower is better, and it
  reads the tail, where a deduplication goes wrong.

[Comparing hashes](theory/comparing.md#choosing-a-threshold) draws both for every algorithm
and shows how a threshold follows from them. The
[hash quality record](benchmarks/quality.md) adds the reading an application needs: the
share of copies found when at most one pair of different photographs in a thousand is let
through. A threshold is set from a measurement, never by eye.

`tests/src/test_hash_properties.c` holds *d′*, with the mean distances behind it, to
recorded values for eight of the algorithms, all but ColorMoments; the quality record
covers all nine.

## The corpus

A **generated synthetic corpus**: 24 images produced deterministically from a fixed seed by
`make_base()` in `tests/src/synthetic_corpus.h`. It works with no network, adds nothing to
the repository's size and reproduces identically in CI and on a developer's machine.

The cost is that synthetic images do not represent photographs. A number measured on this
corpus describes the algorithm's behavior on the corpus: it detects a regression and
compares two implementations of one algorithm. It is **not** evidence about recall on real
pictures.

**Resolution.** Every feature size in `make_base()` (checkerboard cells, stripe widths, ring
periods, disc radii) is a fraction of the frame, so resolution and structural fineness are
independent. The corpus is 160×160, deliberately not equal to the size any algorithm
reduces to. mHash enlarges it 3.2× to reach 512, which understates mHash somewhat. Numbers
measured on this corpus are comparable at one resolution, with one set of transforms, and
nowhere else: the property test applies seven transforms to each image and the site's charts
fifteen, so their *d′* differ.

### The photographs

How an algorithm behaves on photographs is measured on two more corpora, neither of which
the tests read:

- **200 photographs from Wikimedia Commons**, each under CC0 or in the public domain,
  listed with its source, author, license and SHA-256 in `tools/site/corpus_photos.tsv`
  and on the [photo corpus](project/corpus.md) page. The site's charts and the quality
  record use them.
- **Product pictures from Amazon Berkeley Objects**, several views of each product, listed
  on the [product corpus](project/products.md) page. The quality record uses them: near
  look-alikes are the hard case for a low rate of false pairs.

Only the site's build and the quality record download them, into a cache outside the
repository, from a copy at a fixed commit, checking each file against its digest. Every
chart carries the name of the corpus it was drawn from.
