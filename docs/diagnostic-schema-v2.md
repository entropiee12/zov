# Tooling diagnostics and semantic queries

`include/analysis.h` is the shared C interface for compiler, formatter,
linter, and language-server integrations. It is GPL-3.0-only, like the
compiler tooling APIs. Semantic queries operate on a successfully parsed and
semantically checked `Program` plus the exact, unchanged source snapshot used
to create it. All offsets are UTF-8 byte offsets; ranges are zero-based and
half-open. Lines and columns are one-based, and columns count bytes.

## Semantic queries

`zov_semantic_query_at` chooses the smallest typed expression containing the
requested byte offset. Identifier expressions report the binding actually
selected by sema's lexical scope lookup, including its declaration range,
symbol kind, and mutability. The result also includes the resolved type and a
type-level ownership class: `copy`, `linear`, or `borrowed`. This class
describes the type's copy/move/borrow category; it is not a claim about
path-sensitive ownership state at that program point. A missing result means
there is no typed expression at that position. Consumers must not infer
semantics for unresolved syntax or compiler-error recovery nodes.

The query and all returned strings borrow storage owned by the AST, source,
or type interner. Keep those alive and unchanged for the query lifetime.

## Checked variable references

Run `zov --check --analysis-v1 file.zov` to write variable references to
stdout after parsing, import resolution, type checking and borrow checking.
For a standalone module without a main function, add `--test` to this
`--check` invocation. No program or test is built or run. The single-file
command accepts the same explicit package mappings and edition as `--check`.
It rejects `--emit-c`, `-o` and embedded NULs. An ordinary `--check` still
writes no report. Compiler diagnostics go to stderr.

The versioned text view is independent of the JSON diagnostic schema.
It uses decimal byte offsets and one space between fields.

```text
ZOV-ANALYSIS 1 <source-length>
V <start> <end> <declaration> <type-class> <mutable> <ownership>
END <record-count>
```

A `V` record identifies an explicit variable reference in the main input
and its resolved binding in that same snapshot. The declaration byte offset marks
the introducing token, such as a parameter name or the `let` keyword.
Compare the declaration offset **and** identifier text when identifying a symbol.
The type class is `bool`, `integer`, `float`, `pointer`, `nullable-pointer`
or `other`. Mutability is 0 or 1. Ownership is 1 for copy, 2 for linear
and 3 for borrowed. These are type properties. They do not establish a
pointer's provenance, null state or lifetime at a particular use.

The writer traverses checked expressions once. It omits unresolved names,
foreign-source spans and synthetic references without matching source
bytes. Generic instances can repeat a range. Consumers should merge
identical facts and decline a judgment if instances disagree. No reference
at a byte means the view provides no binding fact there. Consumers must
check the source length, ranges, version, terminal count and successful
process exit before publishing any finding. A compiler rejection produces
no partial view.

## JSON Lines v2

`zov_diagnostic_write_jsonl_v2` writes one UTF-8 JSON object followed by one
newline. The object has `version: 2`, `kind` (`lint`, `compiler`, or `error`),
stable `id`, `severity` (`error`, `warning`, or `note`), and `message`. Optional
`location` and each `related` item have a `path` and `span`. `span` contains
`start`, `end`, `line`, `column`, `end_line`, and `end_column`. Optional
`suggestions` contain `message`, `applicability` (`advisory` or
`machine-applicable`), `location`, and an optional `replacement`.

```json
{"version":2,"kind":"lint","id":"ZL1001","severity":"warning","message":"unused binding","location":{"path":"src/main.zov","span":{"start":8,"end":9,"line":1,"column":9,"end_line":1,"end_column":10}}}
```

The serializer preserves the caller's diagnostic and related/suggestion
ordering. Producers are responsible for stable IDs, deterministic ordering,
deduplication, validating ranges against their source snapshot, and sorting
related locations and suggestions. A JSONL-v2 consumer must reject unsupported
schema versions rather than silently interpreting another version. Suggestions
are advisory unless explicitly marked machine-applicable; consumers must
never apply advisory suggestions automatically.

## SARIF

`zov_diagnostic_write_sarif` adapts the same records to SARIF 2.1.0. It maps
IDs to rule IDs, severities to SARIF levels, primary and related byte ranges
to physical locations, and machine-applicable replacements to SARIF fixes.
Advisory suggestions are intentionally omitted from SARIF `fixes`; JSONL v2
retains them with their applicability label. The serializer does not reorder
or deduplicate results.

The interface version and diagnostic schema version are independent of the
compiler product version. Changes to JSONL field meaning or shape require a
new schema version; compatible optional additions may remain in v2.
