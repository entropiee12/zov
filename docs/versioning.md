# Product versioning

The product version is defined in [`include/zov_version.h`](../include/zov_version.h).
Update its major, minor, patch, and optional prerelease suffix together when
making a product version change. `ZOV_VERSION_STRING` is derived from those
components; do not add a second manually maintained product version.

The CI version checks parse the header, compare compiler and package-manager
output with it, reject duplicate copies of the current product version in
executable source and configuration, and keep nightly release metadata
version-independent. Stable release tags must match the header, with or
without the conventional `v` prefix.

The shell and PowerShell installer `--version`/`-Version` options select a
release tag to install, including older releases; they are not product version
definitions. ABI versions, package schema versions, dependency revisions,
language editions, and package versions remain independent identifiers.

## Downstream repositories

`entropiee12/zovfmt` and `entropiee12/zovlint` declare minimum supported Zov
compiler versions in their own manifests and installation instructions. Those
are compatibility floors, not copies of the current compiler version; update
them in their own reviewed changes only when their required compiler baseline
changes.

`entropiee12/zov-docs` keeps versioned specifications and release changelogs.
Historical release references stay pinned to their release. Active status and
specification pages should be updated alongside a future compiler release
through the documentation repository's release process.
