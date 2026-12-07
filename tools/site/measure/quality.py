"""Build the quality record from the site's moderate edits and comparison metrics."""
import argparse
from concurrent.futures import ProcessPoolExecutor
from datetime import UTC, datetime
import difflib
import json
import math
from pathlib import Path
import platform
import subprocess
import sys
from tempfile import NamedTemporaryFile, TemporaryDirectory

import numpy as np
from PIL import Image, __version__ as pillow_version, features

import fetch_corpus
import fetch_products
from draw.markdown import table
from measure.cache import LIBRARY, ROOT, cached, fingerprint
from measure.corpus import cache_key
from measure.metric import metric
from measure.robustness import measure_variants
from measure.separability import COPY_STRENGTHS, separability
from measure.timing import machine
from measure.tool import run_lines
from measure.transforms import transforms
from pages import PAGES, TITLES

FAR_DENOMINATOR = 1000
RECALL_LEVELS = (90, 95, 99)
ALGORITHMS = {page.ALGO: page for page in PAGES}
QUALITY_SOURCE = "tools/site/measure/quality.py"


def open_rgb(path):
    with Image.open(path) as source:
        return source.convert("RGB")


def copy_edits():
    """Each edit of transforms() at its moderate strength only, in the same shape."""
    return [(name, units, [(COPY_STRENGTHS[name], dict(steps)[COPY_STRENGTHS[name]])])
            for name, units, steps in transforms()]


def measure_copies(task):
    tool, path = task
    base = open_rgb(path)
    with TemporaryDirectory() as tmp:
        ref = Path(tmp) / "reference.ppm"
        base.save(ref)
        return measure_variants(tool, base, ref, copy_edits())


def pair_kind(i, j, commons_count, products):
    """Disjoint classes of unordered pairs, as the site_stages indices identify them."""
    if j < commons_count:
        return "commons"
    if i < commons_count:
        return "cross"
    a, b = products[i - commons_count], products[j - commons_count]
    if a["product"] == b["product"]:
        return "same_listing"
    if a["group"] and a["group"] == b["group"]:
        return "same_model"
    return "abo"


def measure_pairs(tool, paths, commons_count, products):
    with TemporaryDirectory() as tmp:
        refs = []
        for i, path in enumerate(paths):
            ref = Path(tmp) / f"{i:04d}.ppm"
            open_rgb(path).save(ref)
            refs.append(ref)
        rows = run_lines(tool, "pairs", *refs)

    different = {algo: [] for algo in ALGORITHMS}
    viewpoints = {algo: [] for algo in ALGORITHMS}
    counts = dict.fromkeys(("commons", "cross", "abo", "same_listing", "same_model"), 0)
    for row in rows:
        kind = pair_kind(row["a"], row["b"], commons_count, products)
        counts[kind] += 1
        if kind == "same_model":
            continue
        target = viewpoints if kind == "same_listing" else different
        for algo, values in target.items():
            values.append(row[algo])
    return {"different": different, "viewpoints": viewpoints, "counts": counts}


def values_of(raw, page, convert):
    values = convert(np.array([value for value in raw if value is not None], dtype=float))
    # Round the reconstructed value to the integer Hamming distance.
    return np.rint(values) if page.BITS else values


def fixed_far(negatives, lower, ideal, bits):
    """Largest admissible cutoff, with inclusive acceptance and no splitting of ties."""
    if not negatives.size:
        return None
    sign = 1 if lower else -1
    budget = negatives.size // FAR_DENOMINATOR
    first_excluded = np.partition(sign * negatives, budget)[budget]
    threshold = first_excluded - 1 if bits else np.nextafter(first_excluded, -np.inf)
    if threshold < sign * ideal:
        return None
    return int(sign * threshold) if bits else float(sign * threshold)


def accepted(values, threshold, lower):
    if threshold is None:
        return 0
    return int(np.count_nonzero(values <= threshold if lower else values >= threshold))


def acceptance(values, attempted, threshold, lower, *, conditional=False):
    count = accepted(values, threshold, lower)
    denominator = values.size if conditional else attempted
    return {"attempted": attempted, "eligible": values.size, "accepted": count,
            "rate": count / denominator if denominator else None}


def secondary(copies, negatives, lower, ideal, bits):
    stats = {"d_prime": None, "threshold_at_95_recall": None, "far_at_recall": {},
             "collisions": {"zero_distance": accepted(negatives, ideal, lower),
                            "within_two_bits": accepted(negatives, 2, True) if bits else None}}
    if copies.size and negatives.size:
        for level in RECALL_LEVELS:
            dprime, cutoff, far = separability(copies, negatives, lower, recall=level / 100)
            if level == 95:
                stats["d_prime"] = float(dprime) if math.isfinite(dprime) else None
                stats["threshold_at_95_recall"] = float(cutoff)
            stats["far_at_recall"][str(level)] = float(far)
    return stats


def summarize(copies, pairs, empty=None):
    """One comparison scenario's metrics, including the separate ABO viewpoint positives."""
    results = {}
    for algo, page in ALGORITHMS.items():
        label, lower, convert, limits, _ = metric(page)
        ideal = limits[0] if lower else limits[1]
        by_edit = {name: [result[algo][name][0][1] for result in copies]
                   for name in COPY_STRENGTHS}
        edits = {name: values_of(raw, page, convert) for name, raw in by_edit.items()}
        pooled = np.concatenate(list(edits.values()))
        different = pairs["different"][algo]
        viewpoints = pairs["viewpoints"][algo]
        negatives = values_of(different, page, convert)
        summary = {"metric": label, "lower_is_closer": lower,
                   "copies": {"attempted": len(copies) * len(edits), "eligible": pooled.size},
                   "different": {"attempted": len(different), "eligible": negatives.size},
                   "secondary": secondary(pooled, negatives, lower, ideal, page.BITS)}
        if empty is not None:
            flags = [row[algo] for row in empty]
            summary["empty_digests"] = {"attempted": len(flags), "eligible": sum(
                flag is not None for flag in flags), "all_zero": sum(flag == 1 for flag in flags)}
        else:
            summary["at_fixed_far"] = operating_point(
                edits, len(copies), negatives, len(different),
                values_of(viewpoints, page, convert), len(viewpoints), lower, ideal, page.BITS)
        results[algo] = summary
    return results


def operating_point(edits, originals, negatives, attempted_negatives, viewpoints,
                    attempted_viewpoints, lower, ideal, bits):
    """Recall at the cutoff that keeps FAR ≤ 1/FAR_DENOMINATOR: `edits` maps each moderate
    edit to the comparable values of its `originals` copies; refused comparisons count as
    misses through the attempted counts."""
    threshold = fixed_far(negatives, lower, ideal, bits)
    pooled = np.concatenate(list(edits.values()))
    return {
        "threshold": threshold,
        "negatives": acceptance(negatives, attempted_negatives, threshold, lower,
                                conditional=True),
        "copies_accepted": acceptance(pooled, originals * len(edits), threshold, lower),
        "recall_by_edit": {name: acceptance(vals, originals, threshold, lower)
                           for name, vals in edits.items()},
        "same_listing_views": acceptance(viewpoints, attempted_viewpoints, threshold, lower),
    }


def git(*args):
    return subprocess.check_output(["git", *args], cwd=ROOT, text=True).splitlines()


def package_versions():
    return {
        "python": platform.python_version(),
        "pillow": pillow_version,
        "pillow_codecs": {codec: features.version(codec) for codec in ("jpg", "webp", "avif")},
        "numpy": np.__version__,
    }


def cache_versions():
    # The executable includes the actual linked decoder and compiler options. The
    # Python versions and codec versions also decide which pixels reach it.
    return json.dumps(package_versions())


def metadata(tool):
    build, = run_lines(tool, "build-info")
    host = machine()
    host["os_version"] = platform.mac_ver()[0] or platform.release()
    vendors = {parts[1]: parts[0] for row in git("submodule", "status", "--", "vendor")
               if (parts := row[1:].split())}
    sources = fingerprint(LIBRARY + ["CMakeLists.txt", "CMakePresets.json", "cmake/*",
                                     "vendor/stb_*.h"], extra=json.dumps(vendors, sort_keys=True))
    return {
        "date_utc": datetime.now(UTC).date().isoformat(),
        "machine": host,
        "library_source_commit": git("log", "-1", "--format=%H", "--", "src", "include",
                                     "CMakeLists.txt", "cmake", "vendor")[0],
        "source_inputs_sha256": sources,
        "vendor_commits": vendors,
        **build,
        **package_versions(),
    }


def dataset(tool, versions, name, positives, paths, product_rows):
    def key(inputs, extra=""):
        return cache_key([tool, *inputs], versions + extra, also=[QUALITY_SOURCE])

    def copies():
        with ProcessPoolExecutor() as pool:
            return list(pool.map(measure_copies, ((tool, path) for path in positives)))

    copy_rows = cached(f"quality-{name}-copies", key(positives), copies,
                       f"quality, {name} copies")
    pairs = cached(f"quality-{name}-pairs", key(paths, json.dumps(product_rows)),
                   lambda: measure_pairs(tool, paths, len(positives), product_rows),
                   f"quality, {name} pairs")
    empty = run_lines(tool, "empty-digests", *positives) if name == "synthetic" else None
    return {"algorithms": summarize(copy_rows, pairs, empty), "pair_counts": pairs["counts"]}


def measure_synthetic(tool, versions):
    # A simultaneous site run can write the synthetic files under its own cache.
    with TemporaryDirectory() as tmp:
        run_lines(tool, "corpus", tmp)
        synthetic = sorted(Path(tmp).glob("*.ppm"))
        record = dataset(tool, versions, "synthetic", synthetic, synthetic, [])
    record["images"] = len(synthetic)
    del record["pair_counts"]
    return record


def measure(tool, allow_incomplete):
    info = metadata(tool)
    versions = cache_versions()
    commons, commons_problems = fetch_corpus.fetch()
    abo, abo_problems, _ = fetch_products.fetch()
    problems = commons_problems + abo_problems
    if problems and not allow_incomplete:
        raise RuntimeError("incomplete photo corpus:\n" + "\n".join(problems))
    if problems:
        print(f"quality: photo record unavailable ({len(problems)} missing files)", file=sys.stderr)
    products = fetch_products.read_manifest()
    synthetic_record = measure_synthetic(tool, versions)
    return {
        "schema_version": 1,
        "run": info,
        "corpora": {
            "mirror_repository": fetch_corpus.MIRROR_REPO,
            "commons": {"commit": fetch_corpus.MIRROR_COMMIT, "available": len(commons),
                        "images": len(fetch_corpus.read_manifest())},
            "abo": {"commit": fetch_products.PRODUCTS_MIRROR_COMMIT, "available": len(abo),
                    "images": len(products)},
        },
        "target_far": 1 / FAR_DENOMINATOR,
        "far_denominator": "eligible_negatives",
        "primary_recall_denominator": "attempted_positives",
        "copy_edits": COPY_STRENGTHS,
        "photos": None if problems else dataset(tool, versions, "photos", commons, commons + abo,
                                                products),
        "synthetic": synthetic_record,
    }


def percent(rate):
    return "—" if rate is None else f"{rate:.3%}"


def score(value):
    # Use round-trip precision: a displayed cutoff must preserve the tie rule.
    return "—" if value is None else f"`{value!r}`"


def count(stats):
    return f"{stats['accepted']:,}/{stats['attempted']:,}"


def secondary_table(record, synthetic=False):
    header = ["Algorithm", "d′", "Threshold at 95% recall", "FAR at 90%", "FAR at 95%",
              "FAR at 99%", "At distance 0", "Within 2 bits", "Eligible negatives"]
    if synthetic:
        header += ["All-zero digests"]
    rows = []
    for algo, summary in record["algorithms"].items():
        stats = summary["secondary"]
        collisions = stats["collisions"]
        negatives = summary["different"]
        dprime = stats["d_prime"]
        row = [TITLES[algo], "—" if dprime is None else f"{dprime:.3f}",
               score(stats["threshold_at_95_recall"]),
               *[percent(stats["far_at_recall"].get(str(level))) for level in RECALL_LEVELS],
               collisions["zero_distance"],
               "—" if collisions["within_two_bits"] is None else collisions["within_two_bits"],
               f"{negatives['eligible']:,}/{negatives['attempted']:,}"]
        if synthetic:
            empty = summary["empty_digests"]
            row.append(f"{empty['all_zero']}/{empty['eligible']}")
        rows.append(row)
    return table(header, rows)


def photo_tables(photos):
    pair_counts = photos["pair_counts"]
    algorithms = photos["algorithms"]
    primary = [(algo, values["at_fixed_far"]) for algo, values in algorithms.items()]
    directions = ["≤" if values["lower_is_closer"] else "≥" for values in algorithms.values()]
    headers = ["Algorithm", "Metric", "Cutoff", "Observed FAR", "Moderate copies",
               "Same-listing views"]
    operating = table(headers, (
        [TITLES[algo], algorithms[algo]["metric"],
         "—" if stats["threshold"] is None else f"{direction} {score(stats['threshold'])}",
         percent(stats["negatives"]["rate"]),
         f"{percent(stats['copies_accepted']['rate'])} ({count(stats['copies_accepted'])})",
         f"{percent(stats['same_listing_views']['rate'])} ({count(stats['same_listing_views'])})"]
        for (algo, stats), direction in zip(primary, directions)
    ))
    units = {name: label for name, label, _ in transforms()}
    recall = table(["Moderate edit", "Strength", *[TITLES[key] for key in algorithms]], (
        [name, f"{strength:g} ({units[name]})",
         *[percent(stats["recall_by_edit"][name]["rate"]) for _, stats in primary]]
        for name, strength in COPY_STRENGTHS.items()
    ))
    return f"""## Photographs

The negative pool contains {sum(pair_counts[k] for k in ("commons", "cross", "abo")):,}
attempted pairs ({pair_counts['commons']:,} within Commons, {pair_counts['cross']:,} across
corpora and {pair_counts['abo']:,} within ABO). The {pair_counts['same_listing']:,}
same-listing ABO pairs form the separate viewpoint scenario. Another
{pair_counts['same_model']:,} pairs from different listings of the same model are excluded.

### Operating point at FAR ≤ 10⁻³

{operating}

### Recall by edit at FAR ≤ 10⁻³

{recall}

### Secondary photo metrics

{secondary_table(photos)}"""


def markdown(record):
    info = record["run"]
    host = info["machine"]
    corpora = record["corpora"]
    codecs = ", ".join(f"{name} {version}" for name, version in info["pillow_codecs"].items())
    rows = [
        ("Date (UTC)", info["date_utc"]),
        ("Machine", f"{host['cpu']} ({host['cores']} logical cores), {host['os']} {host['os_version']}"),
        ("Library source", f"`{info['library_source_commit']}`"),
        ("Library build", f"`{info['build_info']}`"),
        ("Compiler", info.get("compiler", "—")),
        ("Python packages", f"Python {info['python']}, Pillow {info['pillow']}, NumPy {info['numpy']}"),
        ("Pillow codecs", codecs),
        ("Commons mirror commit", f"`{corpora['commons']['commit']}` ({corpora['commons']['images']} images)"),
        ("ABO mirror commit", f"`{corpora['abo']['commit']}` ({corpora['abo']['images']} images)"),
    ]
    photos = record["photos"]
    measured = (photo_tables(photos) if photos else
                "## Photographs\n\nThe full photo record is unavailable in this build. "
                f"The cache has {corpora['commons']['available']}/{corpora['commons']['images']} "
                f"Commons photos and {corpora['abo']['available']}/{corpora['abo']['images']} "
                "ABO photos.")
    synthetic = record["synthetic"]
    return f"""---
title: 'Hash quality record'
description: 'Recall by copy edit at a fixed false-accept rate, same-listing viewpoint recall and secondary metrics on photographic and synthetic corpora.'
---

# Hash quality record

Regenerate the checked-in report with `make quality`. The [machine-readable record](quality.json)
has sample counts, algorithm revisions, decoder commits and unrounded metrics.

{table(["Run", "Conditions"], rows)}

## Method

Each Commons original is paired with each moderate edit at the strength shown in the
table. The same edits, pixel preparation and comparison functions drive the site's
algorithm charts. The cutoff uses both photo corpora and accepts at most one in 1,000
comparable negatives. Tied values enter together. A dash in the cutoff column means
the admissible rule accepts no matches. Recall counts every attempted positive pair
and treats refused comparisons as misses. FAR uses the eligible negative pairs.

The secondary metrics use comparable pairs for both classes. Distance zero is the
metric's exact match score (similarity 1 or distance 0). The two-bit collision count
applies to Hamming metrics. All-zero counts use the digest bytes of each synthetic original.

{measured}

## Synthetic corpus

These {synthetic['images']} generated originals exercise the hashes on structured and
degenerate inputs. The negative pool contains all pairs of distinct originals.

{secondary_table(synthetic, synthetic=True)}
"""


def write_file(path, content):
    """Publish a whole report file in one rename."""
    with NamedTemporaryFile(mode="w", encoding="utf-8", dir=path.parent, delete=False) as tmp:
        tmp_name = Path(tmp.name)
        try:
            tmp.write(content)
            tmp.close()
            tmp_name.chmod(0o644)
            tmp_name.replace(path)
        finally:
            tmp_name.unlink(missing_ok=True)


def check(tool, record_path):
    """Measure the synthetic corpus alone and diff it with the committed record's section.

    The corpus is generated in-tree and every input is pinned, so equality is exact: a
    tolerance would let a small hash-value change through without a record update.
    """
    expected = json.loads(record_path.read_text(encoding="utf-8"))["synthetic"]
    measured = measure_synthetic(tool, cache_versions())
    # The same serialization as the record, so the diff reads like a diff of the file.
    lines = [json.dumps(value, indent=2, allow_nan=False).splitlines(keepends=True)
             for value in (expected, measured)]
    diff = "".join(difflib.unified_diff(*lines, f"{record_path} (synthetic)", "measured"))
    if diff:
        raise RuntimeError("the synthetic corpus differs from the record; regenerate it "
                           "with `make quality` in the commit that changes the hashes\n" + diff)
    print(f"quality: the synthetic corpus matches {record_path}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tool", required=True, type=Path)
    target = parser.add_mutually_exclusive_group(required=True)
    target.add_argument("--out", type=Path)
    target.add_argument("--check", type=Path, metavar="RECORD",
                        help="compare the synthetic corpus with RECORD's, writing nothing")
    parser.add_argument("--allow-incomplete", action="store_true",
                        help="publish a site report with only synthetic measurements if photos are missing")
    args = parser.parse_args()
    try:
        if args.check:
            check(args.tool, args.check)
            return
        record = measure(args.tool, args.allow_incomplete)
    except RuntimeError as error:
        parser.exit(1, f"quality: {error}\n")
    args.out.mkdir(parents=True, exist_ok=True)
    write_file(args.out / "quality.json", json.dumps(record, indent=2, allow_nan=False) + "\n")
    write_file(args.out / "quality.md", markdown(record))
    print(f"quality: {args.out / 'quality.json'} and {args.out / 'quality.md'}")


if __name__ == "__main__":
    main()
