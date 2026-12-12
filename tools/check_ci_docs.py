#!/usr/bin/env python3
"""Run small validators before documentation-only changes may skip CI."""

from __future__ import annotations

import argparse
import json
from pathlib import Path

try:
    import tomllib
except ModuleNotFoundError:  # Python 3.9 maintainer environments.
    import tomli as tomllib

from ci_changed_paths import is_allowlisted_codex_support, is_allowlisted_doc


def validate(paths: list[str], repo: Path) -> list[str]:
    errors: list[str] = []
    if not paths:
        return ["no changed paths were supplied"]
    for name in paths:
        if not (is_allowlisted_doc(name) or is_allowlisted_codex_support(name)):
            errors.append(f"path is outside the documentation and Codex allowlists: {name!r}")
            continue
        path = repo / name
        if not path.exists():  # Deletions are valid documentation changes.
            continue
        if path.is_symlink():
            errors.append(f"documentation allowlist path must not be a symlink: {name}")
            continue
        try:
            data = path.read_bytes()
            text = data.decode("utf-8")
            if b"\0" in data:
                errors.append(f"documentation file contains a NUL byte: {name}")
                continue
            if name.endswith(".toml"):
                parsed = tomllib.loads(text)
                if name == ".codex/config.toml":
                    agents = parsed.get("agents", {})
                    for agent_name, agent in agents.items():
                        if not isinstance(agent, dict):
                            continue
                        config_file = agent.get("config_file")
                        if not config_file:
                            continue
                        role_path = Path(config_file)
                        if role_path.is_absolute() or ".." in role_path.parts:
                            errors.append(f"agent {agent_name!r} has unsafe role path {config_file!r}")
                            continue
                        role_file = repo / ".codex" / role_path
                        if not role_file.is_file() or role_file.is_symlink():
                            errors.append(
                                f"agent {agent_name!r} references missing or unsafe role file {config_file!r}"
                            )
                            continue
                        try:
                            tomllib.loads(role_file.read_text(encoding="utf-8"))
                        except (OSError, UnicodeDecodeError, tomllib.TOMLDecodeError) as exc:
                            errors.append(f"invalid role TOML in {config_file}: {exc}")
            if name.startswith(".agents/skills/") and name.endswith("/SKILL.md"):
                validate_skill(name, text, errors)
        except (OSError, UnicodeDecodeError) as exc:
            errors.append(f"cannot validate {name}: {exc}")
        except tomllib.TOMLDecodeError as exc:
            errors.append(f"invalid TOML in {name}: {exc}")
    return errors


def validate_skill(name: str, content: str, errors: list[str]) -> None:
    """Check the required Agent Skills frontmatter without executing examples."""
    expected_name = name.split("/")[-2]
    if not content.startswith("---\n"):
        errors.append(f"skill must start with YAML frontmatter: {name}")
        return
    frontmatter, separator, _ = content[4:].partition("\n---\n")
    if not separator:
        errors.append(f"skill frontmatter is not closed: {name}")
        return
    fields = {}
    for line in frontmatter.splitlines():
        key, colon, value = line.partition(":")
        if colon:
            fields[key.strip()] = value.strip()
    if fields.get("name") != expected_name:
        errors.append(f"skill name must match its directory ({expected_name}): {name}")
    if not fields.get("description"):
        errors.append(f"skill description is missing: {name}")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--paths-json", required=True)
    parser.add_argument("--repo", default=".")
    args = parser.parse_args()
    try:
        paths = json.loads(args.paths_json)
        if not isinstance(paths, list) or any(not isinstance(item, str) for item in paths):
            raise ValueError("paths must be a JSON array of strings")
    except (json.JSONDecodeError, ValueError) as exc:
        print(f"Invalid changed-path data: {exc}")
        return 1
    errors = validate(paths, Path(args.repo))
    if errors:
        print("Documentation validators failed:")
        for error in errors:
            print(f"- {error}")
        return 1
    print(f"Validated {len(paths)} documentation path(s).")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
