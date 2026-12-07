"""The figure and tables of docs/guide/libraries.md: libphash beside other perceptual
hashing libraries, from the checked-in records docs/benchmarks/quality.json (libphash) and
docs/benchmarks/libraries.json (the others, measure/libraries.py). Both records come from
one machine and the same corpora; the site build draws them and measures nothing.
"""
import json
import os

import matplotlib.pyplot as plt

from draw.markdown import table, write_text
from draw.style import save, style_axes
from measure.cache import ROOT
from pages import TITLES

NAME = "libraries"
FAMILIES = ["ahash", "dhash", "phash", "whash", "mhash", "bmh", "radial", "color_hash",
            "color_moments"]
FAMILY_TITLES = {**TITLES, "pdq": "PDQ"}


def records():
    with open(os.path.join(ROOT, "docs/benchmarks/quality.json")) as f:
        quality = json.load(f)
    with open(os.path.join(ROOT, "docs/benchmarks/libraries.json")) as f:
        others = json.load(f)
    for corpus in ("commons", "abo"):
        if quality["corpora"][corpus]["commit"] != others["corpora"][corpus]["commit"]:
            raise SystemExit(f"libraries: the two records measure different {corpus} corpora; "
                             "run `make libraries` after `make quality`")
    return quality, others


def rows(quality, others):
    """One row per hash: (family, library, key in the times, at_fixed_far), libphash's
    first in each family, PDQ beside pHash."""
    out = []
    for family in FAMILIES:
        out.append((family, "libphash", f"libphash/{family}",
                    quality["photos"]["algorithms"][family]["at_fixed_far"]))
        for key, c in others["contenders"].items():
            if c["family"] == family or (family == "phash" and c["family"] == "pdq"):
                out.append((c["family"], c["library"], key, c["at_fixed_far"]))
    return out


def pct(stats):
    return "—" if stats["rate"] is None else f"{stats['rate']:.0%}"


def recall_table(table_rows, edits, out):
    head = ["Hash", "Library", "Copies", *edits]
    body = [[FAMILY_TITLES[family], library, pct(stats["copies_accepted"]),
             *[pct(stats["recall_by_edit"][name]) for name in edits]]
            for family, library, _, stats in table_rows]
    write_text(os.path.join(out, NAME), "recall-table.md", table(head, body))


def time_table(table_rows, times, out):
    head = ["Hash", "Library"]
    for size in ("small", "large"):
        head += [f"{times[size]['pixels']}", "× libphash"]
    body = []
    for family, library, key, _ in table_rows:
        row = [FAMILY_TITLES[family], library]
        for size in ("small", "large"):
            own = times[size][f"libphash/{'phash' if family == 'pdq' else family}"]["min_ms"]
            t = times[size][key]["min_ms"]
            row += [f"{t:.2f} ms" if t < 100 else f"{t:.0f} ms",
                    "" if library == "libphash" else f"{t / own:.1f}"]
        body.append(row)
    write_text(os.path.join(out, NAME), "time-table.md", table(head, body))


def footnote(quality, others, out):
    run, c = others["run"], others["run"]["contenders"]
    host = run["machine"]
    write_text(os.path.join(out, NAME), "footnote.md",
               f"Measured on {run['date_utc']}, {host['cpu']}, {host['os']}: libphash "
               f"`{run['build_info']}`, OpenCV {c['opencv']} (img_hash), pHash at commit "
               f"`{c['phash_commit'][:12]}`, imagehash {c['imagehash']} (SciPy {c['scipy']}, "
               f"PyWavelets {c['pywavelets']}), pdqhash {c['pdqhash']}, Pillow "
               f"{run['pillow']}, Python {run['python']}. libphash's quality comes from the "
               f"[quality record](../benchmarks/quality.md) of {quality['run']['date_utc']}, "
               "on the same corpora.")


def scatter(table_rows, times, out):
    """One panel per family: each library's share of copies found at FAR ≤ 10⁻³ against its
    time from a 20-megapixel JPEG to the hash; libphash in the accent."""
    def fig(c):
        figure, axes = plt.subplots(3, 3, figsize=(10, 8.4), sharey=True)
        xs = [times["large"][key]["min_ms"] for _, _, key, _ in table_rows]
        for ax, family in zip(axes.flat, FAMILIES):
            style_axes(ax, c)
            ax.set_xscale("log")
            ax.set_xlim(min(xs) / 1.6, max(xs) * 5)
            ax.set_ylim(-0.1, 1.08)
            ax.set_title(FAMILY_TITLES[family], color=c["ink"], fontsize=10, loc="left")
            points = sorted(((times["large"][key]["min_ms"], stats["copies_accepted"]["rate"],
                              library if fam == family else f"{library} (PDQ)")
                             for fam, library, key, stats in table_rows
                             if fam == family or (family == "phash" and fam == "pdq")),
                            key=lambda p: -p[1])
            # Labels to the right, from the top down, at least a line apart, each joined
            # to its point: the points of one panel often lie on top of each other.
            label_y = 2.0
            for x, y, label in points:
                own = label == "libphash"
                label_y = min(y, label_y - 0.11)
                ax.plot(x, y, "o", color=c["accent"] if own else c["muted"], markersize=6,
                        zorder=3)
                ax.annotate(label, (x, y), xytext=(x * 1.6, label_y), va="center",
                            color=c["accent"] if own else c["ink"], fontsize=8,
                            arrowprops={"arrowstyle": "-", "color": c["grid"],
                                        "linewidth": 0.8, "shrinkA": 0, "shrinkB": 3})
        for ax in axes[:, 0]:
            ax.set_ylabel("copies found", color=c["muted"], fontsize=9)
            ax.yaxis.set_major_formatter(lambda v, _: f"{v:.0%}")
        for ax in axes[-1, :]:
            ax.set_xlabel("ms, 20 Mpx JPEG → hash", color=c["muted"], fontsize=9)
        figure.tight_layout()
        return figure

    save(fig, os.path.join(out, NAME), "quality-cost")


def figures(tool, image, out, timing):
    quality, others = records()
    table_rows = rows(quality, others)
    recall_table(table_rows, list(others["copy_edits"]), out)
    time_table(table_rows, others["times"], out)
    footnote(quality, others, out)
    scatter(table_rows, others["times"], out)
