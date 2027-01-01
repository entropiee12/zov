# SPDX-License-Identifier: GPL-3.0-only
"""Render a stable GitHub release from a complete comparison against the last stable tag."""

import argparse
import html
import json
import re
import subprocess


def run(*args):
    return subprocess.check_output(args, text=True).strip()


def inventory(repo, base, head):
    expected = set(run("git", "rev-list", f"{base}..{head}").splitlines())
    data = run("gh", "api", "--paginate",
               f"repos/{repo}/compare/{base}...{head}?per_page=100",
               "--jq", ".commits[] | [.sha, .author.login, .commit.message] | @json")
    rows = [json.loads(line) for line in data.splitlines()]
    if not expected or len(rows) != len(expected) or {row[0] for row in rows} != expected:
        raise ValueError("Incomplete release comparison")
    return rows


def render(repo, version, rows):
    slug = version.replace(".", "-")
    lines = [f"[Full changelog](https://zov-lang.pages.dev/releases/versions/{slug}/)",
             "", "<details>", f"<summary>Commits ({len(rows)})</summary>", ""]
    authors = set()
    width = 8
    while len({row[0][:width] for row in rows}) != len(rows):
        width += 1
    for sha, login, message in rows:
        short = sha[:width]
        subject = html.escape(message.splitlines()[0], quote=False)
        subject = re.sub(r"([\\`*\[\]])", r"\\\1", subject)
        lines.append(f"- [`{short}`](https://github.com/{repo}/commit/{short}) {subject}")
        if login and not login.endswith("[bot]"):
            authors.add(login)
    lines.extend(["", "</details>", "", "## Thanks To", ""])
    lines.extend(f"- [@{name}](https://github.com/{name})" for name in sorted(authors))
    body = "\n".join(lines) + "\n"
    if len(body.encode()) > 65536:
        raise ValueError("Release description too large. Review the commit inventory before publishing.")
    return body


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("repo")
    parser.add_argument("tag")
    args = parser.parse_args()
    version = args.tag.lstrip("v")
    tags = run("git", "tag", "--list", "v*", "--sort=-version:refname").splitlines()
    previous = next(tag for tag in tags[tags.index(args.tag) + 1:]
                    if re.fullmatch(r"v\d+\.\d+\.\d+", tag))
    head = run("git", "rev-parse", "HEAD")
    print(render(args.repo, version, inventory(args.repo, previous, head)), end="")
