# The Zov language specification

**Spec revision:** v0.1 draft (edition 2026)
**Describes:** compiler 0.9.0

## 0. Status and authority

This document is a **draft**, not a completed standard. It records the language
behavior that the 0.9.0 compiler implements today, with references to the
regression tests that pin each rule. Until this document reaches 1.0, the
compiler and its tests remain the source of truth; where this draft and the
compiler disagree, the compiler wins and the draft must be fixed.

A normative "may/must" reading applies only to sections marked stable. The
[Formalization status](#16-formalization-status) section lists what is not yet
specified. See `docs/production-readiness.md` for how this specification
relates to the production-ready release gate.

## 1. Lexical structure

- Source files are UTF-8 text with the `.zov` extension.
- Line comments run from `//` to the end of the line. Non-nested block comments
  use `/* ... */`. The `///` documentation convention is described in
  [the public API documentation contract](public-api-docs.md).
- Identifiers match `[A-Za-z_][A-Za-z0-9_]*`. Keywords are reserved and cannot
  be identifiers:
  `fn let mut type struct enum match case if else for while return break
  continue defer use as export nullable null true false resource in test
  orelse void i8 i16 i32 i64 isize u8 u16 u32 u64 usize f32 f64 bool char str`.
- Integer literals are decimal or `0x`/`0X` hexadecimal, optionally suffixed
  with a type: `u8 u16 u32 u64 usize i8 i16 i32 i64 isize` (`0x4000u32`,
  `105u8`). Unsuffixed integer literals are range-checked against the
  context's type and default to `i32` (see §15).
- Float literals are decimal with a fractional part or exponent, optionally
  suffixed `f32` or `f64` (`9.0f64`). Unsuffixed float literals default to
  `f64`.
- Numeric literals accept `_` digit separators (`1_000_000`,
  `tests/19_std_math_and_separators.zov`).
- String literals are double-quoted, support escape sequences, and support
  `{expr}` interpolation when passed to `io::print`/`io::println`
  (`"sum={a + b}"`).
- Character literals are single-quoted (`'a'`) with escape sequences.
- Statements, `match` arms, and declarations end with `;`.

## 2. Modules and visibility

- One source file is one module.
- `use std::io;` imports a module's namespace; `use std::str as strlib;`
  imports it under an alias. Imported names are reached with `::`
  (`io::println`, `Color::Red`).
- `use <stdio.h> as c;` imports C headers as a namespaced FFI module; the
  header's declarations become `c::`-qualified calls.
- Imported C calls are checked for arity and compatible types, but pointer
  lifetime, retention, aliasing, and ownership remain the caller's
  responsibility (see the ownership boundary contract in §7).
- Only `export`-qualified declarations are visible to importers
  (`export fn`, `export type`).

## 3. Types

| Category | Forms |
| --- | --- |
| Boolean | `bool` with `true`/`false` |
| Signed integers | `i8 i16 i32 i64 isize` |
| Unsigned integers | `u8 u16 u32 u64 usize` |
| Floats | `f32 f64` |
| Text | `str` (borrowed view), `String` (owned) |
| Nothing | `void` |
| Fixed array | `[N]T` (`[4]i32`) |
| Slice | `[]T` (`[]u8`), with `..` range indexing |
| Pointer | `*T`, and `nullable *T` which may hold `null` |
| Struct | `struct { field: T, ... }` |
| Enum | `enum { A, B, C = 10 }` |
| Tagged union | `A \| B` (`usize \| NotFound`), matched by tag |
| Generic | `[T]` parameters on `fn` and containers (`Vec[T]`, `Map[K,V]`) |
| Resource | `resource struct { ... }` — linear, owns its fields |

`export type Name = ...;` binds a type alias at module scope. Type aliases,
structs, and enums are declared with `export type Color = enum { ... };`
style syntax and may be used before their declaration point in the file
(`tests/37_type_order.zov`).

## 4. Declarations

```
export fn name[T](a: T, b: &U, c: &mut V) Ret = { ... };
fn helper(x: i32) void = { ... };
export type Pair = struct { a: i32, b: str };
test "descriptive name" { assert(...); };
```

- `export fn main() i32` is the hosted entry point; its return value is the
  process exit status. `export fn kmain() void` is the freestanding entry
  point.
- `&T` parameters borrow (shared, copied); `&mut T` parameters borrow
  exclusively (linear). By-value parameters take ownership.
- `test "name" { ... }` blocks run under `zov --test` with `assert`.

## 5. Statements

- `let x: T = expr;` and `let mut x: T = expr;` (type may be inferred).
- Assignment and compound assignment: `= += -= *= /= %= &= |= ^= <<= >>=`.
- `if (cond) { ... } else if (cond) { ... } else { ... }`.
- `while (cond) { ... }`.
- `for (let x in 0..n)` iterates a half-open range; `for (let x in slice)`
  iterates elements; `for (let x in expr, i in 0..n)` forms are not
  supported — index manually.
- `match (expr) { case pattern => stmt..., }` with patterns: literal,
  `Enum::Variant`, union variant binding `case let i: usize`, struct-ish
  `case NotFound`, and wildcard `_`. Matches over unions must be exhaustive
  (`tests/neg/02_nonexhaustive_union.zov`).
- `return expr;` (or bare `return;` for `void`).
- `break` and `continue` apply to the innermost loop.
- `defer stmt;` registers cleanup that runs when the block exits, in LIFO
  order, including on early return (`tests/02_defer.zov`).

## 6. Expressions

- Calls `f(a, b)`, method calls `value.method(args)`, field access `v.field`.
- Indexing `a[i]` is bounds-checked and panics on out-of-range; slicing
  `a[start..end]`, `a[start..]`, `a[..end]`, `a[..]` is range-checked.
- Unary: `-x`, `!b`, `~i`, `&place`, `*ptr` (deref via `(*p!).field` for
  nullable pointers).
- Binary, by decreasing precedence: `* / %`, `+ -`, `<< >>`, `&`, `^`, `|`,
  `== != < <= > >=`, `&&`, `||`, then assignment forms (formalized with
  associativity in the §14 grammar).
- Integer `/` and `%` trap on a zero divisor instead of invoking C undefined
  behavior (`E1003`).
- `expr as Type` performs a checked-downcast-style conversion where the
  compiler tracks the pointee (`(&n) as *List`).
- Postfix `?` propagates an error union to the caller; postfix `!` unwraps a
  nullable and panics on `null` (`E1004`).
- `a orelse b` evaluates `b` only when `a` holds no value; short-circuit
  operands may not contain `?`/`orelse` that require hoisting
  (`E0901`).
- `null` is the empty value of `nullable *T` and union `NotFound`-style
  variants.

## 7. Ownership and borrows (normative rules)

The prose reference lives in [`docs/ownership.md`](ownership.md); this section
states the rules as the specification version pins them. Every rule carries
the diagnostic that enforces it and the negative test that pins it. Rule
prefixes: OWN = ownership/borrow checking.

**Value classes.**

- **OWN-01 — move classes.** `String`, `Vec[T]`, `Map[K,V]`, `Arena`,
  `resource struct`, any struct containing a linear field, and any tagged
  union with a linear member move on binding (`let b = a`), on pass-by-value,
  and on return. Use of the moved-from place afterwards is rejected
  (`E0503`; `tests/neg/06, 25, 52, 68, 72, 73`).
- **OWN-02 — copy classes.** Scalars, `bool`, `char`, enums, raw pointers,
  `&T`, `str`, and slices of copyable data copy. `&mut T` is linear: copying
  a `&mut T` binding is rejected (`E0503`; `tests/neg/31`).
- **OWN-03 — partial moves.** A direct field of a resource container may be
  moved or freed individually; the container then may not be moved or dropped
  as a whole (`E0510`; `tests/neg/51, 77, 115-117`) while disjoint fields stay
  readable or borrowed individually. A whole-owner borrow after any partial
  move/free is rejected, and borrowing a moved/freed field is rejected
  (`tests/neg/118-119`). Moving deeper than one field, or out of a
  non-resource struct, is rejected (`E0511`; `tests/neg/34`).
- **OWN-04 — branch and loop state.** When one surviving branch moves or
  frees a value and another leaves it live, a later assignment to it is
  rejected (`E0517`; `tests/neg/76`); a later read after a path-dependent
  move is rejected (`E0503`; `tests/neg/07, 16, 52`). An outer value consumed
  on a loop back edge must be reinitialized (`E0513`; `tests/neg/110-112,
  114`); break-exit states are merged with the zero-iteration path so later
  use of a conditionally freed value is rejected (`tests/neg/113`).

**Borrows.**

- **OWN-05 — borrows may not outlive their source.** Freeing, dropping, or
  otherwise ending the source's lifetime while a view or `getref`/`findref`
  borrow is live is rejected (`E0502`; `tests/neg/21, 26-29, 36, 46-50, 54,
  55, 56, 80, 81, 84, 90, 109`). Nested calls preserve the source borrow
  from `getref` results (`tests/neg/108-109`).
- **OWN-06 — mutation through a shared view is rejected** (`E0508`;
  `tests/neg/10, 19, 66, 67, 122`). A write through a mutable slice binding
  checks overlapping borrows of the slice's tracked backing owner; a mutable
  slice-element reborrow also rejects an overlapping shared backing loan
  (`E0506`; `tests/neg/131`).
- **OWN-07 — aliasing.** Passing one place as two arguments in a way that
  would alias (`E0514`; `tests/neg/09`), reborrowing through a conflicting
  path (`E0505`; `tests/neg/30, 32, 98-99`), returning a mutable reference
  passed through an existing `&mut` binding while leaving the source usable
  (`tests/neg/103`), passing the same `&mut` binding twice or combining it
  with an explicit reborrow in one call (`E0514`; `tests/neg/105-107`),
  appending to a container while a slice borrow is live
  (`E0506`; `tests/neg/22`), and appending through an immutable binding
  (`E0516`; `tests/neg/14`) are rejected.
- **OWN-08 — references may not escape.** Returning a reference (or a view
  produced by one) to local storage is rejected (`E0512`; `tests/neg/11, 33,
  35, 49, 100`). This includes directly returning a reference to a function
  parameter's own binding (`tests/neg/101-102`). Returning through a
  reference/view parameter may refer to its caller-owned pointee or backing
  storage; the caller tracks that
  provenance and rejects conflicting use while the returned borrow is live
  (`tests/neg/98-99, 103-104`; valid field reborrow:
  `tests/66_return_field_reborrow.zov`).
  A slice, subslice or element reference borrowed from a region keeps the
  backing owner live. The same rule applies to temporary slices in calls
  and iteration. A view cannot outlive a nested local or a consumed owner.
  Finish the borrow before allocation, reset, move or release
  (`tests/neg/140-161`, [region contract](ownership.md#byte-regions-and-raw-arenas)).

**Drops, frees, and container element access.**

- **OWN-09 — double release is rejected** (`E0509`; `tests/neg/39, 48, 70,
  74`); use after free is rejected (`E0504`; `tests/neg/40, 69`); dropping a
  moved value is rejected (`E0503`; `tests/neg/68, 72, 73`).
- **OWN-10 — `mem::drop` requires a place.** Temporaries and places reached
  through a reference are rejected (`E0605`; `tests/neg/71, 75`). Dropping an
  owned place consumes it; subsequent use or a second drop is rejected
  (`tests/neg/120-121`).
- **OWN-11 — container elements are not tracked individually.** Moving,
  dropping, or freeing an element through an index, and by-value iteration
  over owned elements, are rejected (`E0518`; `tests/neg/87-89, 92, 93`).
  Drop the whole container, or use the transfer APIs (`pop`, `remove`,
  `replace`, `take`), or borrow with `getref`/`findref`.
- **OWN-12 — shallow reads of owned elements are rejected.** `Vec.get` /
  `Map.get` on an element type that owns resources is rejected (`E0611`;
  `tests/neg/78, 79`).
- **OWN-13 — destructive assignment.** Assigning to an initialized owned
  place (local, struct field, fixed-array element, or the active union
  payload) releases the old value before storing the new one; assigning to a
  definitely-uninitialized place reinitializes it without a release.
- **OWN-14 — deferred cleanups conflict with manual release.** Freeing a
  place that a deferred cleanup already frees is rejected (`E0515`;
  `tests/neg/96_defer_free_conflict.zov`).

**Invariants that are *not* checked** (documented limits, not rules the
checker enforces):

- The checker does not track individual container elements, arbitrary
  raw-pointer provenance, or reallocation. Ordinary array/slice references
  are checked at owner granularity rather than by element index. Raw-pointer
  dereferences and any references or slices derived from raw pointers are outside the
  ownership guarantees. Zov has no `unsafe`-block gate for these operations,
  so this is a programmer contract, not a compiler-enforced restriction.
- C FFI calls that accept or return pointers are outside ownership and
  lifetime checking; callers must uphold the C API's validity, retention,
  mutability, and ownership requirements.
- There are no destructor traits and no scope-exit cleanup; `defer` only
  delays a call the program wrote.
- No concurrency or thread-safety rules are enforced. In particular, Zov
  references and mutable references are not proven safe across threads or
  callbacks that execute concurrently; callers must synchronize shared state
  when using thread APIs through C FFI.

## 8. Representation and ABI

Zov values lower to C99 types deterministically. This section records the
mapping the 0.9.0 backend emits; it is the first draft of the ABI contract
the production-readiness gate requires.

| Zov type | C99 representation | Notes |
| --- | --- | --- |
| `i8 i16 i32 i64` | `int8_t` … `int64_t` | two's complement, no padding |
| `u8 u16 u32 u64` | `uint8_t` … `uint64_t` | unsigned wraparound is defined |
| `isize` / `usize` | `intptr_t` / `uintptr_t` | pointer-width |
| `f32` / `f64` | `float` / `double` | IEEE binary per platform |
| `bool` | `bool` (`<stdbool.h>`) | `true`/`false` |
| `char` | `uint32_t` | a code point, not a byte |
| `str` | `struct { const uint8_t *data; size_t len; }` | borrowed view |
| `String` | `struct { uint8_t *zv_data; uintptr_t zv_len, zv_cap; }` | owned buffer |
| slices `[]T` | `struct { T *data; size_t len; }` | registered typedef |
| arrays `[N]T` | C array `T [N]` | element count is static |
| `*T`, `&T`, `&mut T` | `T *` | nullability tracked by the type |
| `enum` | C `typedef enum` with explicit variant values | `Red, Green, Blue = 10` → 0, 1, 10; later variants continue |
| tagged union | `struct { uint32_t tag; union { ...; } u; }` | tag is the member index, payload in `u` |
| `struct`, `resource struct` | C `struct` in declaration order | fields not reordered |

Program entry points lower to `int32_t main(int argc, char **argv)` (hosted)
and the kernel hook `kmain` (freestanding). Generated types and functions
carry the `zov_` prefix; imported C declarations are emitted verbatim.

Stability rules for this ABI:

- Width and signedness of every scalar type are fixed by the table above.
- Struct field order, enum variant values, and union tag numbering are
  observable and must not change without a spec revision bump.
- Struct **layout is byte-exact in practice across the supported
  toolchains**: fields are emitted in declaration order with no
  reordering, and GCC and LLVM Clang agree on size, alignment, and field
  offsets for the same emitted C (verified with a mixed-width struct:
  `sizeof` 24, alignment 8, offsets 0/4/8/16 on both; a nested struct:
  `sizeof` 32, alignment 8). The guarantee is a property of emitting
  standard C structs plus mainstream ABI conformance (System V x86-64,
  AAPCS64), **not** of compiler-independent padding computation; a future
  backend that reorders fields would violate this section.

## 9. Evaluation order

Operand evaluation is left-to-right and observable, pinning the behavior
tested by `tests/23_eval_order.zov` and `tests/15_capstone_interpreter.zov`:

- Binary operands evaluate left-to-right; when the right operand needs a
  statement-level prelude, the left operand's side effects land first.
- `&&` and `||` short-circuit: the right operand is evaluated only when the
  left one does not decide the result. An operand needing hoisted code
  (e.g. containing `?`) inside a short-circuit operand is rejected
  (`E0901`).
- Call arguments, including method receivers, evaluate left-to-right.
- `a orelse b` evaluates `b` only when `a` holds no value.
- `assert`, division-by-zero, and bounds checks evaluate their operand,
  then trap at the recorded source location — never reordered across the
  operand.
- `defer` statements run in LIFO order at block exit, after the current
  statement completes, including on early `return`.

## 10. Program model

- Hosted programs link the C runtime, take `argc`/`argv` implicitly, and
  return `i32` from `main`.
- Freestanding programs (`zov --freestanding`) target a kernel entry point
  `kmain()`, may not allocate or touch hosted headers, and rely on the
  kernel-provided primitives documented in `runtime/README.md`
  (currently `memcmp`; `zov_panic` is the platform hook).
- Panics print `error[Ecode]` with source location and exit 101.
- **Concurrency: none.** Zov 0.9.0 has no threads, no atomics, no locks,
  and no async; a program is single-threaded. `std::proc::run` starts an
  external OS process and returns its exit code — process spawning, not
  in-language concurrency. A concurrency design is not part of this
  revision.

## 11. Diagnostics

- Errors are `E0xxx`, warnings `W0xxx`; `zov explain E0601` prints details and
  `zov diagnostics` lists every code.
- `zov --check` runs the frontend only and exits 0/1 by diagnostic status.

## 12. Editions and compatibility

- The current edition is `2026`; `zov --edition 1999` is rejected with
  `E0903`.
- Manifests may pin a minimum compiler with the `zovc` field (`zov.toml`);
  older compilers refuse the project.
- Until spec 1.0, any syntax, semantics, or diagnostic change may occur in a
  minor release. Removals of accepted syntax are announced in release notes
  and shipped with a compiler-version bump of the affected tests.

## 13. References

- Ownership rules: [`docs/ownership.md`](ownership.md)
- Standard library modules: [`docs/stdlib.md`](stdlib.md)
- Package model: [`docs/packages.md`](packages.md)
- Syntax tooling protocol: [`docs/syntax-view.md`](syntax-view.md)
- Regression corpus: `tests/` (positive) and `tests/neg/` (rejected)

## 14. Grammar (EBNF)

A machine-derived draft of the 0.9.0 parser's grammar, written from
`src/parser.c` and cross-checked against the positive and negative test
corpora. Lexical rules are in §1. Terminals in quotes are keywords or
operators; `ε` is the empty production.

```
program     = { decl } ;
decl        = [ "export" ] ( use | typed | fn | test ) ;

use         = "use" ( cheader | modpath ) [ "as" ident ] ";" ;
cheader     = "<" header-body ">" | string ;                 /* header-body: any text up to '>' */
modpath     = ident { "::" segment } ;                /* "as" required for headers */

typed       = "type" ident [ tparams ] "=" [ "resource" ] body ";" ;
body        = enum | struct | type ;
enum        = "enum" "{" [ variant { "," variant } [ "," ] ] "}" ;
struct      = "struct" "{" [ field { "," field } [ "," ] ] "}" ;
variant     = ident [ "=" [ "-" ] int-lit ] ;         /* else implicit: prev+1 */
field       = ident ":" type ;
tparams     = "[" ident { "," ident } [ "," ] "]" ;
fn          = "fn" [ "(" ident ":" type ")" ] ident [ tparams ]
              "(" [ param { "," param } [ "," ] ] ")" ret "=" block ";" ;
param       = ident ":" type ;
ret         = type | ε ;                              /* ε = void */
test        = "test" string block ;

type        = "!" type                                /* error payload */
            | "(" type { "|" type } ")"               /* tagged union */
            | "nullable" "*" type
            | "*" type
            | "&" [ "mut" ] type
            | "[" [ expr ] "]" type                   /* [N]T, []T */
            | prim
            | ident [ "[" type { "," type } "]" ] ;
prim        = "void" | "i8" | "i16" | "i32" | "i64" | "isize"
            | "u8" | "u16" | "u32" | "u64" | "usize"
            | "f32" | "f64" | "bool" | "char" | "str" ;

block       = "{" { stmt } "}" ;
stmt        = let | defer | if | while | for | return | "break" | "continue"
            | block | expr ";" ;
let         = "let" [ "mut" ] ident [ ":" type ] [ "=" expr ] ";" ;
defer       = "defer" stmt ;
if          = "if" "(" expr ")" block [ "else" ( if | block ) ] [ ";" ] ;
while       = "while" "(" expr ")" block [ ";" ] ;
for         = "for" "(" "let" ident "in" expr [ ".." [ expr ] ] ")" block [ ";" ] ;
return      = "return" [ expr ] ";" ;

expr        = assign ;
assign      = orexpr [ "=" assign ] ;                 /* right-assoc */
orexpr      = binexpr [ "orelse" ( expr | "return" | "break" | "continue" ) ] ;
binexpr     = unary { binop unary } ;                 /* §6 precedence, left-assoc */
unary       = ( "-" | "!" | "~" | "&" [ "mut" ] | "*" ) unary | postfix ;
postfix     = primary { "(" [ expr { "," expr } [ "," ] ] ")"  /* call */
                       | "[" ( expr | slice ) "]"           /* index, slice */
                       | "." ident                          /* field */
                       | "::" ident                         /* qualified name */
                       | "as" type                          /* cast */
                       | "?" | "!" } ;
slice       = [ expr ] ".." [ expr ] ;                /* a[i..j], a[i..], a[..j], a[..] */
primary     = lit | ident | "(" expr ")" | "[" [ expr { "," expr } [ "," ] ] "]"
            | match | structlit ;
structlit   = ident [ "[" type { "," type } "]" ] "{" [ fieldinit { "," fieldinit } [ "," ] ] "}" ;
fieldinit   = ident "=" expr ;
match       = "match" "(" expr ")" "{" { arm } "}" ;
arm         = "case" pattern "=>" ( expr | jump | block ) [ "," ] ;
pattern     = "null" | "_" | lit | ident "::" ident | "let" ident ":" type | ident ;
jump        = ( "return" [ expr ] | "break" | "continue" ) ;  /* no ';' in arms */
lit         = int-lit | float-lit | str-lit | char-lit | "true" | "false" | "null" ;
```

Notes:

- `;` terminates statements, `match` arms, blocks used as statements, and
  declarations; a trailing comma is allowed where the productions show
  `[ "," ]`.
- Block-bodied `match` arms are legal only when the match is a statement.
- `orelse`'s `return`/`break`/`continue` fallback takes no `;`.
- Generic brackets on functions (`fn f[T](...)`) mirror the `tparams` form.
- `ident`, `string`, `int-lit`, `float-lit`, `str-lit`, `char-lit`,
  `header-body`, `segment`, and `binop` are lexical terminals from §1/§6
  rather than productions; `binop` ranges over the §6 operator set.

Precedence and associativity (informal in §6) are exactly the Pratt tiers
of `bin_prec`: `||` < `&&` < `|` < `^` < `&` < `==`/`!=` < relational <
`<<`/`>>` < `+`/`-` < `*`/`/`/`%`, all left-associative; assignment is
right-associative and sits below every binary operator.

## 15. Integer conversions, overflow, and traps

- **Literal typing.** A suffixed literal has the suffix's type. An
  unsuffixed integer or float literal is range-checked against its context
  when the context fixes a type (a `let` annotation, parameter, or field),
  and defaults to `i32`/`f64` when free-standing. A literal outside the
  context type's range is rejected (`E0701`,
  `tests/neg/43_int_literal_overflow.zov`,
  `tests/neg/44_unsigned_literal_overflow.zov`).
- **`as` casts.** `expr as T` converts between integer widths and between
  floats and integers, and between pointer spellings (`(&n) as *List`).
  The observed (now normative) rules on the 0.9.0 backend:
  - integer narrowing wraps modulo 2^N (`260 as u8` is `4`);
  - signed-to-wider-unsigned keeps the bit pattern (`-1 as u64` is
    `18446744073709551615`);
  - float-to-integer truncates toward zero (`3.9 as i32` is `3`);
  - widening and same-width casts are exact.
- **Arithmetic.** `+ - * / %` emit the C99 operator directly; only `/` and
  `%` trap (on a zero divisor, `E1003`). Unsigned wraparound is defined
  (§8). Signed overflow is not trapped; on current platforms it wraps
  (`2147483647 + 1` yields `-2147483648`), matching the C99 platform
  behavior — implementations that would trap must keep this documented.

## 16. Formalization status

Not yet specified, tracked for future spec revisions:

1. A parser-equivalence check for §14: `tools/check-spec-grammar.py` now
   verifies the EBNF's structure (all references defined, no dead or
   duplicate rules, balanced brackets — it caught the unquoted `break`/
   `continue` in `stmt` on its first run), but mechanically generating
   programs from the grammar and confirming the parser accepts exactly
   those remains open.
2. Concurrency (none exists in 0.9.0 — see §10).
