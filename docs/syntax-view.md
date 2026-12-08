# Compiler syntax view v1

`zov syntax --view-v1` reads one UTF-8 Zov source buffer from stdin.
Pass `--input PATH` to read it from a file and `--output PATH` to write the
report to a file. These options can be combined; omitted paths keep stdin and
stdout behavior.
It tokenizes and parses the buffer with the compiler's normal frontend.
The command does not resolve imports, type-check, borrow-check, or generate
code. The linter runs it in a child process so compiler memory is reclaimed
for each input.

The first stdout line is always `ZOV-SYNTAX 1`. Fields are separated by a single
ASCII space. All offsets are zero-based source bytes, with half-open token
spans. The current parser caps inputs at 4 MiB, 250,000 tokens, and 128 nesting
levels.

| Record | Fields |
| --- | --- |
| `T` | Token start and end byte offsets, in source order. Trivia is the original source between tokens. |
| `S` | Owning block's opening brace, first token start and end, and a direct return flag (0 or 1). |
| `B` | Opening brace, closing brace, and statement count for an if, else, or loop body. |
| `I` | Then opening and closing braces, else keyword, and else opening and closing braces for two braced branches. |
| `E` | Primary span start and end, compiler code (or `LIMIT`), and lowercase hex-encoded diagnostic message. Terminal. |
| `OK` | Parse completed. Terminal. |

Brace and keyword positions refer to their first byte. Syntax records are
provisional until the `OK` record. A consumer must discard them on `E`, on
an incomplete or incompatible report, or when the compiler process fails.
Syntax errors and analysis limits produce structured reports with exit 0.
A nonzero exit means the report could not be produced reliably.

## Version 2 declaration traversal

`zov syntax --view-v2` retains every version 1 record and adds a `D` record
after each successfully parsed top-level declaration. It accepts the same
`--input` and `--output` options:

| Record | Fields |
| --- | --- |
| `D` | Declaration kind (`use`, `type`, `fn`, or `test`), exported flag (`0` or `1`), declaration start and end byte offsets, and the lowercase hex-encoded UTF-8 declaration name. |

The declaration span is half-open and includes an optional leading `export`
and optional trailing semicolon. Method names use their source spelling rather
than the compiler's internal receiver-qualified name. Import declarations use
their source module/header path; test declarations use their description.
Consumers should rely on the kind, visibility, offsets, and source slice; names
are display metadata. As with version 1, all records before `OK` are
provisional and must be discarded if an `E` record or incomplete report is
received.

## Version 3 declaration recovery

`zov syntax --view-v3` retains the version 2 records and changes parser-error
handling. It reports syntax errors in separate `E` records and continues at a
later line-start declaration keyword (`use`, `type`, `fn`, `test`, or
`export`) when it can. This allows a tooling client to show more than the
first parser error in a file, including when a malformed declaration has an
unclosed block. Lexical errors and analysis limits stop further parsing after
their diagnostic.

Version 3 uses `END <error-count>` as its terminal record. Each `E` record has
the same fields as versions 1 and 2. `END 0` means parsing completed without
diagnostics. A positive count means the report is structurally complete and
contains that many diagnostics; syntax records from the file remain
provisional and must be discarded by consumers that require a wholly valid
syntax tree. Version 1 and 2 keep their original terminal-record behavior.
