# CES checker scope

Run `python3 tools/ces_check.py --base origin/master` for change-based review
and `python3 tools/posix_check.py` for the checkout inventory. Use `--json`
for deterministic structured output. Exit 0 means there are no findings that
need follow-up. Exit 1 reports findings. Exit 2 indicates an input or tool error.
Run the fixtures with `python3 tools/test_ces_checks.py`.

The versioned configuration is in `tools/ces-rules.json`. Vendor paths are
excluded from first-party syntax and licensing checks. Changes to vendored
dependencies still require review. POSIX C checks apply the feature-macro
requirement to the host translation units in the inventory. The list is
explicit so freestanding, generated and ISO-only code can keep its own
feature environment. Review the set when introducing a host API. To record
an approved exception, provide one exact source line, path, rule ID, rationale,
maintainer approval reference and review condition. The checker suppresses only
that rule at that line; moving the code requires reviewing or removing the entry.
The exception schema is versioned in `tools/ces-rules.json`.

The scanners flag recognizable syntax, explicit platform headers and common
utility extensions. They do not evaluate macro-expanded includes, all C
preprocessor branches, shell substitutions inside quoted expressions, dynamically
built commands, included downstream files, or complete make expansions. Guard
detection is lexical and cannot prove the direction or correctness of a
platform branch. ShellCheck and real builds provide complementary checks.
The review checker identifies sensitive paths and metadata. Maintainers
decide whether an approval applies and whether the change meets the CES.

The checks start in report-only mode. File their findings as migration work.
Enforcement requires a reviewed baseline and passing fixtures. No checker
rewrites source files.
