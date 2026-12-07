"""Other perceptual hashing libraries on the quality record's photographs, edits and
operating point, and their time from a file to a hash: docs/benchmarks/libraries.json.

Each library runs with its default parameters, its own decoder and its own comparison:
OpenCV's img_hash and the original pHash through the native tool
(tools/site/contenders/contenders.cpp), imagehash and pdqhash here, from a file Pillow
decodes, as their documentation uses them. The copies, the negative pairs and the cutoff
at FAR ≤ 10⁻³ are those of measure/quality.py, by its own functions, so a row here and a
row of docs/benchmarks/quality.json answer the same question. tools/site/contenders/build.sh
builds the pinned versions; `scripts/site/site.sh libraries` runs both.
"""
import argparse
from concurrent.futures import ProcessPoolExecutor
from importlib.metadata import version
import json
import math
import os
from pathlib import Path
import sys
import time
from tempfile import TemporaryDirectory

import numpy as np
from PIL import Image

import fetch_corpus
import fetch_products
from measure.cache import ROOT, cached, fingerprint
from measure.quality import (FAR_DENOMINATOR, copy_edits, metadata, open_rgb, operating_point,
                             pair_kind, package_versions, secondary, write_file)
from measure.separability import COPY_STRENGTHS
from measure.timing import IMAGES
from measure.tool import run_lines
from measure.transforms import write_edit

SOURCES = ["tools/site/measure/libraries.py", "tools/site/measure/quality.py",
           "tools/site/measure/transforms.py", "tools/site/contenders/*"]
BITS = "bits that differ"
PCC = "peak correlation"

# key: (library, family, metric, bits, lower is closer, the ideal value). The family is the
# name of the libphash page the hash belongs to; PDQ has none.
CONTENDERS = {
    "imagehash/ahash": ("imagehash", "ahash", BITS, 64, True, 0),
    "imagehash/dhash": ("imagehash", "dhash", BITS, 64, True, 0),
    "imagehash/phash": ("imagehash", "phash", BITS, 64, True, 0),
    "imagehash/whash": ("imagehash", "whash", BITS, 64, True, 0),
    "imagehash/color_hash": ("imagehash", "color_hash", BITS, 42, True, 0),
    "pdqhash/pdq": ("pdqhash", "pdq", BITS, 256, True, 0),
    "opencv/ahash": ("OpenCV", "ahash", BITS, 64, True, 0),
    "opencv/phash": ("OpenCV", "phash", BITS, 64, True, 0),
    "opencv/bmh": ("OpenCV", "bmh", BITS, 256, True, 0),
    "opencv/mhash": ("OpenCV", "mhash", BITS, 576, True, 0),
    "opencv/radial": ("OpenCV", "radial", PCC, None, False, 1.0),
    "opencv/color_moments": ("OpenCV", "color_moments", "L2 distance", None, True, 0.0),
    "phash/phash": ("pHash", "phash", BITS, 64, True, 0),
    "phash/mhash": ("pHash", "mhash", BITS, 576, True, 0),
    # pHash's ph_crosscorr() divides by the first digest's variance alone, so its peak
    # correlation has no upper bound and no ideal value to check a cutoff against.
    "phash/radial": ("pHash", "radial", PCC, None, False, math.inf),
}


# --8<-- [start:python]
def python_contenders():
    """{key: (hash a file, compare two hashes)} for the Python libraries: each hashes the
    image Pillow decodes from the file, with the library's defaults."""
    import imagehash
    import pdqhash

    def from_file(fn):
        def compute(path):
            with Image.open(path) as image:
                return fn(image)
        return compute

    def pdq(image):
        return pdqhash.compute(np.asarray(image.convert("RGB")))[0]

    hamming = lambda a, b: float(a - b)  # noqa: E731 -- ImageHash's own difference
    return {
        "imagehash/ahash": (from_file(imagehash.average_hash), hamming),
        "imagehash/dhash": (from_file(imagehash.dhash), hamming),
        "imagehash/phash": (from_file(imagehash.phash), hamming),
        "imagehash/whash": (from_file(imagehash.whash), hamming),
        "imagehash/color_hash": (from_file(imagehash.colorhash), hamming),
        "pdqhash/pdq": (from_file(pdq), lambda a, b: float(np.count_nonzero(a != b))),
    }
# --8<-- [end:python]


def measure_copies(task):
    """{key: {edit: value}}: the moderate edits of one original against its lossless copy,
    as measure/quality.py makes them."""
    tool, path = task
    base = open_rgb(path)
    with TemporaryDirectory() as tmp:
        ref = os.path.join(tmp, "reference.ppm")
        base.save(ref)
        names, files = [], []
        for name, _, [(_, op)] in copy_edits():
            names.append(name)
            files.append(write_edit(op, base, os.path.join(tmp, str(len(files)))))
        rows = run_lines(tool, "measure", ref, *files)
        out = {key: {name: row[key] for name, row in zip(names, rows)}
               for key in rows[0] if key != "file"}
        for key, (compute, compare) in python_contenders().items():
            reference = compute(ref)
            out[key] = {name: compare(reference, compute(f)) for name, f in zip(names, files)}
    return out


def hash_python(path):
    return {key: compute(path) for key, (compute, _) in python_contenders().items()}


def measure_pairs(tool, paths, commons_count, products):
    """Every pair of distinct originals: {"different", "viewpoints": {key: [value]}}, the
    classes of measure/quality.py."""
    with TemporaryDirectory() as tmp:
        refs = []
        for i, path in enumerate(paths):
            refs.append(os.path.join(tmp, f"{i:04d}.ppm"))
            open_rgb(path).save(refs[-1])
        rows = run_lines(tool, "pairs", *refs)
        with ProcessPoolExecutor() as pool:
            hashes = list(pool.map(hash_python, refs))
    compare = {key: c for key, (_, c) in python_contenders().items()}
    different = {key: [] for key in CONTENDERS}
    viewpoints = {key: [] for key in CONTENDERS}
    for row in rows:
        i, j = row["a"], row["b"]
        kind = pair_kind(i, j, commons_count, products)
        if kind == "same_model":
            continue
        target = viewpoints if kind == "same_listing" else different
        for key in CONTENDERS:
            value = row[key] if key in row else compare[key](hashes[i][key], hashes[j][key])
            target[key].append(value)
    return {"different": different, "viewpoints": viewpoints}


def comparable(raw, bits):
    values = np.array([v for v in raw if v is not None], dtype=float)
    return np.rint(values) if bits else values


def summarize(copies, pairs):
    results = {}
    for key, (library, family, metric, bits, lower, ideal) in CONTENDERS.items():
        edits = {name: comparable([row[key][name] for row in copies], bits)
                 for name in COPY_STRENGTHS}
        negatives = comparable(pairs["different"][key], bits)
        views = pairs["viewpoints"][key]
        results[key] = {
            "library": library, "family": family, "metric": metric, "bits": bits,
            "lower_is_closer": lower,
            "secondary": secondary(np.concatenate(list(edits.values())), negatives, lower,
                                   1.0 if math.isinf(ideal) else ideal, bits),
            "at_fixed_far": operating_point(edits, len(copies), negatives,
                                            len(pairs["different"][key]),
                                            comparable(views, bits), len(views), lower, ideal,
                                            bits),
        }
    return results


# --8<-- [start:time]
def time_python(compute, path):
    """The rules of the native tool's times: one warm-up run, then at least 5 runs and one
    second, at most 300; each run hashes the file, decoding included."""
    ms = []
    compute(path)
    while len(ms) < 300 and (len(ms) < 5 or sum(ms) < 1e3):
        t0 = time.perf_counter()
        compute(path)
        ms.append((time.perf_counter() - t0) * 1e3)
    ms.sort()
    return {"min_ms": ms[0], "median_ms": ms[len(ms) // 2], "runs": len(ms)}


def measure_times(tool):
    """{"small"|"large": {key: {min_ms, median_ms, runs}}} on the site's two example
    photographs, one thread each."""
    out = {}
    for size, rel in IMAGES.items():
        path = os.path.join(ROOT, rel)
        times, = run_lines(tool, "time", path)
        for key, (compute, _) in python_contenders().items():
            times[key] = time_python(compute, path)
        with Image.open(path) as image:
            times["pixels"] = f"{image.width}×{image.height}"
        out[size] = times
    return out
# --8<-- [end:time]


def measure(tool, site_tool):
    info = metadata(site_tool)
    commons, commons_problems = fetch_corpus.fetch()
    abo, abo_problems, _ = fetch_products.fetch()
    if commons_problems or abo_problems:
        raise RuntimeError("incomplete photo corpus:\n" +
                           "\n".join(commons_problems + abo_problems))
    products = fetch_products.read_manifest()
    key = fingerprint(SOURCES, [tool, *commons, *abo], json.dumps(package_versions()))
    copies = cached("libraries-copies", key, lambda: list(ProcessPoolExecutor().map(
        measure_copies, ((tool, p) for p in commons))), "libraries, copies")
    pairs = cached("libraries-pairs", key, lambda: measure_pairs(
        tool, commons + abo, len(commons), products), "libraries, pairs")
    native, = run_lines(tool, "versions")
    info["contenders"] = {
        "opencv": native["opencv"],
        "phash_commit": (Path(ROOT) / "build/contenders/src/pHash/.commit").read_text().strip(),
        "imagehash": version("imagehash"), "pdqhash": version("pdqhash"),
        "scipy": version("scipy"), "pywavelets": version("pywavelets"),
    }
    return {
        "schema_version": 1,
        "run": info,
        "corpora": {"commons": {"commit": fetch_corpus.MIRROR_COMMIT, "images": len(commons)},
                    "abo": {"commit": fetch_products.PRODUCTS_MIRROR_COMMIT,
                            "images": len(abo)}},
        "target_far": 1 / FAR_DENOMINATOR,
        "copy_edits": COPY_STRENGTHS,
        "contenders": summarize(copies, pairs),
        "times": measure_times(tool),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--tool", required=True, type=Path, help="the contenders tool")
    parser.add_argument("--site-tool", required=True, type=Path, help="site_stages")
    parser.add_argument("--out", required=True, type=Path)
    args = parser.parse_args()
    try:
        record = measure(args.tool, args.site_tool)
    except RuntimeError as error:
        parser.exit(1, f"libraries: {error}\n")
    write_file(args.out, json.dumps(record, indent=2, allow_nan=False) + "\n")
    print(f"libraries: {args.out}")


if __name__ == "__main__":
    sys.exit(main())
