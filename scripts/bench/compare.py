"""Run with a shared libphash path. Requires CFFI and NumPy 2 or later."""

from concurrent.futures import ThreadPoolExecutor
from statistics import median
import sys
from time import perf_counter_ns

import cffi
import numpy as np

ffi = cffi.FFI()
ffi.cdef("""
int ph_hamming_distance(uint64_t, uint64_t);
int ph_hamming_distance_many(uint64_t, const uint64_t *, size_t, uint8_t *, size_t);
int ph_hamming_distance_within(uint64_t, const uint64_t *, size_t, int, size_t *, uint8_t *, size_t,
                               size_t *);
""")
lib = ffi.dlopen(sys.argv[1])
print(sys.version, cffi.__version__, np.__version__, file=sys.stderr)


def measure(name, run, repeats=31):
    for _ in range(3):
        run()
    samples = []
    for _ in range(repeats):
        start = perf_counter_ns()
        run()
        samples.append(perf_counter_ns() - start)
    us = median(samples) / 1000
    print(f"{name},{n},{us:.3f},{n / us:.3f}")


def check(code):
    if code:
        raise RuntimeError(code)


def compare():
    query = int(a[0])
    right = ffi.from_buffer("uint64_t[]", b)
    dest = ffi.from_buffer("uint8_t[]", result, require_writable=True)
    ref = np.bitwise_count(np.bitwise_xor(query, b))

    def scalar():
        fn = lib.ph_hamming_distance
        for i in range(n):
            dest[i] = fn(query, right[i])

    def batch(start=0, count=n):
        check(lib.ph_hamming_distance_many(query, right + start, count, dest + start, count))

    def numpy():
        np.bitwise_xor(query, b, out=scratch)
        np.bitwise_count(scratch, out=result)

    for name, fn in (("scalar", scalar), ("api", batch), ("numpy", numpy)):
        result.fill(255)
        measure(f"many-{name}", fn, 7 if name == "scalar" else 31)
        np.testing.assert_array_equal(result, ref)

    for workers in (2, 4, 8):
        chunk = n // workers
        with ThreadPoolExecutor(workers) as pool:
            def parallel():
                futures = [pool.submit(batch, i * chunk, chunk) for i in range(workers)]
                for future in futures:
                    future.result()

            result.fill(255)
            measure(f"many-pool-{workers}", parallel)
            np.testing.assert_array_equal(result, ref)


def search():
    """The matches within a distance: about 1 in 100 random words."""
    query, limit = int(a[0]), 22
    source = ffi.from_buffer("uint64_t[]", b)
    distances = np.empty(n, dtype=np.uint8)
    indices = np.empty(n, dtype=np.uintp)
    dest = ffi.from_buffer("uint8_t[]", distances, require_writable=True)
    places = ffi.from_buffer("size_t[]", indices, require_writable=True)
    found = ffi.new("size_t *")
    ref = np.flatnonzero(np.bitwise_count(np.bitwise_xor(query, b)) <= limit)
    got = []

    def within():
        check(lib.ph_hamming_distance_within(query, source, n, limit, places, dest, n, found))
        got[:] = [indices[:found[0]]]

    def numpy():
        np.bitwise_xor(query, b, out=scratch)
        np.bitwise_count(scratch, out=result)
        got[:] = [np.flatnonzero(result <= limit)]

    for name, fn in (("api", within), ("numpy", numpy)):
        measure(f"within-{name}", fn)
        np.testing.assert_array_equal(got[0], ref)


rng = np.random.default_rng(42)
print("method,n,median_us,million_per_s")
for n in (100_000, 1_000_000):
    a = rng.bit_generator.random_raw(n)
    b = rng.bit_generator.random_raw(n)
    result = np.empty(n, dtype=np.uint8)
    scratch = np.empty_like(a)
    values = a.tolist()
    strided = rng.bit_generator.random_raw(n * 2)[::2]
    measure("borrow", lambda: ffi.from_buffer("uint64_t[]", a))
    measure("copy-strided", lambda: np.ascontiguousarray(strided))
    measure("convert-list", lambda: np.asarray(values, dtype=np.uint64), 7)
    compare()
    search()
