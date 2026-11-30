#!/usr/bin/env python3
"""Structural check for the EBNF grammar in docs/spec.md.

This is not a parser-equivalence check (that remains formalization work);
it guards the grammar draft against drifting into unparsable or
inconsistent form:

- every nonterminal a production references is defined;
- no defined production is dead (defined but never referenced);
- no production name is defined twice;
- each production is terminated and its brackets balance;
- comment syntax inside the grammar block closes.

Lexical terminals from spec sections 1 and 6 are allowed as references
without being productions; see LEXICAL below.

Usage: python3 tools/check-spec-grammar.py   (from the compiler root)
"""

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

# Bare identifiers in the grammar that stand for lexical tokens rather than
# productions. Kept in sync with the note under the grammar in docs/spec.md.
LEXICAL = {
    "ident",
    "string",
    "int-lit",
    "float-lit",
    "str-lit",
    "char-lit",
    "header-body",
    "segment",
    "binop",
    "any-char",
}

# Identifiers that only appear inside notes, not as grammar references.
NON_GRAMMAR = {"epsilon"}


def load_grammar_block(text):
    blocks = re.findall(r"```\n(.*?)```", text, re.S)
    for block in blocks:
        if re.search(r"^\s*program\s*=", block, re.M):
            return block
    return None


def strip_comments(block):
    out = []
    i = 0
    while i < len(block):
        if block.startswith("/*", i):
            end = block.find("*/", i + 2)
            if end < 0:
                raise ValueError("unterminated /* comment in grammar block")
            i = end + 2
            continue
        out.append(block[i])
        i += 1
    return "".join(out)


def split_productions(block):
    parts = []
    depth = 0
    in_quote = False
    current = []
    for ch in block:
        if in_quote:
            if ch == '"':
                in_quote = False
            current.append(ch)
            continue
        if ch == '"':
            in_quote = True
            current.append(ch)
            continue
        if ch in "([{":
            depth += 1
        elif ch in ")]}":
            depth -= 1
            if depth < 0:
                raise ValueError("unbalanced closing bracket in grammar")
        if ch == ";" and depth == 0:
            parts.append("".join(current))
            current = []
            continue
        current.append(ch)
    else:
        tail = "".join(current).strip()
        if tail:
            raise ValueError("production without terminating ';': %r" % tail[:60])
    if depth != 0:
        raise ValueError("unbalanced brackets in grammar block")
    return parts


def production_name(part):
    match = re.match(r"^\s*([A-Za-z][A-Za-z0-9-]*)\s*=", part)
    if not match:
        raise ValueError("malformed production: %r" % part.strip()[:60])
    return match.group(1)


def references(part):
    body = part.split("=", 1)[1]
    body = re.sub(r'"[^"]*"', " ", body)  # quoted terminals
    body = body.replace("ε", " ")
    return set(re.findall(r"[A-Za-z][A-Za-z0-9-]*", body))


def main():
    spec = ROOT / "docs" / "spec.md"
    if not spec.is_file():
        print("FAIL: %s not found" % spec, file=sys.stderr)
        return 1
    text = spec.read_text(encoding="utf-8")

    errors = []
    block = load_grammar_block(text)
    if block is None:
        print("FAIL: no EBNF grammar block found in %s" % spec, file=sys.stderr)
        return 1

    try:
        parts = split_productions(strip_comments(block))
    except ValueError as error:
        print("FAIL: %s" % error, file=sys.stderr)
        return 1

    if not parts:
        print("FAIL: grammar block has no productions", file=sys.stderr)
        return 1

    defined = []
    per_production = {}
    for part in parts:
        name = production_name(part)
        if name in per_production:
            errors.append("production defined twice: %s" % name)
        per_production[name] = references(part)
        defined.append(name)

    defined_set = set(defined)
    all_refs = set()
    for name, refs in per_production.items():
        for ref in refs:
            all_refs.add(ref)
            if ref in LEXICAL or ref in NON_GRAMMAR or ref == name:
                continue
            if ref not in defined_set:
                errors.append("production %r references undefined %r" % (name, ref))

    for name in defined:
        if name == "program":
            continue  # the start symbol is exported, not referenced
        if name not in all_refs and name not in LEXICAL:
            errors.append("production defined but never referenced: %s" % name)

    if errors:
        for error in errors:
            print("FAIL: %s" % error, file=sys.stderr)
        print(
            "\n%d grammar problem(s) in %s" % (len(errors), spec),
            file=sys.stderr,
        )
        return 1

    print(
        "grammar check passed: %d productions, %d nonterminal references, "
        "no undefined/dead/duplicate rules" % (len(defined), len(all_refs))
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())