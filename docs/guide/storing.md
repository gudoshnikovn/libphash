---
title: 'Storing perceptual hashes and searching them at scale'
description: 'What to store beside a perceptual hash to keep it comparable, how to store each kind, what a search over stored hashes costs, and how an index cuts it.'
---

# Storing and searching hashes

A hash is computed once and compared many times: it is stored with the record of its
image, and a new image's hash is searched for among the stored ones. This page says what
has to be stored beside a hash for it to stay comparable, how each algorithm's hash is
stored, what a search by comparing with every stored hash costs, measured, and how an
index cuts that cost when it grows too large. The library hashes and compares; storage
and indexes belong to the program.

Three calls cover most collections:

1. **Hash** the files with a [`ph_batch_t`](batch.md), any of the nine algorithms in one
   run. [`ph_batch_get_hashes()`](../api/batch.md#ph_batch_get_hashes) copies the 64-bit
   hashes out as `uint64_t`, ready to store.
   [`ph_batch_get_digest()`](../api/batch.md#ph_batch_get_digest) returns any other digest,
   and [`ph_digest_to_hex()`](../api/text.md#ph_digest_to_hex) its text.
2. **Store** [`ph_algorithm_revision()`](../api/algorithms.md#ph_algorithm_revision) next
   to a 64-bit hash. A digest already states its algorithm and revision.
3. **Search** the 64-bit hashes with
   [`ph_hamming_distance_within()`](../api/compare.md#ph_hamming_distance_within), and
   digests with
   [`ph_digest_column_compare_many()`](../api/compare.md#ph_digest_column_compare_many):

```c title="examples/compare_many.c"
--8<-- "examples/compare_many.c:search"
```

[Compare a collection](batch.md#compare-a-collection) has the rest of this program.

## What a hash does not record

A `uint64_t` hash holds the hash's bits and nothing about how they were computed; a
`ph_digest_t` holds its bits, its kind, and the algorithm and revision that computed it.
Two hashes are comparable only when five things are the same for both, and a 64-bit hash
records none of them:

- **The algorithm.** A digest states it, and the comparisons refuse two digests of
  different algorithms; the four 64-bit hashes state nothing: an aHash compared with a
  pHash returns a distance like any other.
  [`ph_algorithm_name()`](../api/algorithms.md#ph_algorithm_name) gives each algorithm a
  stable name to store, and
  [`ph_algorithm_from_name()`](../api/algorithms.md#ph_algorithm_from_name) reads it back.
- **The settings that change the value**, every one except the size limit
  ([Configuring a context](configuring.md#settings-that-change-the-hash) lists them).
  No hash records them.
- **The algorithm's revision.** A release that changes what an algorithm computes raises
  its [revision](../api/algorithms.md#ph_algorithm_revision) and says so in the
  [changelog](../project/changelog.md), so only that algorithm's stored hashes are to be
  recomputed. A digest states its revision, and two digests of different revisions are
  refused with `PH_ERR_REVISION_MISMATCH`; next to a 64-bit hash, store
  `ph_algorithm_revision()`.
- **The decoder revision.** For encoded images, save the string returned by
  [`ph_decoder_revision()`](../api/build.md#ph_decoder_revision) for the input format.
  A change means the decoder may produce different pixels. Raw pixel inputs bypass it.
- **The JPEG decoder.** libjpeg-turbo and stb_image decode a JPEG to slightly different
  pixels, and hashes from the two are compared by distance, never by equality
  ([Same hash on every machine](../theory/comparing.md#same-hash-on-every-machine)).
  [`ph_get_build_features()->native_jpeg`](../api/build.md#ph_get_build_features) says which one the build has.

A collection computed in one run with one configuration stores these once, beside it,
as the program of [Finding duplicate images](find-duplicate-images.md#the-program) prints
them on its first line; a collection that grows over years
of upgrades stores them with every hash, or at least the revision.

## How each hash is stored

--8<-- "docs/assets/generated/storing/formats.md"

**The four 64-bit hashes** fit an integer column. In a column of signed 64-bit integers, a
hash with its top bit set, above `INT64_MAX`, is stored as the negative number with the
same bits: it reads back unchanged, and the XOR and bit count of a Hamming
distance give the same answer on either. Copy the bits with `memcpy()` rather than
converting the value, as C leaves the conversion of a `uint64_t` above `INT64_MAX` to
`int64_t` to the implementation. As text,
[`ph_hash_to_hex()`](../api/text.md#ph_hash_to_hex) writes 16 lowercase digits, the most
significant first; two hashes are equal exactly when their texts are.

**A digest** is stored as the text of
[`ph_digest_to_hex()`](../api/text.md#ph_digest_to_hex), its algorithm and revision,
its kind and its bytes, and read back by
[`ph_digest_from_hex()`](../api/text.md#ph_digest_from_hex) with all three restored
([Hashes as text](../theory/comparing.md#hashes-as-text)). Stored as bytes instead, it
takes columns for the algorithm, the revision, the kind and the `size` bytes of `data`,
not the whole struct: a `ph_digest_t` takes 136 bytes whatever its size. Reading the
bytes back means filling a zeroed `ph_digest_t` and setting `size`, `kind`, `algorithm`
and `revision`; a digest whose `kind` is left at zero is compared with any other without
the kind check, and one whose `revision` is left at zero without the algorithm and
revision checks.

## Searching stored hashes

A search keeps the stored hashes within a threshold of a query's hash; the threshold is
the collection's own ([Choosing a threshold](../theory/comparing.md#choosing-a-threshold)).
Comparing every pair of a collection of $n$ hashes is $n(n-1)/2$ comparisons, and looking
up one new image is $n$: a **linear scan**, the simplest search there is, and exact,
since it compares with every stored hash. [Finding duplicate images](find-duplicate-images.md)
does it for every pair of a set of files, and joins the close ones into groups.

### What a linear scan costs

Each row is one comparison function, timed over a large stored set of its algorithm's
digests, with one query compared with every one of them.[^cost] The two columns on the
right multiply the time of one comparison out, for a query against a million stored
hashes and for every pair of a hundred thousand.

--8<-- "docs/assets/generated/storing/scan.md"

- **A 64-bit hash is the cheapest to search.** For
  [`ph_hamming_distance()`](../api/compare.md#ph_hamming_distance), the call costs more
  than the comparison it makes: the same XOR and bit count written into the search loop,
  where the compiler can inline them, runs several times faster over the same array. A
  program that scans a large collection keeps its 64-bit hashes in a `uint64_t` array and
  passes the whole array to
  [`ph_hamming_distance_within()`](../api/compare.md#ph_hamming_distance_within), whose loop
  is inside the library ([Compare a collection](batch.md#compare-a-collection)).
- **A digest costs more than its bytes.**
  [`ph_hamming_distance_digest()`](../api/compare.md#ph_hamming_distance_digest) and the
  other digest functions check both digests' kind and size before comparing, and every
  `ph_digest_t` in an array takes its 136 bytes. An 8-byte digest is several times slower
  to scan than the same hash as a `uint64_t`, and BMH's and mHash's digests, at 32 and 72
  bytes, cost about the same as each other.
- **Radial and ColorHash are the exceptions.** Radial's peak correlation is a
  correlation at every cyclic shift of one digest against the other, a product for every
  pair of their coefficients, 1600 of them for 40 bytes, where a Hamming distance is a few
  word operations ([Radial: peak correlation](../theory/comparing.md#radial-peak-correlation));
  ColorHash's intersection passes over its 108 bins twice and divides. Either comparison
  costs as much as a few dozen Hamming distances, and a search by it takes as many times
  longer.
- **Every pair grows with the square of the collection.** A query against a million stored
  hashes is a million comparisons; every pair of a hundred thousand is five billion, and
  the last column is longer than the one before it by the same factor of five thousand.
  Past that, a program either narrows the candidates before comparing them (an index,
  below) or compares only each new image with the collection, not the collection with
  itself.

??? info "How this was measured"

    `site_stages scan` fills an array with 2²⁰ pseudo-random 64-bit hashes, or 2¹⁶
    digests of one algorithm's size and kind with random bytes, and compares one query
    with every element, counting those within a fixed distance so that no comparison is
    left out. These functions take the same time whatever the values; Radial would stop
    early on a digest with no variance, and random bytes always have some. Each scan runs
    once to warm up and then at least 5 times and 1 second; the table gives the fastest
    run, divided by the number of comparisons. Below is the code that ran, not a copy of it.

    ```c title="tools/site/stages/timing.c"
    --8<-- "tools/site/stages/timing.c:scan"
    ```

    ```python title="tools/site/measure/timing.py"
    --8<-- "tools/site/measure/timing.py:timing"
    ```

    ```sh
    cmake --preset release && cmake --build --preset release --target site_stages
    build/release/site_stages scan
    ```

### An index

An index finds the stored hashes within a threshold of a query without comparing it with
all of them. The library has none, and the two ideas below are for a program to build
over its own storage. Both are for the bit hashes, whose Hamming distance is a true
distance; they find exactly the hashes a linear scan would.

**Multi-index hashing** cuts every 64-bit hash into blocks, for example four of 16 bits,
and keeps one table per block that maps the block's value to the hashes that have it.
If two hashes differ in at most $t$ bits, the differences fall into four blocks, so at
least one block differs in at most $\lfloor t/4 \rfloor$ bits. A query therefore looks up,
in each of the four tables, every block value within $\lfloor t/4 \rfloor$ bits of its
own; whatever it finds is a candidate, and a full Hamming distance decides.

```mermaid
flowchart LR
    Q[Query hash] --> B1[Bits 63–48]
    Q --> B2[Bits 47–32]
    Q --> B3[Bits 31–16]
    Q --> B4[Bits 15–0]
    B1 & B2 & B3 & B4 --> L["Look up values within ⌊t/4⌋ bits<br>in that block's table"]
    L --> C[Candidates]
    C --> V["Hamming distance ≤ t?"]
```

How far a lookup reaches depends on the threshold. Here are the thresholds that accept
95 % of the copies of each corpus ([Choosing a threshold](../theory/comparing.md#choosing-a-threshold)),
and what each lookup has to read:

--8<-- "docs/assets/generated/storing/index.md"

At these thresholds a lookup reads thousands of values in each of the four tables, and an
index of four blocks saves little. A stricter threshold is what makes it fast: at pHash's
13 bits, the [cutoff for a false-accept rate of 0.1
%](../benchmarks/quality.md#operating-point-at-far--10³), each block is looked up within 3
bits, 697 values, and at 7 bits within 1, 17 values. More, shorter blocks lower the
radius, down to exact lookups once there are more blocks than the threshold has bits; but
a shorter block is shared by more stored hashes, and each of them is a candidate to
verify.

**A BK-tree** uses the triangle inequality of the Hamming distance. Every node holds a
hash, and its children are filed under their distance from it. A query at distance $d$
from a node can only have answers among the children filed under $d - t$ to $d + t$, so
the others, with everything under them, are skipped. How much is skipped depends on the
threshold and on how the stored hashes spread: a threshold near half the bits skips almost
nothing. It is measured on the collection, against the linear scan it replaces.

```mermaid
flowchart TD
    R["Root hash"] -->|"distance 3"| A[Hash]
    R -->|"distance 9"| B[Hash]
    R -->|"distance 21"| C[Hash]
    A -->|"distance 2"| D[Hash]
    B -->|"distance 5"| E[Hash]
```

## When the library or the settings change

A stored hash stays comparable as long as the five things above stay the same. When one
of them changes:

- **A setting or the algorithm**: every stored hash of that algorithm is recomputed with
  the new configuration. Hashes from two configurations are never compared with each
  other; the number such a comparison returns measures nothing.
- **The library version**: only the algorithms the changelog names change their values,
  and only their hashes are recomputed.
  [From 2.0 to 2.1](migration.md#from-20-to-21) lists them for 2.1, with how to mark the
  digests saved by 2.0, which state no revision.
  [Strategy for an existing hash database](migration.md#strategy-for-an-existing-hash-database)
  has three ways to recompute, from everything at once to each hash the next time it is read.
- **The JPEG decoder**: the hashes of some JPEG files move by small amounts
  ([Same hash on every machine](../theory/comparing.md#same-hash-on-every-machine)), which
  a search by threshold tolerates and a search by equality does not.

--8<-- "docs/assets/generated/timing/footnote.md"
