# Native IR verifier foundation

This internal IR covers i32 constants, arithmetic and comparisons, direct calls, and explicit block terminators. Block zero is the entry. Value IDs in each block start with function parameters, followed by typed block parameters and then instruction results. Function parameters are available in every block. To carry other values across blocks, each jump or conditional branch edge supplies an ordered list of values available in its source block. The verifier checks both edges of a conditional against their respective destination parameter counts and types. Entry block zero takes no block parameters.

Comparisons produce booleans for branches. Calls take up to six i32 arguments and produce i32. The verifier checks function and block structure, argument counts, value availability and types, and control-flow targets. It does not prove arithmetic safety or validate source-level semantics. Frontend lowering must enforce the subset and its overflow policy before generating these operations.

The checked AST lowering API accepts hosted programs containing local i32
functions. Each body is a return or a terminal if/else. It supports parameter
references, direct calls, i32 comparisons, and integer constants and constant
arithmetic when every intermediate result fits in i32. Calls through an
imported C header are limited to fixed signatures whose parameters and return
type are all C `int` / Zov `i32`.
Other forms produce a diagnostic with the source span. The returned program
has passed the verifier. The x86-64 and AArch64 emitters lay out functions in
IR order, resolve internal calls, and return external-call relocation
requests. Linux writes ELF64 objects, macOS writes 64-bit Mach-O objects, and
Windows x86-64 writes AMD64 COFF objects with the Microsoft x64 ABI. External
C calls use the host C ABI and fixed signatures whose arguments and
return are all `int` / `i32`. See [the verified target matrix](native-backend-targets.md).

Use `zov --backend=native --emit-obj file.zov -o file.o` to write an object.
Omitting `--emit-obj` links an executable through the system C driver selected
by `ZOV_CC`. Object-only builds can omit `main` and expose exported i32
functions to C. C99 emission remains the default; unsupported targets and
constructs produce a diagnostic before linking.

## Native optimization and debug information

Native compilation defaults to `--native-opt=0`. `--native-opt=1` folds
constant i32 additions and subtractions only when the result fits in i32, then
removes unused pure instructions. Calls remain because they may have side
effects. `--release` selects this basic pass unless an explicit native level
was supplied. Arithmetic that could overflow is left unchanged.

Pass `--debug-info` to emit DWARF line tables and function symbols for native
objects and linked executables. The current line table maps each function to
its declaration location; instruction-level stepping and variable locations
are not yet emitted. `--no-debug-info` keeps the direct object writer path.

`python3 bench/native_compile.py ./zov program.zov` compares median C99 `-O3`,
native O0 and native O1 compile times and executable sizes. Run it on the same
host and input before comparing results.
