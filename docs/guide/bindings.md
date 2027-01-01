---
title: 'Writing a binding for libphash'
description: 'Map the C API into a language binding, manage context and buffer lifetimes, pass strided pixel views, and report errors without duplicating library defaults.'
---

# Writing a binding

Give each worker its own context. Keep it alive across loads so hashes of the same
image can reuse its grayscale conversion. Release it with
[`ph_free()`](../api/context.md#ph_free) when the worker closes. A finalizer is a
fallback for callers that forget to close it.

## Generate declarations

Generate C declarations from `include/libphash.h`. A parser supporting
`__has_include` can read the source tree before the version header exists. Use the
installed headers for version macros. Check `ph_version_number()` before calling
optional symbols in a dynamically loaded library. The [symbol list](../symbols-in-versions.txt)
records introduction and deprecation versions.

Preserve enum widths, signed `ptrdiff_t` strides, `size_t` lengths, field alignment and
the reserved bytes in `ph_digest_t`. Treat `ph_context_t` as opaque. Skip width sentinels,
private headers and deprecated functions. Read [build features](../api/build.md#ph_get_build_features)
directly. Both the descriptor and its strings belong to the library.

For logs, use `ph_error_name()` for error codes and `ph_digest_kind_name()` for
digest kinds. Keep the numeric values available to callers.

## Configure a worker

Initialize a [configuration](../api/params.md#ph_config_init) with the size of the
binding's structure. Change only the fields requested by the caller, then use
[`ph_context_set_config()`](../api/params.md#ph_context_set_config). On failure, copy
[`ph_get_last_error_message()`](../api/errors.md#ph_get_last_error_message) before
the next call returning `ph_error_t` on that context. Branch on the numeric code. The text is for people and
can change. Use `ph_context_get_config()` to capture the effective settings.

Pass each `_init()` function the size of the structure as the binding declares it, and
leave `reserved` fields zero. A binding written for a newer release than the library it
loads gets `PH_ERR_INVALID_ARGUMENT` when it sets an option the library does not know
([Extensible structs](../project/compatibility.md#extensible-structs-and-reserved-fields)).

Serialize all calls on one context, including reads of diagnostics. If a binding
releases its runtime lock during a library call, hold a separate lock on that
context. Separate workers may share a read-only configuration snapshot.

## Inspect an encoded buffer

Use `ph_detect_format()` for a quick signature check. Report the format with
`ph_format_name()` and the decoder with `ph_format_decoder()`. A null decoder
means this build cannot decode the format. To read dimensions, initialize a
`ph_image_info_t info` with `ph_image_info_init(&info, sizeof(info))` and pass
it to `ph_probe_memory()`. A readable header does not guarantee a successful load.

## Pass pixels and streams

For a BGR array, initialize a [pixel layout](../api/loading.md#ph_pixel_layout_init),
set `format = PH_PIXEL_BGR`, and pass the array's row and column strides in bytes.
A transposed array is accepted, one whose rows overlap is refused. The stride of an axis
of length one is not read, whatever value the array holds there.
Pass the address of the first logical pixel even for a reversed view. Keep its backing
allocation pinned until [the load](../api/loading.md#ph_load_from_pixels_ex) returns.
The library copies the pixels. Validate the reachable address range against the backing
allocation in the binding, since a C pointer carries no allocation length.

For encoded bytes already in memory, call `ph_load_from_memory()`. For a file object
without a contiguous buffer, [supply a reader](../api/loading.md#ph_load_from_callback)
and a byte limit. Keep the callback and its state alive until return. Acquire the
runtime lock if necessary. Catch exceptions inside the callback, return a negative
count, then rethrow after the C call returns. The library buffers the complete
encoded image. A short read may be followed by more data. Only zero signals EOF.

## Return typed scores

Keep the digest's kind, algorithm and revision with its bytes. Use
[`ph_digest_compare()`](../api/compare.md#ph_digest_compare) for tagged pairs.
Expose whether smaller or larger scores are closer. A Hamming distance counts
different bits, L2 measures feature distance, and intersection and correlation
measure similarity. The API does not prescribe a threshold. Use the
[cutoffs measured at a false-accept rate of 0.1 %](../benchmarks/quality.md#operating-point-at-far--10³)
as a starting point and validate them on representative images from the application.
Use [the feature accessor](../api/compare.md#ph_digest_vector16_value) for individual
ColorMoments values.

## Manage memory

libphash manages its internal allocations and does not expose custom allocator
hooks. Release contexts with `ph_free()`. The binding retains ownership of the
input buffers it supplies.

After a large image, [trim the context](../api/context.md#ph_context_trim) to free
scratch buffers and grayscale cache without discarding the loaded pixels.
[`ph_context_memory_usage()`](../api/context.md#ph_context_memory_usage) estimates
retained memory. Decoder temporaries can raise peak usage above that figure.

## Batch results

Wrap a `ph_batch_t` in a handle that owns it until `ph_batch_free()`. Pin the input array,
its referenced data and callback state until the blocking run returns. Release the runtime
lock around the run if callbacks need it, and attach worker threads to the runtime before
calling managed code. Bind the fixed buffer and pixel descriptors as arrays of C structs.

A binding can export one column without copying. For example, after a successful or
partially canceled run, use a CFFI view of the pHash bytes and statuses.

```python
column = ffi.new("ph_digest_column_t *")
check(lib.ph_batch_get_column(batch, lib.PH_ALGO_PHASH, column, ffi.sizeof(column[0])))
if column.count:
    data = memoryview(ffi.buffer(column.data, column.count * column.digest_size)).toreadonly()
    for i in range(column.count):
        if column.statuses[i] == lib.PH_SUCCESS:
            start = i * column.digest_size
            consume(i, data[start:start + column.digest_size])
```

Here `check` raises for a failed view request and `consume` reads the slice immediately.
Keep the batch alive and prevent another run, successful configuration change or
destruction while any slice exists. Treat the payload as canonical bytes. Casting to
a native integer pointer can violate alignment and byte order. For aHash, dHash, pHash and
wHash, `ph_batch_get_hashes()` fills an array of native `uint64_t` and one of statuses that
the binding owns, such as NumPy arrays. For other digests, copy the bytes together with the
statuses, or call `ph_batch_get_digest()` for each index.

Take the statuses of the items from a column. There the code of the call and the code of an
item are separate. `ph_batch_load_status()` and `ph_batch_get_digest()` return both through
one value, so the `PH_ERR_INVALID_ARGUMENT` of an item with an invalid pixel layout looks
like a wrong index.

## Compare without copying the inputs

Expose [the comparison functions](batch.md#compare-a-collection) as synchronous calls.
Pin each buffer through return. Validate the type, native byte order, alignment,
contiguity and writable output capacity before passing a pointer. Reject overlapping
outputs. CFFI can borrow NumPy storage directly. With the public declarations in
`ffi` and a loaded `lib`, this example makes a single comparison call.

```python
import numpy as np

hashes = np.array([0, 1, 3, 7, 15], dtype=np.uint64)
distances = np.empty(hashes.size, dtype=np.uint8)
source = ffi.from_buffer("uint64_t[]", hashes)
target = ffi.from_buffer("uint8_t[]", distances, require_writable=True)
code = lib.ph_hamming_distance_many(0, source, len(source), target, len(target))
if code != 0:
    raise ValueError(ffi.string(lib.ph_error_name(code)).decode("ascii"))
print(distances)  # [0 1 2 3 4]
```

To return only the hashes within a distance, call `ph_hamming_distance_within()`: no loop
over all distances is left to the binding's language.

```python
indices = np.empty(hashes.size, dtype=np.uintp)
places = ffi.from_buffer("size_t[]", indices, require_writable=True)
found = ffi.new("size_t *")
code = lib.ph_hamming_distance_within(
    0, source, len(source), 2, places, target, len(target), found)
if code != 0:
    raise ValueError(ffi.string(lib.ph_error_name(code)).decode("ascii"))
print(indices[:found[0]], distances[:found[0]])  # [0 1 2] [0 1 2]
```

The call succeeds when `found` exceeds the capacity. A binding that passes smaller arrays
has to compare the two and repeat the call or report the cut.

For digest columns use `ffi.new("double[]", n)` and `ffi.new("ph_error_t[]", n)` for the
results. Check each status before consuming a score. Keep the batch owner alive and prevent
reuse while a borrowed column is in use, including when the runtime lock is released.
The [benchmark](../development.md#batch-comparison-benchmarks) also measures conversion
from Python lists and strided arrays separately.
