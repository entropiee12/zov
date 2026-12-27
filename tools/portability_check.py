#!/usr/bin/env python3
"""Validate portability tiers and architectural boundaries in the Zov tree."""

import json
import re

from ces_common import Finding, matches, paths, run, text_at

REQUIRED_SCOPES = {
    "src/*.c", "include/*.h", "pkg/*.c", "pkg/*.h", "runtime/*.c", "runtime/*.h",
    "experimental/*.c", "experiments/*.c", "tools/*.sh", "tools/*.c",
    "tools/modules/*.mk",
    "tools/*.h", "tools/*.ps1", "tools/compiler.mk", "Makefile",
    "install.sh", "install.ps1", "tests/*.sh",
}


def _visible_c(source):
    """Keep preprocessor/code tokens while blanking comments and string data."""
    token = re.compile(r'/\*[\s\S]*?\*/|//[^\n]*|"(?:\\[\s\S]|[^"\\])*"|\'(?:\\[\s\S]|[^\'\\])*\'')
    return token.sub(lambda m: re.sub(r"[^\n]", " ", m.group()), source)


def _components(config):
    result = {}
    for component in config["components"]:
        tier = component["tier"]
        if tier not in (1, 2, 3, 4) or not isinstance(component.get("boundary"), str):
            raise ValueError("component entries need a tier from 1 to 4 and a boundary description")
        for pattern in component["paths"]:
            result.setdefault(tier, []).append(pattern)
    return result


def component_metadata(config, path, tier, field):
    return any(
        component.get("tier") == tier
        and matches(path, component.get("paths", []))
        and isinstance(component.get(field), str)
        and component[field].strip()
        for component in config["components"]
    )


def check(args, _ces_config):
    config_path = args.root / "tools/portability.json"
    config = json.loads(config_path.read_text(encoding="utf-8"))
    if config.get("version") != 1:
        raise ValueError("unsupported portability classification version")
    missing_scopes = REQUIRED_SCOPES - set(config.get("first_party_scopes", []))
    if missing_scopes:
        raise ValueError("required first-party scopes were removed: " + ", ".join(sorted(missing_scopes)))
    tiers = _components(config)
    tracked = paths(args.root, "ls-files") | paths(args.root, "ls-files", "--others", "--exclude-standard")
    source_paths = sorted(path for path in tracked if matches(path, REQUIRED_SCOPES))
    classifications = {}

    for path in source_paths:
        owners = [tier for tier, patterns in tiers.items() if matches(path, patterns)]
        if len(owners) == 0:
            yield Finding(path, 1, "CES-016", "error", "First-party component has no portability tier.",
                          "Classify the component by responsibility and document its architectural boundary.")
            continue
        if len(owners) > 1:
            yield Finding(path, 1, "CES-016", "error", f"Component matches multiple portability tiers: {owners}.",
                          "Give each component one non-overlapping portability classification.")
            continue
        classifications[path] = owners[0]

    for tier, patterns in tiers.items():
        for pattern in patterns:
            if not any(matches(path, [pattern]) for path in source_paths):
                yield Finding("tools/portability.json", 1, "CES-016", "error",
                              f"Classification pattern has no current first-party component: {pattern}.",
                              "Remove stale mappings or update the component inventory deliberately.")

    tier3 = config["tier3_boundaries"]
    for path, tier in classifications.items():
        source = text_at(args.root, path)
        visible = _visible_c(source) if path.endswith((".c", ".h")) else source
        if tier == 1 and path.endswith((".c", ".h")):
            for number, line in enumerate(visible.splitlines(), 1):
                include = re.match(r"\s*#\s*include\s*[<\"]([^>\"]+)", line)
                if include and include.group(1) in config["tier1_forbidden_headers"]:
                    yield Finding(path, number, "CES-016", "error",
                                  f"Tier 1 source includes operating-system header {include.group(1)}.",
                                  "Move host interaction behind a documented platform interface.")
                for api in config["tier1_forbidden_apis"]:
                    if re.search(rf"\b{re.escape(api)}\s*\(", line):
                        yield Finding(path, number, "CES-016", "error",
                                      f"Tier 1 source calls operating-system API {api}.",
                                      "Move host interaction behind a documented platform interface.")
        if tier in (1, 2) and path.endswith((".c", ".h")):
            for boundary in tier3:
                if path == boundary or matches(path, [boundary]):
                    continue
                boundary_name = boundary.rsplit("/", 1)[-1]
                stem = boundary_name.replace("*", "")
                if stem and re.search(rf"\b{re.escape(stem)}", visible):
                    yield Finding(path, 1, "CES-016", "review",
                                  f"Portable component references Tier 3 boundary {boundary}.",
                                  "Confirm the dependency uses a documented interface and does not expose native details.")
        if tier == 4:
            if not matches(path, config["experimental_markers"]):
                yield Finding(path, 1, "CES-017", "error", "Experimental component is outside an explicit experimental area.",
                              "Keep experimental implementation isolated and opt-in.")
            if not component_metadata(config, path, tier, "opt_in"):
                yield Finding(path, 1, "CES-017", "error", "Experimental component has no explicit opt-in mechanism.",
                              "Document how the feature stays disabled in the stable compiler by default.")
            if not component_metadata(config, path, tier, "validation"):
                yield Finding(path, 1, "CES-017", "error", "Experimental component has no independent validation plan.",
                              "Document experimental-specific tests and promotion evidence.")


if __name__ == "__main__":
    raise SystemExit(run(__doc__, check))
