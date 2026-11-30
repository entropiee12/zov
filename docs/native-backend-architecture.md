# Experimental native backend architecture

Tracking: ENT-35 (architecture), ENT-36 (IR), ENT-37 (x86-64 code generation).

## Compiler pipeline

Zov's native backend is implemented in C99. The existing compiler checks types and borrowing before backend dispatch. The native path lowers the checked program into Zov's typed IR, verifies it, selects target instructions, assigns registers and stack slots, encodes machine instructions, writes a relocatable object, and invokes the system C driver to link. QBE and LLVM are outside this architecture.

C99 emission remains the default and stays supported with embedded TinyCC and configurable GCC or Clang. The native path is opt-in through the proposed `--backend=native` flag. An unsupported target, mode, or construct produces a diagnostic and a nonzero exit before linking. Reject combinations with C emission and freestanding mode in the initial implementation.

## First target and supported subset

Start with hosted Linux x86-64, System V ABI, little-endian ELF64 relocatable objects, and non-PIE executables. Let the system C driver provide startup objects and invoke the linker. Zov writes machine bytes and object records directly.

The first executable supports an exported `main` returning `i32`, internal functions with scalar `i32` parameters and returns, local scalar values, integer constants, addition, subtraction, signed comparisons, conditional branches, direct calls, and returns. Limit the first milestone to six integer arguments. The smoke program exercises an internal call and both outcomes of a branch. Reject unsupported forms explicitly, including use of overflow behavior that is still unspecified where it cannot be proven absent. Before widening arithmetic support, specify signed overflow, division edge cases, shifts, conversions, and operand evaluation order against frontend behavior and C99 lowering.

## Layout and ABI

Use target layout queries for size and alignment. For the first subset, `i32` occupies four bytes with four-byte alignment. The target stores integers little-endian. Represent branch conditions as IR booleans without committing to a memory layout for booleans. Defer pointers, slices, tagged unions, aggregates, floating point, variadics, and interoperation with C types until their language representation and target ABI classification are specified.

Use the integer argument register sequence RDI, RSI, RDX, RCX, R8, R9, with the low 32 bits conveying each `i32`. Return the low 32 bits in EAX. Align RSP to 16 bytes before a call. Preserve RBX, RBP, and R12–R15 if used and restore the stack on return. Treat caller-saved registers as clobbered across calls. Start with stack slots and a fixed scratch-register policy. Expand register allocation after proving call correctness. Do not rely on the red zone.

Emit ELF64 ET_REL for EM_X86_64, with executable .text, a symbol table, associated string tables, and a non-executable stack note. Export main and use local symbols for internal functions. Resolve same-section branch and call displacements after layout and check they fit. Add .rela.text and psABI relocation records when introducing references that need linker resolution. A later C FFI milestone will test calls in both directions with separately compiled objects before adding aggregate and variadic ABI support.

Reference: [upstream x86-64 psABI](https://gitlab.com/x86-psABIs/x86-64-ABI/-/tree/master).

## Shared semantics and IR handoff

- Make function signatures, typed values, blocks, branches, calls, and returns explicit. Define operand evaluation order before lowering expressions with side effects.
- Verify that every block has one terminator, branch targets belong to the function, input values are defined and available at use, and calls and returns match their signatures. Reject unsupported operations before target lowering.
- Model scope exits explicitly. The proposed return rule evaluates and saves an operand before running defers in reverse registration order. The local C99 probe exposed reversed ordering on the null `orelse return` path. Keep this discrepancy out of the initial subset and resolve it before expanding cleanup coverage. Coordinate automatic destruction with ENT-49.
- For later indexing support, represent checked access and trap edges explicitly with source spans. Keep raw pointer indexing distinct. Preserve E1001 for indexing and E1002 for slicing. Specify the hosted runtime contract before enabling these operations.

Audit baseline: [d57f654](https://github.com/entropiee12/zov/tree/d57f654a6855a434a8d9191432b66b87912f45a3).

## Implementation and acceptance checklist

- [ ] ENT-36: Implement and document the typed IR and verifier for the first subset. Add fixtures for valid control flow and rejected invalid IR.
- [ ] ENT-37: Lower the checked program through the experimental backend, emit a native object, and link it on Linux x86-64.
- [ ] ENT-37: Run arithmetic, branch, and internal call fixtures through both backends and compare expected exit status. Include cases that take both branch directions and keep a value live across a call.
- [ ] ENT-37: Inspect emitted objects with readelf and objdump. Verify ELF class, architecture, sections, symbol binding, entry symbol, and call displacements.
- [ ] ENT-37: Verify unsupported inputs fail clearly and the default C99 CLI and existing suite remain green.
- [ ] ENT-41: Expand parity and ABI coverage before qualifying the backend or starting the full standard library rewrite.
