---
title: 'Hashing many images in parallel'
description: 'Hash many images on a thread pool with ph_batch_t, take the results out, compare them with a query in one call, and choose the workers and their memory.'
---

# Hashing many files

A batch hashes many images on a pool of worker threads. Which call to take:

| To do | Call |
|---|---|
| Hash files, buffers or pixels with any of the nine algorithms | [`ph_batch_t`](#several-algorithms-per-image) |
| Take the 64-bit hashes out as `uint64_t` | [`ph_batch_get_hashes()`](../api/batch.md#ph_batch_get_hashes) |
| Find the stored hashes close to a query | [`ph_hamming_distance_within()`](#compare-a-collection) |
| Compare a query with the digests of a whole column | [`ph_digest_column_compare_many()`](#read-packed-data-directly) |
| Compute several digests of one loaded image | [`ph_compute_digests()`](#one-loaded-image) |
| Compute only the four 64-bit hashes, in an array of items | [`ph_hash_files()`](#four-64-bit-hashes) |

## Several algorithms per image

[Create a batch](../api/batch.md#ph_batch_create) with any distinct
selection of the nine algorithms. Each worker loads an image once and computes the
selection in order. Read a result by input index and algorithm ID. The copy returned by
`ph_batch_get_digest()` survives `ph_batch_free()`. Use `ph_digest_to_hex()` for text.

```c title="examples/batch_many.c"
--8<-- "examples/batch_many.c:hashes"
```

Each run borrows one array until it returns. Use `ph_batch_hash_files()` for paths
(UTF-8 on Windows), `ph_batch_hash_buffers()` for encoded byte spans or
`ph_batch_hash_pixels()` for decoded images with a pixel layout per image. A new run
discards previous results even if it fails. An empty array may be NULL and yields empty
columns. Use separate batches for concurrent runs.

A successful run can include failed images. Inspect `ph_batch_load_status(batch, i, &os_error)`
for the load result and saved file error. A load failure appears in every column at that
index. A hash failure affects only its own slot. Failed slots contain zeros. To search
the 64-bit hashes of a batch, see [Compare a collection](#compare-a-collection). To read a
whole column without copying it, see [bindings](bindings.md#batch-results).

### One loaded image

For an image already loaded in a context, call `ph_compute_digests(ctx, algorithms, count,
digests, statuses)`. Allocate one `ph_digest_t` and one `ph_error_t` per request. Check
the return code first, then each status. A grayscale load can yield a valid pHash and
`PH_ERR_REQUIRES_COLOR` for ColorMoments in the same call.

### Budgeting a run

Pass an initialized `ph_config_t` to `ph_batch_set_config()` before sizing the run.
Initialize `ph_batch_run_options_t` with `ph_batch_run_options_init(&options, sizeof(options))`
and pass it to `ph_batch_set_options()`. Both setters copy their input and accept NULL to
restore defaults. `ph_batch_set_config()` refuses an invalid configuration without a reason.
To get one, first pass the same configuration to
[`ph_context_set_config()`](../api/params.md#ph_context_set_config) on a context and read
[`ph_get_last_error_message()`](../api/errors.md#ph_get_last_error_message).
The default thread count observes CPU affinity and quotas on Linux.
Set `threads = 1` to run on the calling thread.

The results are a single allocation. Each input costs the sum of the selected digest sizes
(including the configured BMH grid), one status per digest, one load status and one
`int` for the file error. With four-byte statuses and integers, a million inputs and three
64-bit algorithms take 44 MB, including 24 MB of payload. A million path pointers take
another 8 MB on LP64. Budget separately for strings, input storage, the batch object
and each worker's decoder and scratch space. Bound those with `threads` and `max_pixels`.

Divide the budget by the cost of one input to choose a chunk size, and make it at least
several hundred items: each run starts its workers and their contexts anew. A run never has
more workers than items, so a chunk of one item runs on one thread, the calling one.
Consume each chunk before submitting the next. Indices start at zero for each chunk. A run
that fits the batch's allocation reuses it. A larger one releases it before allocating
again, and `ph_batch_free()` releases the last.

### Cancellation and partial results

A zero return from `should_continue` stops the run. The worker that got it takes no more
items, each other worker may still start one, and items already started finish. Each
completed item, including a failed load, triggers `on_item_done(index, user_data)` once
and then `on_progress`. Different workers can call back concurrently and out of order.
Synchronize shared state and keep it alive through the call. Only the completion
callback may inspect its own finished index during a run. Never reconfigure, rerun or
free the same batch in a callback.

Skipped items have zero bytes, zero OS error and `PH_ERR_CANCELLED` in every status.
They trigger neither notification. If any were skipped, the run returns
`PH_ERR_CANCELLED`. Handle the completed portion just as for a successful run.

```c
ph_error_t err = ph_batch_hash_files(batch, paths, count);
if (err == PH_SUCCESS || err == PH_ERR_CANCELLED) {
    for (size_t i = 0; i < count; ++i) {
        if (ph_batch_load_status(batch, i, NULL) == PH_ERR_CANCELLED) {
            break;
        }
        if (!print_digest(batch, i, PH_ALGO_PHASH)) {
            ++failures;
        }
    }
}
```

### Throughput and peak memory

The table shows 100,000 RGB pixel views of the same 8 × 8 image on Linux 6.10 ARM64
(Docker Desktop, M3 Pro, six virtual CPUs, GCC 14.4, Makefile release flags). Each row
uses three fresh processes. Rates are medians including the status scan. Memory is the
largest process peak RSS reported by `getrusage`, including the input descriptors.
A chunk of 5,000 reuses the same batch and descriptor array for 20 runs.

| Algorithms | Workers | Chunk | Images/s | Peak KiB |
|---|---:|---:|---:|---:|
| aHash | 1 | 100,000 | 3,889,480 | 5,436 |
| aHash | 4 | 100,000 | 12,133,837 | 5,488 |
| aHash | 4 | 5,000 | 10,904,729 | 1,544 |
| aHash, dHash, wHash | 1 | 100,000 | 195,695 | 7,804 |
| aHash, dHash, wHash | 4 | 100,000 | 738,627 | 7,876 |
| aHash, dHash, wHash | 4 | 5,000 | 725,288 | 1,680 |

Tiny inputs highlight scheduling overhead. In a separate experiment without cancellation,
claiming 16 adjacent indices together reduced atomic operations and shared cache lines
between workers. Four workers reached 13.45 million images/s for aHash alone and 732,168
for all three at chunk size 100,000. The experiment cannot isolate false sharing from
the cost of atomic operations. Single-item claims preserve cancellation granularity and
balance uneven decode costs. Measure your own files on the target CPU.

## Compare a collection

Hash the collection with a batch, copy the native 64-bit hashes out, and search them for
the ones within a distance of a query. The result is the index and the distance of each
match, in input order:

```c title="examples/compare_many.c"
--8<-- "examples/compare_many.c:batch"
```

```c title="examples/compare_many.c"
--8<-- "examples/compare_many.c:search"
```

[`ph_batch_get_hashes()`](../api/batch.md#ph_batch_get_hashes) returns the values of the
single-image functions, for aHash, dHash, pHash and wHash. A failed image has hash 0, which
is also the hash of some valid images and can be within the distance, so check the status
of every match. The hashes and statuses are copies: they outlive the batch, and can be
appended to an array with the rest of a collection.

[`ph_hamming_distance_within()`](../api/compare.md#ph_hamming_distance_within) writes no
more than the given capacity and sets `found` to the number of all matches. Outputs with
as many elements as there are hashes always suffice. With smaller ones, `found` above the
capacity means that matches were left out: repeat the call with that much room. Zero
capacity and NULL outputs count the matches. To compare every pair of a collection, call
it for each hash with the hashes after it.

| Input | Result | Function |
| --- | --- | --- |
| Native `uint64_t` | The matches within a distance | [ph_hamming_distance_within](../api/compare.md#ph_hamming_distance_within) |
| Native `uint64_t` | Every distance | [ph_hamming_distance_many](../api/compare.md#ph_hamming_distance_many) |
| Packed column | Every score and status | [ph_digest_column_compare_many](../api/compare.md#ph_digest_column_compare_many) |
| `ph_digest_t` | One score and status | [ph_digest_compare](../api/compare.md#ph_digest_compare) |

For native words, check that the algorithm, revision and settings agree. The search takes
up to nine bytes of output per hash on a 64-bit system and touches only those of the
matches. The distances of all take N bytes (0 through 64). For columns supply N doubles
and N `ph_error_t` values. Pass the smaller output capacity in elements. A million
positions take 1 MB for the distances or 12 MB for scores and statuses with 4-byte errors.
Each call uses constant additional space and runs on the calling thread. Split a large
scan into chunks and reuse the output buffers. Independent calls may share immutable inputs.

`PH_ERR_INVALID_ARGUMENT` from the call means no outputs were written. Check pointers,
capacity, the distance, descriptor fields and size overflow. Empty arrays allow NULL
buffers and a NULL query. Always supply a column descriptor. Keep all outputs separate
from each other and the inputs.

After `PH_SUCCESS` from a column comparison, inspect each status. A failed slot has a NaN
score. An error of the column's own row (including `PH_ERR_CANCELLED`) takes precedence
over comparison errors. Even an incompatible query and column report the scalar result per
position. For example, different stated revisions of one algorithm produce
`PH_ERR_REVISION_MISMATCH`. See [score interpretation](../theory/comparing.md).

### Read packed data directly

The digests of the other algorithms are compared where the batch holds them. Borrow a
column after a successful or partially canceled run. Complete the comparison before another
run, a configuration change or destruction. A call never retains the view.

```c title="examples/compare_many.c"
--8<-- "examples/compare_many.c:column"
```

An application reading its own database can fill a `ph_digest_column_t` directly.
Zero it, then set `struct_size = sizeof(ph_digest_column_t)`, a valid algorithm, kind and
revision, the row count and a fixed digest size from 1 through `PH_DIGEST_MAX_BYTES`.
Use the stored metadata, including the actual BMH size. Revision zero retains the
[scalar compatibility rules](../theory/comparing.md). Provide exactly that many
canonical bytes per row in a contiguous buffer. Leave `statuses` NULL if every row is
valid. Otherwise supply a parallel array of aligned `ph_error_t` values, `PH_SUCCESS` for
the valid rows. A failed row still occupies a full readable slot. Both buffers must stay
readable for the call. The byte buffer may be unaligned.
No context, batch object or array of expanded digests is needed.

## Four 64-bit hashes

When the four 64-bit hashes are all you need, two calls do without a batch object.
[`ph_hash_files()`](../api/batch.md#ph_hash_files) and
[`ph_hash_buffers()`](../api/batch.md#ph_hash_buffers) take an array of files or encoded
buffers and write each image's hashes and status into its item. The sections on
[workers](#how-many-workers) and [memory](#memory) below hold for a `ph_batch_t` as well.

### A batch in one call

A batch is an array of items. Each item names its input, a path for
[`ph_batch_item_t`](../api/batch.md#ph_batch_item_t) and a pointer and a length for
[`ph_batch_buffer_item_t`](../api/batch.md#ph_batch_buffer_item_t), and receives the hashes
and a status. The flags choose among the four 64-bit hashes, aHash, dHash, pHash and wHash,
and each item's `hashes` holds one value per flag in ascending bit order, as
[`ph_compute_multi()`](../api/hash64.md#ph_compute_multi) writes them:

```c title="examples/batch_hash.c"
--8<-- "examples/batch_hash.c:items"
```

The array has room for
[`PH_BATCH_HASHES_CAPACITY`](../api/batch.md#PH_BATCH_HASHES_CAPACITY) values, the
unused ones zero: more than the four algorithms need, so that a fifth 64-bit algorithm
would not change the size of an item.

The plain call takes the items, their number, the flags and a thread count, and returns
when every item is done:

```c title="examples/batch_hash.c"
--8<-- "examples/batch_hash.c:plain"
```

Each worker creates a context of its own, takes the next item no worker has started, loads
it with [`ph_load_from_file()`](../api/loading.md#ph_load_from_file) (or
[`ph_load_from_memory()`](../api/loading.md#ph_load_from_memory)), computes the hashes with
`ph_compute_multi()`, and writes the result into that item and nowhere else. A failure stays
in the item's `status` and the next item is taken as usual:

```mermaid
flowchart LR
    I[Items] --> N{{Next item<br/>not started}}
    N --> W1[Worker 1:<br/>its own context]
    N --> W2[Worker 2:<br/>its own context]
    N --> Wn[Worker n:<br/>its own context]
    W1 & W2 & Wn --> R[Hashes and status<br/>into that item]
```

`ph_hash_buffers()` works the same on encoded bytes already in memory, such as downloaded
files; the buffers stay the caller's and are not copied.

## A configuration, progress and cancellation

The plain call decides three things for you:

- **The default configuration.** Every item is hashed as by a freshly created context:
  nothing set with a `ph_context_set_*()` function anywhere applies, the default
  [size limit](loading.md#untrusted-and-large-images) included. For a file whose context
  you configured, the batch and a single load give different hashes.
- **No progress and no stop.** The call returns after the last item and reports nothing on
  the way.
- **A worker per CPU, when `threads` is 0**, each holding an image ([Memory](#memory)).

[`ph_hash_files_ex()`](../api/batch.md#ph_hash_files_ex) and
[`ph_hash_buffers_ex()`](../api/batch.md#ph_hash_buffers_ex) take the same items and flags
and a [`ph_batch_options_t`](../api/batch.md#ph_batch_options_t), filled with its defaults by
[`ph_batch_options_init()`](../api/batch.md#ph_batch_options_init) and then changed where
needed:

```c title="examples/batch_hash.c"
--8<-- "examples/batch_hash.c:options"
```

- **`config`** is a template context. Everything set on it is copied into every worker's
  context, on the calling thread, before any worker starts, so each item is hashed exactly
  as a load and `ph_compute_multi()` on the template would hash it. An image loaded on the
  template is ignored. Of the hash settings, a batch reads the grayscale weights and the
  pHash and wHash parameters, the ones its four hashes use
  ([Configuring a context](configuring.md#the-same-settings-everywhere)).
- **`threads`** is the worker count, as in the plain call ([How many workers](#how-many-workers)).
- **`should_continue`** is called before each item. Once it returns 0, the worker that got
  it takes no more items, each other worker may still start one, the items in progress
  finish, and every item not started gets
  [`PH_ERR_CANCELLED`](../api/errors.md#PH_ERR_CANCELLED). It may still be called by
  workers that have not yet seen the stop.
- **`on_progress`** is called after each finished item, successful or not, with the number
  of items finished so far and the size of the batch. Each count from 1 up is passed once,
  but not necessarily in order; items a cancellation skipped are not counted.
- **`user_data`** is passed to both callbacks unchanged.

Both callbacks run on the worker threads, several at a time, so each must be safe to call
from two threads at once. The example's need no lock: one reads an atomic flag that Ctrl-C
sets, the other writes a line built from its arguments.

```c title="examples/batch_hash.c"
--8<-- "examples/batch_hash.c:callbacks"
```

## Reading the results

The call's return value says whether the batch was worked on; how each image went is in its
item. A batch that returns [`PH_SUCCESS`](../api/errors.md#PH_SUCCESS) may have every item
failed, and a cancelled batch has real results in the items it started:

```c title="examples/batch_hash.c"
--8<-- "examples/batch_hash.c:statuses"
```

An item's `hashes` are valid only when its `status` is `PH_SUCCESS`; on any other status
every slot is zero. What each return
value means for the items, and how to get the detail of a failed item, is in [Errors in a
batch](errors.md#errors-in-a-batch).

## How many workers

`threads` sets the size of the pool:

| `threads` | Workers |
|---|---|
| 1 | none: every item runs on the calling thread, and no thread is created |
| more than 1 | that many, and never more than there are items |
| 0 | one per CPU this process may use |

What "may use" means depends on the system. On Linux it is the online CPUs, narrowed by the
process's affinity mask (`taskset`, `docker --cpuset-cpus`) and by a cgroup v1 or v2 CPU
quota rounded up (`docker --cpus`, a Kubernetes CPU limit), so a container limited to two
CPUs gets two workers. On macOS it is the online CPUs. On Windows it is the process's
affinity mask within its processor group, which Windows caps at 64 logical processors, so
`threads = 0` starts at most 64 workers. Starting more would not help: a thread runs in the
processor group of the thread that created it, and the extra workers would share the same
64 processors. On a machine with more than 64, pass the count and place the threads in
groups yourself.

A library built without `PHASH_ENABLE_THREADS` runs every batch on the calling thread,
whatever `threads` says; [`ph_get_build_features()->description`](../api/build.md#ph_get_build_features) reports
`threads=on` or `threads=off`.

Throughput grows with the workers up to one per CPU and levels off there. Each worker adds
less than one worker's rate, by an amount that depends on the machine, and past one per CPU
the workers take turns on the same CPUs: the batch gets little or no faster, and holds one
more image per worker:

![Two panels against the number of workers, one to twice the CPU count. Left: images per second as a multiple of one worker, for a 20-megapixel and a quarter-megapixel JPEG; both rise below the dashed line of perfect scaling up to one worker per CPU, marked by a dotted line, and level off beyond it. Right: the peak memory of the 20-megapixel batch rises in a straight line with the workers, beside a dashed estimate of four bytes per pixel plus the file per worker](../assets/generated/batch/scaling.light.svg#only-light)
![Two panels against the number of workers, one to twice the CPU count. Left: images per second as a multiple of one worker, for a 20-megapixel and a quarter-megapixel JPEG; both rise below the dashed line of perfect scaling up to one worker per CPU, marked by a dotted line, and level off beyond it. Right: the peak memory of the 20-megapixel batch rises in a straight line with the workers, beside a dashed estimate of four bytes per pixel plus the file per worker](../assets/generated/batch/scaling.dark.svg#only-dark)

--8<-- "docs/assets/generated/batch/scaling.md"
Small images and large ones scale alike. `threads = 0` is the fastest setting where the
batch has the machine to itself; where several batches or other work run at once, their
workers add up, and each should be given its share explicitly.

??? info "The numbers behind the chart"

    --8<-- "docs/assets/generated/batch/scaling-table.md"

??? info "How this was measured"

    `site_stages batch` hashes a batch whose items all name one file, with the four 64-bit
    hashes, and reports the shortest run and the peak resident memory of its process. The
    peak is a high-water mark of the whole process, so each worker count runs as a process
    of its own. The file is the large example photograph at 20 megapixels and at a quarter
    of one, as JPEG. Below is the code that ran, not a copy of it.

    ```python title="tools/site/measure/timing.py"
    --8<-- "tools/site/measure/timing.py:batch"
    ```

    ```c title="tools/site/stages/timing.c"
    --8<-- "tools/site/stages/timing.c:batch"
    ```

    ```sh
    cmake --preset release && cmake --build --preset release --target site_stages
    build/release/site_stages batch photo.jpeg 4 44 5
    ```

## Memory

A worker holds one image at a time. While an item is loaded and hashed, that is its decoded
pixels, 3 bytes each, their grayscale copy, 1 byte each, and the encoded file, mapped or
read while it is decoded. The previous item's image is freed before the next load. A worker
of a pixel batch holds the same without the file: it copies the item's pixels, and the
originals stay the caller's. For files, a worker's share of the peak is about four bytes
per pixel plus the file, as measured:

--8<-- "docs/assets/generated/batch/memory.md"

The peak of a batch is therefore about the number of workers times four bytes per pixel of
its largest images, and grows by the same amount for every worker added, past one per CPU
as well. An image with an EXIF orientation other than upright holds a second copy of its
pixels while it is turned, 6 bytes per pixel for that moment. A buffer batch holds no file
per worker, since the buffers are the caller's. Those buffers, or the pixels of a pixel
batch, are in memory for the whole run, on top of what the workers hold.

The bound that matters is the largest image the batch may meet. At the default size limit of
256 Mi pixels, one worker may hold about 1 GiB, and `threads = 0` on a machine with 64 CPUs
may hold 64 GiB. Three settings lower it:

- **An explicit thread count**, which bounds the number of images held at once.
- **A lower size limit** on the template
  ([`ph_context_set_max_pixels()`](../api/loading.md#ph_context_set_max_pixels)), which
  refuses a larger image with [`PH_ERR_IMAGE_TOO_LARGE`](../api/errors.md#PH_ERR_IMAGE_TOO_LARGE)
  before its pixels are allocated.
- **A reduced decode scale** on the template
  ([`ph_context_set_decode_scale()`](../api/loading.md#ph_context_set_decode_scale)): a JPEG
  decoded at ½ of its width and height holds a quarter of its pixels. It changes the hashes
  ([Decoding at a reduced scale](../theory/preparation.md#decoding-at-a-reduced-scale)).

??? info "How the estimate is computed"

    ```python title="tools/site/pages/batch.py"
    --8<-- "tools/site/pages/batch.py:estimate"
    ```

## What an item costs

An item costs its load and its hashes, and both grow with the pixels of the source image,
not with the size of the hash; [Performance](performance.md#where-the-time-goes) has the
times by image size and format, and
[Choosing an algorithm](../theory/choosing.md#cost) by algorithm. Two settings on the
template make every item cheaper:

- **A reduced decode scale**, for JPEG, as above.
- **Loading as grayscale**
  ([`ph_context_set_load_grayscale()`](../api/loading.md#ph_context_set_load_grayscale)):
  the four hashes a batch computes are grayscale hashes, so a batch never needs the color.
  It can move a hash, as the decoder's grayscale differs from the library's
  ([Loading as grayscale](loading.md#loading-as-grayscale)).

[Making it cheaper](performance.md#making-it-cheaper) has what each saves on a 20-megapixel
JPEG. A single image is never split across threads; the reason is in
[One image, one thread](performance.md#one-image-one-thread).

## Threads: what is safe

- **One context per thread.** The library is safe to call from any number of threads at once
  as long as each thread uses its own [`ph_context_t`](../api/context.md#ph_context_t). One
  context shared between threads is not safe, not even for two threads that only read it.
  A batch follows the same rule: each worker owns its context.
- **Batch calls take no context**, so several threads may each run a batch at the same time.
  Each call starts its own pool, so their worker counts add up.
- **The template** is read once, on the calling thread, before any worker starts. Another
  thread must not change it while a batch call is starting.
- **The callbacks** run on the worker threads, several at a time.

## In code

The example hashes the files on its command line with dHash and pHash. Without arguments
besides the files, it uses `ph_hash_files_ex()` with a template that decodes JPEGs at half
size, four workers, a progress line per file and Ctrl-C to stop; with `--defaults`, the plain
`ph_hash_files()`. A JPEG hashes differently the two ways, since half the pixels make
another image.

```c title="examples/batch_hash.c"
--8<-- "examples/batch_hash.c"
```

--8<-- "docs/assets/generated/timing/footnote.md"
