#!/usr/bin/env python3
"""Packs a built site as the archive scripts/site/add_archives.sh unpacks under /X.Y/.

The pages link to each other by relative paths, so they work from any directory. The site's
own address is moved to /X.Y/ where it is written out: the canonical URL and link preview, a
link by its full URL, 404.html, and the sitemap, which instant navigation reads. Every page
gets `noindex`, so a search finds the latest documentation, and a line above its header that
says which version it describes and links to the latest.

The same site gives the same bytes (scripts/release/deterministic_archive.py).

Usage: scripts/site/archive_site.py <built site dir> <X.Y> <archive.tar.gz>
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
import tomllib
from pathlib import Path
from urllib.parse import urlsplit

ROOT = Path(__file__).resolve().parents[2]
ANNOUNCE = '<div data-md-component="announce">'


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__.strip().splitlines()[-1])
    site, minor, out = sys.argv[1:]
    with open(ROOT / "zensical.toml", "rb") as f:
        latest = tomllib.load(f)["project"]["site_url"]
    here = f"{latest}{minor}/"
    # Not the address of a version archived before this one, which the footer links to.
    own_address = re.compile(re.escape(latest) + r"(?!\d+\.\d+/)")
    path = urlsplit(latest).path.rstrip("/")
    banner = (f'{ANNOUNCE}<aside class="md-banner"><div class="md-banner__inner md-grid md-typeset">'
              f'This is the documentation of libphash {minor}. '
              f'<a href="{latest}">Go to the latest version</a>.</div></aside>')

    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp, minor)
        shutil.copytree(site, root)
        for page in root.rglob("*.html"):
            text = page.read_text(encoding="utf-8")
            if text.count("<head>") != 1 or text.count(ANNOUNCE) != 1:
                sys.exit(f"archive_site: {page.relative_to(root)} has no single <head> and "
                         "announce block to mark")
            text = own_address.sub(here, text)
            for end in ("/", '"'):
                text = text.replace(f'"{path}{end}', f'"{path}/{minor}{end}')
            text = text.replace("<head>", '<head>\n    <meta name="robots" content="noindex">')
            page.write_text(text.replace(ANNOUNCE, banner), encoding="utf-8")
        sitemap = root / "sitemap.xml"
        sitemap.write_text(sitemap.read_text(encoding="utf-8").replace(latest, here), encoding="utf-8")
        subprocess.run([sys.executable, ROOT / "scripts/release/deterministic_archive.py", tmp, minor, out],
                       env={**os.environ, "SOURCE_DATE_EPOCH": "0"}, check=True)


if __name__ == "__main__":
    main()
