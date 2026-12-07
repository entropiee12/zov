#!/usr/bin/env python3
"""Scan configured first-party make, shell and C files for CES portability issues."""

import json
import re

from ces_common import Finding, matches, paths, run, text_at

C_TOKEN = re.compile(
    r'/\*[\s\S]*?\*/|//[^\n]*|"(?:\\[\s\S]|[^"\\])*"|'
    r"'(?:\\[\s\S]|[^'\\])*'"
)
FEATURES = {"_GNU_SOURCE", "_DEFAULT_SOURCE", "_BSD_SOURCE", "_DARWIN_C_SOURCE", "_XOPEN_SOURCE"}
GUARD = re.compile(r"\b(?:_WIN32|__APPLE__|__linux__|__FreeBSD__|__DragonFly__|__NetBSD__|__OpenBSD__)\b")
HOST_HEADERS = {
    "windows.h", "io.h", "process.h", "direct.h", "elf.h", "mach-o/dyld.h",
    "sys/sysctl.h", "linux/limits.h", "sys/epoll.h", "sys/inotify.h"
}
EXTENSIONS = re.compile(r"\b(?:strdupa|asprintf|vasprintf|pipe2|epoll_create1|memfd_create|__asm__|__attribute__)\s*\(")
MAKE_EXTENSION = re.compile(
    r"^(?:ifeq|ifneq|ifdef|ifndef|else|endif|include|-include|export|unexport|define|endef)(?:\s|$)"
    r"|^\.(?:PHONY|WAIT|NOTPARALLEL|if|elif|else|endif|for|endfor|include)(?:\b|:)"
    r"|^[^:#=\s]+\s*(?:[?:+!]|::)="
    r"|^[^:=]*%[^:=]*:|^[^:=]+::[^=]"
    r"|\$\(\s*(?:shell|wildcard|filter(?:-out)?|abspath|realpath|foreach|call|eval|if|subst|patsubst)\s"
)
HEREDOC = re.compile(r"<<(-?)[ \t]*(['\"]?)([A-Za-z_][A-Za-z_0-9]*)\2")
SH_LITERAL = re.compile(r"""'(?:[^']*)'|"(?:\\.|[^"\\])*"|\\.|(?:^|(?<=\s))\#.*""")
SH_EXTENSION = re.compile(r"(?:^|[\s;&|])(?:\[\[|function\s|source\s|declare\s|local\s|mapfile\s|shopt\s)|<<<|[<>]\(")
UTILITY = re.compile(
    r"(?:^|[\s;&|]|\$\()\b(sed|grep|readlink|find|tar|mktemp|sha256sum|shasum|sha256)\s+([^\s;&|)]*)"
)
NONPOSIX_OPTIONS = {
    "sed": re.compile(r"^-(?:i|r)"), "grep": re.compile(r"^-(?:[a-z]*P|-color)"),
    "readlink": re.compile(r".*"), "find": re.compile(r".*"),
    "tar": re.compile(r"^-[A-Za-z]*[zjJ]"), "mktemp": re.compile(r".*"),
    "sha256sum": re.compile(r".*"), "shasum": re.compile(r".*"), "sha256": re.compile(r".*"),
}


def blank(match):
    return re.sub(r"[^\n]", " ", match.group())


def c_findings(path, source, needs_macro):
    uncommented = C_TOKEN.sub(
        lambda match: blank(match) if match.group().startswith("/") else match.group(), source
    )
    code = C_TOKEN.sub(blank, source)
    macro_visible = False
    header_seen = False
    guards = []
    for number, (line, code_line) in enumerate(zip(uncommented.splitlines(), code.splitlines()), 1):
        directive = re.match(r"\s*#\s*(\w+)(?:\s+(.*))?", line)
        if directive:
            kind, argument = directive.group(1), (directive.group(2) or "").strip()
            if kind in {"if", "ifdef", "ifndef"}:
                guards.append((kind, argument))
            elif kind == "elif" and guards:
                guards[-1] = (kind, argument)
            elif kind == "else" and guards:
                guards[-1] = (kind, guards[-1][1])
            elif kind == "endif" and guards:
                guards.pop()
            elif kind == "include":
                if needs_macro and not header_seen and not macro_visible:
                    yield Finding(path, number, "CES-014", "error", "Header precedes the POSIX feature macro.",
                                  "Define _POSIX_C_SOURCE 200809L on the POSIX branch before any include.")
                header_seen = True
                header = re.match(r"<([^>]+)>", argument)
                if header and header.group(1) in HOST_HEADERS and not any(GUARD.search(condition) for _, condition in guards):
                    yield Finding(path, number, "CES-014", "warning", "Platform header has no recognized guard.",
                                  "Guard it by target and document the platform boundary.")
            elif kind in {"define", "undef"}:
                pieces = argument.split()
                if not pieces:
                    continue
                feature = pieces[0]
                if feature == "_POSIX_C_SOURCE":
                    visible = not guards or guards in (
                        [("ifndef", "_WIN32")], [("if", "!defined(_WIN32)")]
                    )
                    valid = (kind == "define" and pieces[1:] == ["200809L"] and
                             not header_seen and not macro_visible and not path.endswith(".h"))
                    if not valid:
                        yield Finding(path, number, "CES-014", "error", "Unexpected POSIX feature declaration.",
                                      "Use one source-level definition, before headers, with value 200809L.")
                    macro_visible = valid and visible
                if feature in FEATURES:
                    yield Finding(path, number, "CES-014", "review", f"Additional feature macro {feature}.",
                                  "Document and review the exact host API that requires it.")
        if EXTENSIONS.search(code_line) and not guards:
            yield Finding(path, number, "CES-014", "warning", "Compiler or libc extension needs review.",
                          "Use a portable API or guard and document the extension.")
    if needs_macro and not header_seen and not macro_visible:
        yield Finding(path, 1, "CES-014", "error", "No POSIX feature macro found.",
                      "Declare the POSIX feature environment before including headers.")


def shell_findings(path, lines):
    heredocs = []
    for number, line in lines:
        if heredocs:
            delimiter, strip_tabs = heredocs[0]
            if (line.lstrip("\t") if strip_tabs else line) == delimiter:
                heredocs.pop(0)
            continue
        code = SH_LITERAL.sub(blank, line)
        if SH_EXTENSION.search(code):
            yield Finding(path, number, "CES-013", "error", "Shell extension outside POSIX sh.",
                          "Use POSIX syntax or declare this script platform-specific.")
        for utility, option in UTILITY.findall(code):
            if re.fullmatch(rf"\s*(?:(?:if|elif)\s+)?command\s+-v\s+{re.escape(utility)}(?:\s+[^;]*)?(?:;\s*then)?\s*", code):
                continue
            if utility == "find" and not re.search(r"\s-(?:maxdepth|mindepth|print0|delete)\b", code):
                continue
            if NONPOSIX_OPTIONS[utility].search(option):
                yield Finding(path, number, "CES-013", "review", f"Review {utility} invocation.",
                              "Use a POSIX alternative or document the host utility requirement.")
        for match in HEREDOC.finditer(line):
            if code[match.start():match.start() + 2] == "<<":
                heredocs.append((match.group(3), bool(match.group(1))))


def make_findings(path, source):
    recipes = []
    continued = False
    for number, line in enumerate(source.splitlines(), 1):
        if continued or line.startswith("\t"):
            recipes.append((number, line.lstrip("\t@+-").replace("$$", "$")))
            continued = line.endswith("\\")
        elif MAKE_EXTENSION.search(line.split("#", 1)[0].strip()):
            yield Finding(path, number, "CES-012", "error", "Make extension outside the 2017 baseline.",
                          "Use an explicit rule, POSIX macro or portable shell helper.")
    yield from shell_findings(path, recipes)


def check(args, config):
    portability = json.loads(
        (args.root / "tools/portability.json").read_text(encoding="utf-8")
    )
    if portability.get("version") != 1:
        raise ValueError("unsupported portability classification version")
    tier2_patterns = [
        pattern for component in portability["components"] if component["tier"] == 2
        for pattern in component["paths"]
    ]
    for path in sorted(paths(args.root, "ls-files") |
                       paths(args.root, "ls-files", "--others", "--exclude-standard")):
        if not matches(path, tier2_patterns):
            continue
        if matches(path, config["vendor"]):
            continue
        source = text_at(args.root, path)
        if path in config["make_files"]:
            yield from make_findings(path, source)
        elif path.endswith((".c", ".h")):
            yield from c_findings(path, source, path.endswith(".c"))
        elif path.endswith(".sh") and not matches(path, config["non_posix_shell"]):
            if re.match(r"^#![^\n]*\bbash\b", source):
                yield Finding(path, 1, "CES-013", "review", "Bash interpreter declared.",
                              "Use sh or document the platform-specific script.")
            yield from shell_findings(path, enumerate(source.splitlines(), 1))


if __name__ == "__main__":
    raise SystemExit(run(__doc__, check))
