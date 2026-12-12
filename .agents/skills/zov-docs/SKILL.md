---
name: zov-docs
description: Synchronize ZOV documentation with verified compiler and tooling behavior, including CLI changes, language rules, setup, platforms, examples, and contributor instructions.
---

# ZOV documentation workflow

1. Read the repository's contributor/agent guidance and the existing document structure, navigation, style, and build commands.
2. Verify behavior from implementation, tests, or release-approved specifications. Do not document planned or inferred behavior as current functionality.
3. Update the narrowest relevant pages and examples. Preserve existing Djot/Pandoc and POSIX-shell conventions in `zov-docs`; avoid introducing a new documentation framework.
4. Check links, routes/navigation, code examples, accessibility text, generated references, and version/platform claims affected by the edit.
5. Run the repository's documented build and link/example checks when appropriate. For compiler-facing documentation, compare against the compiler revision and tests it describes.
6. Report what was verified, pages changed, checks and results, and any claims awaiting implementation or maintainer decision.

Do not silently change public contracts, hide unspecified behavior, or add dependencies solely for documentation.
