# Experimental native backend architecture

Tracking: ENT-35 (architecture), ENT-36 (IR), ENT-37 (x86-64 code generation), ENT-38 (ELF objects and C relocations), ENT-39 (AArch64 and Mach-O), ENT-42 (Windows x64 ABI and PE/COFF).

## Compiler pipeline

Zov's native backend is implemented in C99. The existing compiler checks types and borrowing before backend dispatch. The native path lowers the checked program into Zov's typed IR, verifies it, selects target instructions, assigns registers and stack slots, encodes machine instructions, writes a relocatable object, and invokes the system C driver to link. QBE and LLVM are outside this architecture.

C99 emission remains the default and stays supported with embedded TinyCC and configurable GCC or Clang. The native path is opt-in through the `--backend=native` flag. An unsupported target, mode, or construct produces a diagnostic and a nonzero exit before linking. The current implementation rejects native combinations with C emission, test mode, frontend-only checks, and freestanding mode.

## First target and supported subset

The target matrix covers hosted Linux x86-64 and AArch64 with ELF64, macOS
x86-64 and ARM64 with Mach-O 64-bit objects, and Windows x86-64 with AMD64
COFF objects and PE executables. Let the system C driver provide startup
objects and invoke the linker. Zov writes machine bytes and object records
directly. The verified target details live in
[native-backend-targets.md](native-backend-targets.md).

The hosted scalar subset supports functions with up to six `i32` parameters and an `i32` return, parameter references, integer constants, signed addition, subtraction, and multiplication, `i32` locals with simple assignment, signed `<` and `==` comparisons, conditional branches and joins, direct calls, and fixed C calls with `i32` parameters and returns. Direct calls to Zov module functions are limited to the same fixed `i32` signature and currently emitted only when the function body is in the supported subset. Differential arithmetic fixtures keep every intermediate result in range; signed overflow is not qualified because native instructions wrap while C99 signed overflow is undefined. Compound assignment, loops, and general expression statements remain unsupported. The smoke and qualification programs exercise both branch outcomes and values live across calls. Reject unsupported forms explicitly. Before adding division, shifts, or conversions, specify their edge cases and operand evaluation order against frontend behavior and C99 lowering.

## Layout and ABI

Use target layout queries for size and alignment. For the first subset, `i32` occupies four bytes with four-byte alignment. The target stores integers little-endian. Represent branch conditions as IR booleans without committing to a memory layout for booleans. Defer pointers, slices, tagged unions, aggregates, floating point, variadics, and interoperation with C types until their language representation and target ABI classification are specified.

For x86-64 System V, use the integer argument sequence RDI, RSI, RDX, RCX,
R8, R9, with the low 32 bits conveying each `i32`; return in EAX. For
Windows x64, use RCX, RDX, R8, and R9, then 8-byte stack slots; reserve the
32-byte home area at every call and keep RSP 16-byte aligned. The first four
arguments are passed in registers and the remaining two in stack slots in the
currently supported subset. The callee reads stack parameters above the saved
frame pointer. Return values use EAX. For
AArch64, use W0–W5 for integer arguments and W0 for the return. Keep the stack
16-byte aligned at calls and preserve the frame/link registers. Treat
caller-saved registers as clobbered. Start with stack slots and a fixed
scratch-register policy. Expand register allocation after proving call
correctness.

Emit ELF64 ET_REL on Linux, Mach-O 64-bit MH_OBJECT on macOS, and AMD64 COFF
objects for Windows. COFF uses one executable `.text` section, local/global
function symbols, and `IMAGE_REL_AMD64_REL32` relocations for imported calls.
Export `main` and
use local symbols for internal functions. Resolve same-section branch and
call displacements after layout and check ranges. Add format-specific call
relocations for imported C functions. A later C FFI milestone will expand
coverage before aggregate and variadic ABI support.

Reference: [upstream x86-64 psABI](https://gitlab.com/x86-psABIs/x86-64-ABI/-/tree/master).

## Shared semantics and IR handoff

- Make function signatures, typed values, blocks, branches, calls, and returns explicit. Define operand evaluation order before lowering expressions with side effects.
- Verify that every block has one terminator, branch targets belong to the function, input values are defined and available at use, and calls and returns match their signatures. Reject unsupported operations before target lowering.
- Model scope exits explicitly. The proposed return rule evaluates and saves an operand before running defers in reverse registration order. The local C99 probe exposed reversed ordering on the null `orelse return` path. Keep this discrepancy out of the initial subset and resolve it before expanding cleanup coverage. Coordinate automatic destruction with ENT-49.
- For later indexing support, represent checked access and trap edges explicitly with source spans. Keep raw pointer indexing distinct. Preserve E1001 for indexing and E1002 for slicing. Specify the hosted runtime contract before enabling these operations.

Audit baseline: [d57f654](https://github.com/entropiee12/zov/tree/d57f654a6855a434a8d9191432b66b87912f45a3).

## Implementation and acceptance checklist

- [x] ENT-36: Implement and document the typed IR and verifier for the first subset. Add fixtures for valid control flow and rejected invalid IR.
- [x] ENT-37: Lower the checked program through the experimental backend, emit a native object, and link it on Linux x86-64.
- [x] ENT-37: Run arithmetic, branch, and internal call fixtures through both backends and compare expected exit status. Include cases that take both branch directions and keep a value live across a call.
- [x] ENT-37: Inspect emitted objects with readelf and objdump. Verify ELF class, architecture, sections, symbol binding, entry symbol, and call displacements.
- [x] ENT-37: Verify unsupported inputs fail clearly and the default C99 CLI and existing suite remain green.
- [x] ENT-39: Validate AArch64 ELF and Intel/Apple Silicon Mach-O emission, linking, C ABI calls, and object-only exported functions on native runners; keep the published target matrix current.
- [x] ENT-40: Add safe native IR optimization passes, DWARF function-line information, benchmark harness, and correctness regression coverage.
- [x] ENT-41: Expand parity and ABI coverage before qualifying the backend or starting the full standard library rewrite. Current qualification evidence and gaps are in [native-backend-qualification.md](native-backend-qualification.md).
