#!/usr/bin/env python3
"""Converts docs/architecture.md into docs/architecture.pdf.

Mermaid draws the diagrams, pandoc builds the page, and Chrome or Chromium prints it. Only
the standard library of Python is used.

    tools/build-architecture-pdf.py                    docs/architecture.md
    tools/build-architecture-pdf.py docs/sources.md    another document
    tools/build-architecture-pdf.py --keep-html DIR    keeps the intermediate files
"""

import argparse
import json
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
STYLE = ROOT / "tools" / "docs" / "style.css"
MERMAID = "@mermaid-js/mermaid-cli@11.4.2"
BROWSERS = ("google-chrome", "google-chrome-stable", "chromium", "chromium-browser")
DIAGRAM = re.compile(r"^```mermaid$", re.MULTILINE)


class BuildError(Exception):
    """A problem that the user can solve."""


def find_program(names, purpose):
    for name in names:
        if path := shutil.which(name):
            return path
    raise BuildError(f"{' or '.join(names)} is required ({purpose}).")


def run(command, timeout, **options):
    """Runs a program and explains its failure."""
    try:
        result = subprocess.run(command, capture_output=True, text=True, timeout=timeout, check=False, **options)
    except subprocess.TimeoutExpired as error:
        raise BuildError(f"{pathlib.Path(command[0]).name} did not finish in {timeout} s.") from error
    if result.returncode != 0:
        details = (result.stderr or result.stdout).strip()[-2000:]
        raise BuildError(f"{pathlib.Path(command[0]).name} failed:\n{details}")
    return result.stdout


def without_document_links(text):
    """The links between the documents have no meaning in a single file."""
    return re.sub(r"\[([^\]]+)\]\((?:docs/)?[a-z-]+\.(?:md|pdf)(?:#[^)]*)?\)", r"\1", text)


def draw_diagrams(source, work, browser):
    """Replaces each Mermaid block by an SVG file. Returns the new document."""
    if not DIAGRAM.search(source.read_text(encoding="utf-8")):
        return source
    npx = find_program(["npx"], "it runs Mermaid")
    (work / "browser.json").write_text(json.dumps({"executablePath": browser}), encoding="utf-8")
    (work / "mermaid.json").write_text(json.dumps({
        "theme": "base",
        "themeVariables": {"fontSize": "15px", "primaryColor": "#e4f1ef", "primaryBorderColor": "#0f766e",
                           "primaryTextColor": "#17212b", "lineColor": "#52606d", "secondaryColor": "#eef2f5",
                           "tertiaryColor": "#f6f8f9", "noteBkgColor": "#fff7e0", "noteBorderColor": "#d9b44a"},
        "fontFamily": "Noto Sans, DejaVu Sans, sans-serif",
        "flowchart": {"curve": "basis"},
        "sequence": {"wrap": True, "actorMargin": 45, "width": 165, "messageFontSize": 14}}), encoding="utf-8")
    drawn = work / "drawn.md"
    run([npx, "--yes", MERMAID, "--quiet", "-p", str(work / "browser.json"), "-c", str(work / "mermaid.json"),
         "-i", str(source), "-o", str(drawn)], 600, env={**os.environ, "PUPPETEER_SKIP_DOWNLOAD": "1"})
    return drawn


def build(source, output, work):
    pandoc = find_program(["pandoc"], "it converts Markdown")
    browser = os.environ.get("CHROME") or find_program(BROWSERS, "it prints the PDF")
    document = work / "document.md"
    document.write_text(without_document_links(source.read_text(encoding="utf-8")), encoding="utf-8")
    drawn = draw_diagrams(document, work, browser)
    if (images := source.parent / "images").is_dir():
        shutil.copytree(images, work / "images", dirs_exist_ok=True)
    page = work / "document.html"
    run([pandoc, str(drawn), "--from", "markdown+gfm_auto_identifiers+tex_math_dollars", "--to", "html5",
         "--mathml", "--standalone", "--toc", "--toc-depth", "2", "--css", STYLE.as_uri(),
         "--metadata", "lang=en-US", "--metadata", f"pagetitle={source.stem}", "-o", str(page)], 120)
    printed = work / "document.pdf"
    run([browser, "--headless=new", "--disable-gpu", "--no-pdf-header-footer", "--allow-file-access-from-files",
         f"--user-data-dir={work / 'profile'}", f"--print-to-pdf={printed}", page.as_uri()], 180)
    if not printed.is_file() or not printed.read_bytes().startswith(b"%PDF-"):
        raise BuildError("The browser did not write the PDF.")
    # The previous document is only replaced by a complete one.
    shutil.copyfile(printed, output.with_suffix(".tmp"))
    output.with_suffix(".tmp").replace(output)


def main(arguments=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("source", nargs="?", type=pathlib.Path, default=ROOT / "docs" / "architecture.md")
    parser.add_argument("-o", "--output", type=pathlib.Path, help="default: the same name with .pdf")
    parser.add_argument("--keep-html", type=pathlib.Path, metavar="DIR", help="keep the intermediate files")
    options = parser.parse_args(arguments)
    source = options.source.resolve()
    output = (options.output or source.with_suffix(".pdf")).resolve()
    try:
        if not source.is_file():
            raise BuildError(f"{source} does not exist.")
        if options.keep_html:
            options.keep_html.mkdir(parents=True, exist_ok=True)
            build(source, output, options.keep_html.resolve())
        else:
            with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
                build(source, output, pathlib.Path(directory))
    except (BuildError, OSError) as error:
        print(f"Error: {error}", file=sys.stderr)
        return 1
    print(output)
    return 0


if __name__ == "__main__":
    sys.exit(main())
