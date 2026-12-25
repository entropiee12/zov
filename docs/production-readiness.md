# Production readiness

## Current status

Zov is **experimental and not yet recommended for production services**. The current stable release label is not a certification of production readiness. Passing CI shows that the recorded checks passed on their configured environments; it does not prove compiler soundness, memory safety, or suitability for every workload.

## Release gate

A stable release may be described as production-ready only after every applicable item below is complete and the evidence is recorded for the exact release commit.

- [ ] **Language contract:** a versioned specification defines supported syntax, types, ownership and borrow rules, ABI, target behavior, and compatibility policy. (Draft in progress: [`docs/spec.md`](spec.md), spec v0.1 — ABI and normative borrow rules are not yet specified.)
- [ ] **Compiler correctness:** an independent review of the frontend, type/borrow checks, and C99 code generation has resolved soundness findings; known limitations are public.
- [ ] **Regression coverage:** each supported language feature and known bug has a focused regression case; negative tests check diagnostics as well as rejection.
- [ ] **Runtime and library:** safety assumptions, allocation and I/O failures, resource cleanup, platform requirements, and unsupported behavior are documented and reviewed.
- [ ] **Supported platforms:** the support matrix names OS, architecture, C compiler, and minimum version; CI and release artifacts cover each declared target.
- [ ] **Release reproducibility:** a clean tagged checkout builds the same source revision, archives have checksums, and the release notes list changes and known issues.
- [ ] **User migration:** install, upgrade, rollback, package, and editor workflows are documented and exercised from a clean environment.
- [ ] **Security response:** users have a private vulnerability reporting path and a published process for triage, fixes, and advisories.
- [ ] **Operational evidence:** at least one real application has been maintained through a release cycle, with failures, upgrades, and platform behavior recorded.

## Claims we can make now

Until the gate is met, describe Zov as an experimental systems language with a supported ISO C99 default backend and an incomplete experimental native backend. State tested platforms and limitations precisely. Do not claim that ownership checks guarantee memory safety or that review by a human or agent proves correctness.

## Review record

For each release, record the release tag and commit, CI run, supported platform matrix, unresolved defects, specification revision, and gate items that remain open. A release can remain useful and stable while still being explicitly experimental.
