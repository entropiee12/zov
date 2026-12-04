# zovlint 0.1

zovlint is a read-only source linter written in Zov. It reports local style
issues without resolving imports, type checking, or applying fixes.

## Install

From the compiler repository root, using Zov 0.10.0 or newer:

```sh
zov pkg install ./tools/zovlint
zovlint --json lib/std/*.zov
```

Add the install prefix's `bin` to your PATH. Use `--prefix DIR` on the
package install command to choose a different prefix.

## Rules

| ID | Rule |
| --- | --- |
| ZL001 | Report the first tab in each line's indentation. |
| ZL002 | Report spaces and tabs at the end of a line, before LF or CRLF. |
| ZL003 | Report a missing final newline in a nonempty file. |
| ZL004 | Report an opening parenthesis directly adjacent to `if`, `while`, `for`, or `match`. Comments, quoted literals, and angle-bracket C imports are skipped. |

The first three rules inspect physical lines, including comments. The
fourth scans token boundaries and does not validate program syntax.

## Configuration and output

Pass one or more explicit files. Use `--` before filenames that start with
a dash. All rules default to `warning`. An optional `--config PATH` file
accepts one severity assignment per line, blank lines, and full-line comments
starting with `#`. Unknown rules, duplicate entries, and invalid values
are configuration errors.

```text
ZL001 = error
ZL003 = off
```

By default, diagnostics are human-readable on stdout. With `--json`, stdout
contains one JSON object per diagnostic. Each includes `version` (currently 1),
`path`, `id`, `severity`, `message`, one-based byte `line` and `column`,
and a half-open, zero-based byte range `start` and `end`. Missing whitespace
uses a zero-width range. Configuration, usage, and I/O errors go to stderr.

Exit 0 means no error-level findings, 1 means at least one error-level finding,
and 2 means a usage, config, or file error. When processing multiple files,
a file error takes precedence over findings. zovlint never modifies inputs.

## Verification

From this directory, run `zov build`, then
`python3 tests/smoke.py target/zovlint` (use `target/zovlint.exe` on Windows).
