# Native IR verifier foundation

This internal IR covers i32 constants, arithmetic and comparisons, direct calls, and explicit block terminators. Block zero is the entry. Value IDs in each block start with function parameters, followed by reserved local slots (not values), typed block parameters and then instruction results. Function parameters are available in every block. To carry other values across blocks, each jump or conditional branch edge supplies an ordered list of values available in its source block. The verifier checks both edges of a conditional against their respective destination parameter counts and types. Entry block zero takes no block parameters.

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
constant i32 additions, subtractions and multiplications only when the result fits in i32, then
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

## Storage placement (ENT-53)

Both hosted C99 release generation and native lowering call
`nir_lower_storage` after semantic and borrow checks. An eligible function
has i32 arguments and result, an immutable local array initialized by
i32 constants or parameter copies, and a single return. The proof walks
the entire return expression. It accepts constant in-bounds reads, scalar
values and i32 addition, subtraction and multiplication. A private function
that returns one constant-index slice read can be summarized by its index.
A forwarding function must pass the very same parameter unchanged. Only
direct calls to these readers on a proven local slice are inlined. The
caller checks both slice bounds and the projected index before removing
any checks. A chain can include at most four readers including the leaf.
Longer chains and recursion fail the proof.

No address survives this lowering. The shared IR uses one i32 slot per
element and preserves source locations. At native O0 the slots are retained.
At O1 a single return block can replace slots with values if every read has
a preceding store. The same pass runs for ordinary native mutable locals.
It retains calls and potentially overflowing operations. Joins and reads
without a known definition keep their slots. C99 release generation emits
only verified, fully promoted scalar bodies. Normal C99 builds retain the
original body and serve as the differential reference.

The placement budget is 64 elements (256 bytes of source storage) and 192
IR instructions per function. With six arguments this needs at most 262
four-byte slots before frame rounding in the native scalar implementation.
No extra stack-backed heap buffer is introduced. Over-budget or unproven
cases keep the ordinary lowering path, which can diagnose unsupported
native constructs. Private projection helpers have no native slice ABI.
Exported slice functions, identity observations, mutation, unknown callees,
FFI, resource cleanup and deferred actions are outside the proof.
In particular, allocation failure and allocator hooks are observable even
when the pointer never escapes. Raw allocation, String growth and region
requests keep their original allocation and destruction behavior. No
tracing or reference counting is required.

Run `python3 bench/placement.py ./zovc` and repeat with `--opt 2` on Linux
or macOS. The driver calls a separately compiled function one million
times and checks every result. It counts logical array instances from the
emitted declaration and call count before host compiler optimization.
This is neither a heap call count nor an estimate of resident bytes. Host
optimization may also inline the reader or eliminate the original storage.

On Intel macOS 15.8.3 with Apple Clang 17, seven runs per case gave these
process peak RSS samples (KiB). The default emitted one million logical
arrays and release emitted zero in both comparisons.

| Host flags | Default | Release |
| --- | --- | --- |
| -O0 | 3564, 3544, 3576, 3556, 3528, 3524, 3536 | 3520, 3544, 3540, 3544, 3540, 3552, 3552 |
| -O2 | 3536, 3560, 3532, 3528, 3516, 3548, 3564 | 3528, 3520, 3564, 3576, 3556, 3548, 3548 |

The samples overlap. They do not establish a process RSS improvement.

## Proven array copies (ENT-55)

After checking a range body, the borrow checker records the two declarations
and the checked bounds in one proof shared by both backends. The body must
be a single plain assignment of the form `dst[i] = src[i]`. The operands
must be distinct local i32 arrays initialized by array literals. The
destination must be mutable. The indices must resolve to the same loop
binding. Literal i32 bounds must satisfy
`0 <= start < end <= min(src.count, dst.count, INT32_MAX)`. The last
increment can reach the exclusive end without overflowing. An empty range
at `INT32_MAX` does no work. A range ending there over two elements fails
its bounds check (E1001). The literal `2147483648` fails i32 type checking
before the optimization (E0701).

Hosted C99 release builds introduce restricted pointers in a new block
around just this loop. In that block every access to the modified array
uses the destination pointer, and the source is a different object.
No calls, additional accesses, address escapes or unrelated statements
occur inside the block. A mutable reference alone does not establish this
contract. Generic accesses, including raw pointer indexing, retain their
existing behavior when the proof fails. Outside the loop even a constant
return index keeps its independent check unless separately proven.

Native lowering accepts two array declarations in source then destination
order, the proven loop, and a constant in-bounds destination return. It
uses disjoint slot ranges, unrolls the copy, and verifies the resulting
IR. Initializers must be parameter or literal copies. The combined limit
is 64 elements and 192 instructions. Native O1 can then promote the slots.
Outside that subset the regular native lowering and diagnostics apply.

### Measurements

Compiler and benchmark revision `ac612d1` on Intel macOS 15.8.3, built with
Apple Clang 17. Each sample times five million calls to `copy` across a
separate object boundary and checks each result. Each host compiler builds
the C99 output and driver at `-O2`. Native O0 and O1 use the same driver.
Times below are process CPU microseconds in rotated order.

```sh
make -j4 zovc
python3.13 bench/alias_bounds.py ./zovc --cc clang
python3.13 bench/alias_bounds.py ./zovc --cc gcc-16
```

| Driver | Mode | Median | Samples |
| --- | --- | ---: | --- |
| Apple Clang 17 | C99 debug | 13437 | 13680, 13319, 13562, 9760, 13260, 13934, 13555, 12936 |
| Apple Clang 17 | C99 release | 13357 | 13384, 12886, 13403, 13448, 13643, 13330, 11311, 12849 |
| Apple Clang 17 | Native O0 | 83610.5 | 81032, 62758, 87157, 79635, 83768, 87027, 85107, 83453 |
| Apple Clang 17 | Native O1 | 16598.5 | 14636, 16115, 16744, 16821, 14070, 17207, 16895, 16453 |
| GCC 16.2 | C99 debug | 15708 | 15267, 15805, 16370, 16196, 15354, 16036, 15611, 15375 |
| GCC 16.2 | C99 release | 15518.5 | 15953, 15473, 15867, 15564, 15343, 14991, 15821, 15418 |
| GCC 16.2 | Native O0 | 80321.5 | 81316, 80128, 77855, 78048, 87326, 77241, 80515, 84297 |
| GCC 16.2 | Native O1 | 15686 | 15329, 16598, 13861, 16095, 16496, 15028, 14974, 16043 |

The generated C removes both checks per copied element. C99 timings
overlap. A host optimizer may already eliminate the loop. Native O1
includes slot promotion and constant folding, so its result does not
isolate the benefit of the alias proof. TinyCC at the pinned revision
`e23dabe` ran the debug and release C99 output of `tests/alias_bounds.zov`
and `tests/alias_fallback.zov` with `-run`. The exit values were 42 and 6
respectively, matching Clang and GCC. TinyCC was not timed.
