# Public API documentation contract

This document defines the source conventions and extraction contract for
generated Zov API documentation. It is an input contract for documentation
tools; it does not define a new language-level comment grammar.

## Modules and visibility

- One source file is one module. A documentation build assigns each source a
  module ID from its path relative to the module root: normalize path
  separators to `/`, remove the `.zov` suffix, then replace `/` with `::`.
- The module-root source file has the explicit module ID supplied by the
  package or documentation configuration; it is not inferred from its
  filename.
- Only `export fn` and `export type` declarations are public. Other functions
  and types are private. `use` and `test` declarations are not public API.
- Type fields and enum variants are included as part of the containing
  exported type's public surface. ENT-21 defines no separate member visibility
  syntax.

## Compiler syntax interface

Documentation extraction consumes `zov syntax --view-v4` and the exact source
snapshot passed to that command. The compiler's syntax view is the sole parser
for declarations; a consumer must not maintain a second declaration parser.
The report must have a successful process exit and end in `END 0` before any
documentation is published. Any diagnostic, truncated output, or nonzero
process exit invalidates the build.

`A` records provide declaration and public-surface byte ranges for top-level
functions and types, both public and private. Documentation generators include
only records with exported flag `1`. Function surfaces end before the `=`
token, so the function body is excluded; type surfaces include the complete
type definition. Ranges are half-open UTF-8 byte offsets. The `D` and `A`
record names are display metadata; use the offsets and source snapshot as the
source of truth.

## Documentation comments

- Only `///` starts an API documentation comment. `/** ... */` is not a
  documentation comment form in this contract.
- A contiguous group of `///` lines attaches to the next declaration when no
  blank line or ordinary comment intervenes. The comments must directly
  precede the declaration; whitespace indentation is allowed.
- To obtain comment text, remove each line's indentation and `///` marker, then
  remove at most one ASCII space after the marker. Preserve remaining text,
  join lines with LF, and normalize CRLF source line endings to LF.
- Ordinary `//` comments and `/* ... */` comments are not documentation.
- The syntax view's doc offsets include the `///` marker but exclude leading
  indentation and the line ending. No attached comment is represented by
  `has_doc=0` and `doc_start=doc_end=0`.

## References and examples

- `{@link module::name}` is the inline reference form. The target is an exact
  module path and declaration name, such as `{@link demo::greet}`. It resolves
  only to an exported top-level function or type in the documentation build.
- Unresolved, ambiguous, malformed, or private targets are reported as
  documentation errors; they do not become links to private declarations.
- Fenced examples use the `zov` code-fence tag. ENT-21 treats their contents
  as documentation text; examples are not compiled or executed by this
  contract.

The fixture at `tests/fixtures/public-api.zov` demonstrates attached comments,
a reference, a fenced example, an exported type, an exported function, a
private function, and UTF-8 text. These conventions are deliberately small;
attributes, alternate comment syntaxes, and member-level visibility are
outside this contract.
