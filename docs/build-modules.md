# Compiler build modules

`tools/compiler.mk` combines small module inventories from `tools/modules/`.
The inventories name the existing object files and the headers that trigger
their rebuild. Source files stay at their current paths, and the public
`include/` API paths stay unchanged.

The intended dependency direction is:

| Module | Objects | May depend on |
| --- | --- | --- |
| Frontend | lexer, AST, parser, C imports, module loading, diagnostics, frontend API, syntax protocol | Shared types and diagnostics |
| Semantic | semantic analysis and ownership checks | Frontend types, AST, tokens and diagnostics |
| Analysis API | public analysis queries | AST, tokens and diagnostics |
| Backend | C99 and native lowering/emission | AST, semantic results, shared types and backend interfaces |
| Driver | compiler orchestration | Frontend, semantic, analysis and backend interfaces |
| Package core | manifests, lockfiles, dependency resolution and initialization | Shared types and package interfaces |
| Native package | CLI, Git, download, archive, install and project operations | Package interfaces and compiler public APIs |

The bootstrap links all compiler modules with `src/main-bootstrap.o`; the
regular executable links the same compiler objects with `src/main.o` and the
conditional native package objects. The `zovc` command remains an alias for the
single shipped Zov executable. API tests keep linking their documented source
sets directly.

Module inventories are build ownership boundaries, not new public APIs or
runtime libraries. A future module can add another `tools/modules/*.mk`
inventory and add its objects and headers to the compiler composition, while
preserving the root targets and conditional build inputs.
