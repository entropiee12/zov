#!/usr/bin/env python3
"""Check that module inventories cover compiler sources exactly once."""

from pathlib import Path
import re
import sys


ROOT = Path(__file__).resolve().parent.parent
MODULE_DIR = ROOT / "tools" / "modules"
ASSIGNMENT = re.compile(r"^(ZOV_[A-Z0-9_]+)\s*=\s*(.*)$")
INCLUDE = re.compile(r'^\s*#\s*include\s*[<"]([^>"]+)[>"]', re.MULTILINE)


def read_assignments(path):
    values = {}
    pending_name = None
    pending_value = []
    for line in path.read_text(encoding="utf-8").splitlines():
        if pending_name is None:
            match = ASSIGNMENT.match(line)
            if not match:
                continue
            pending_name, value = match.groups()
        else:
            value = line
        continued = value.rstrip().endswith("\\")
        pending_value.append(value.rstrip().removesuffix("\\"))
        if not continued:
            values[pending_name] = " ".join(pending_value).split()
            pending_name = None
            pending_value = []
    if pending_name is not None:
        raise ValueError(f"{path}: unterminated assignment {pending_name}")
    return values


def resolve_project_header(source, include):
    """Resolve an include using the compiler's source-relative and -I paths."""
    candidates = [
        source.parent / include,
        ROOT / include,
        ROOT / "include" / include,
        ROOT / "pkg" / include,
        ROOT / "lib" / "std" / include,
    ]
    for candidate in candidates:
        if candidate.is_file():
            return candidate.resolve().relative_to(ROOT.resolve()).as_posix()
    return None


def project_header_dependencies(source, visited=None):
    """Return project headers included directly or through another header."""
    visited = set() if visited is None else visited
    resolved_source = source.resolve()
    if resolved_source in visited:
        return set()
    visited.add(resolved_source)
    dependencies = set()
    for include in INCLUDE.findall(source.read_text(encoding="utf-8")):
        header = resolve_project_header(source, include)
        if header is not None:
            dependencies.add(header)
            dependencies.update(project_header_dependencies(ROOT / header, visited))
    return dependencies


def main():
    errors = []
    inventories = {}
    module_headers = {}
    for path in sorted(MODULE_DIR.glob("*.mk")):
        for name, values in read_assignments(path).items():
            if name.endswith("_OBJS"):
                inventories[name] = values
            elif name.endswith("_HEADERS"):
                module_headers[name.removesuffix("_HEADERS") + "_OBJS"] = set(values)
                for header in values:
                    if not (ROOT / header).is_file():
                        errors.append(f"{path.relative_to(ROOT)}: missing header {header}")

    objects = []
    for name, entries in inventories.items():
        if not entries:
            errors.append(f"{name} must list at least one object")
        for obj in entries:
            if not obj.endswith(".o"):
                errors.append(f"{name}: expected object path, found {obj}")
                continue
            source = obj[:-2] + ".c"
            if not (ROOT / source).is_file():
                errors.append(f"{name}: missing source {source}")
            else:
                header_name = name.removesuffix("_OBJS") + "_HEADERS"
                declared = module_headers.get(name, set())
                for header in sorted(project_header_dependencies(ROOT / source)):
                    if header not in declared:
                        errors.append(
                            f"{name}: {source} includes {header}, absent from {header_name}"
                        )
            objects.append((obj, name))

    seen = {}
    for obj, name in objects:
        if obj in seen:
            errors.append(f"{obj} appears in both {seen[obj]} and {name}")
        seen[obj] = name

    expected = {
        path.relative_to(ROOT).with_suffix(".o").as_posix()
        for directory in (ROOT / "src", ROOT / "pkg")
        for path in directory.glob("*.c")
        if path.name != "main.c"
    }
    actual = {obj for obj, _ in objects}
    for missing in sorted(expected - actual):
        errors.append(f"compiler source has no module owner: {missing}")
    for extra in sorted(actual - expected):
        errors.append(f"module object has no compiler source owner: {extra}")

    if errors:
        print("build module inventory failed:", file=sys.stderr)
        for error in errors:
            print(f"- {error}", file=sys.stderr)
        return 1
    print(f"build module inventory passed ({len(actual)} objects)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
