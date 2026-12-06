#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Read and validate the product version defined by include/zov_version.h."""

from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[1]
HEADER = ROOT / "include" / "zov_version.h"
SEMVER = re.compile(
    r"^(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)"
    r"(?:-((?:0|[1-9][0-9]*|[0-9A-Za-z-]*[A-Za-z-][0-9A-Za-z-]*)"
    r"(?:\.(?:0|[1-9][0-9]*|[0-9A-Za-z-]*[A-Za-z-][0-9A-Za-z-]*))*))?$"
)
SOURCE_SUFFIXES = {
    ".c", ".h", ".mk", ".sh", ".ps1", ".yml", ".yaml", ".toml", ".py", ".md"
}


def read_version(path=HEADER):
    """Parse one strict set of numeric components and prerelease suffix."""
    text = Path(path).read_text(encoding="utf-8")
    values = {}
    for name in ("MAJOR", "MINOR", "PATCH"):
        matches = re.findall(
            rf"^#define ZOV_VERSION_{name} ([0-9]+)$", text, re.MULTILINE
        )
        if len(matches) != 1:
            raise ValueError(f"expected exactly one ZOV_VERSION_{name} definition")
        values[name] = matches[0]

    prerelease = re.findall(
        r'^#define ZOV_VERSION_PRERELEASE "([^"\r\n]*)"$', text, re.MULTILINE
    )
    if len(prerelease) != 1:
        raise ValueError("expected exactly one quoted ZOV_VERSION_PRERELEASE definition")

    required_derived_lines = (
        "#define ZOV_VERSION_STRINGIFY_DETAIL(value) #value",
        "#define ZOV_VERSION_STRINGIFY(value) ZOV_VERSION_STRINGIFY_DETAIL(value)",
        '    ZOV_VERSION_STRINGIFY(ZOV_VERSION_MAJOR) "." \\',
        '    ZOV_VERSION_STRINGIFY(ZOV_VERSION_MINOR) "." \\',
        '    ZOV_VERSION_STRINGIFY(ZOV_VERSION_PATCH) ZOV_VERSION_PRERELEASE',
    )
    if any(line not in text for line in required_derived_lines) or not re.search(
        r"^#define ZOV_VERSION_STRING \\\s*$", text, re.MULTILINE
    ):
        raise ValueError("ZOV_VERSION_STRING must be derived from the version components")

    version = ".".join(values[name] for name in ("MAJOR", "MINOR", "PATCH"))
    suffix = prerelease[0]
    if suffix and not suffix.startswith("-"):
        raise ValueError("ZOV_VERSION_PRERELEASE must be empty or start with '-'")
    version += suffix
    if not SEMVER.fullmatch(version):
        raise ValueError(f"invalid semantic version in {path}: {version!r}")
    return version


def check_product_version_duplicates(version):
    """Reject a copy of the current product version in executable source/config."""
    duplicates = []
    for path in ROOT.rglob("*"):
        if not path.is_file() or path.suffix not in SOURCE_SUFFIXES:
            continue
        relative = path.relative_to(ROOT)
        if relative == Path("include/zov_version.h") or relative == Path("docs/releases/changelog.md") or any(
            part in {".git", "vendor", "build", "dist"} for part in relative.parts
        ):
            continue
        try:
            text = path.read_text(encoding="utf-8")
        except (OSError, UnicodeError):
            continue
        if re.search(rf"(?<![0-9A-Za-z]){re.escape(version)}(?![0-9A-Za-z])", text):
            duplicates.append(str(relative))
    if duplicates:
        raise ValueError(
            "current product version is duplicated outside include/zov_version.h: "
            + ", ".join(sorted(duplicates))
        )
    return True


def check_nightly_metadata():
    """Keep rolling nightly publication metadata independent of product versions."""
    workflow = (ROOT / ".github" / "workflows" / "ci.yml").read_text(encoding="utf-8")
    marker = "      - name: Publish GitHub Release\n"
    if marker not in workflow:
        raise ValueError("nightly GitHub release step was not found")
    metadata = workflow.split(marker, 1)[1].split("\n      - name:", 1)[0]
    required = (
        "          tag_name: nightly",
        "          name: Zov Nightly",
        "          prerelease: true",
        "          make_latest: false",
        "          overwrite_files: true",
        "          fail_on_unmatched_files: true",
        "            all-dist/*.tar.gz",
        "            all-dist/SHA256SUMS",
        "            install.sh",
        "            install.ps1",
        "            Zov nightly build from tested commit `${{ github.sha }}`.",
    )
    if any(line not in metadata for line in required):
        raise ValueError("nightly release tag, title, or tested-commit description changed")
    if re.search(r"\b\d+\.\d+\.\d+(?:-[0-9A-Za-z.-]+)?\b", metadata):
        raise ValueError("nightly release metadata must not include a product version")
    if re.search(r"\$\{\{[^}]*version[^}]*\}\}", metadata, re.IGNORECASE):
        raise ValueError("nightly release metadata must not interpolate a product version")


def check_tag(tag):
    """Validate a stable workflow tag against the canonical product version."""
    version = read_version()
    if tag.removeprefix("v") != version:
        raise ValueError(f"release tag {tag!r} does not match canonical version {version!r}")


def main(argv):
    try:
        version = read_version()
        if len(argv) == 2 and argv[0] == "--check-tag":
            check_tag(argv[1])
            print(f"Release tag {argv[1]} matches Zov {version}.")
        elif argv == ["--check"]:
            print(f"Canonical Zov version: {version}")
        elif argv == ["--check-duplicates"]:
            check_product_version_duplicates(version)
            print("No duplicate product version definitions found.")
        elif argv == ["--check-nightly"]:
            check_nightly_metadata()
            print("Nightly release metadata is version-independent.")
        elif not argv or argv == ["--print"]:
            print(version)
        else:
            raise ValueError("usage: zov_version.py [--print|--check|--check-duplicates|--check-nightly|--check-tag TAG]")
    except (OSError, ValueError) as error:
        print(f"version check failed: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
