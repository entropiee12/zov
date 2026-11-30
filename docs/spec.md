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
- Comments run from `//` to the end of the line. There are no block comments
  and no nested comments.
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

## 7. Ownership and borrows (summary)

The full rules live in [`docs/ownership.md`](ownership.md); this section
fixes the contract the specification version pins.

- Copy classes: scalars, `bool`, `char`, enums, raw pointers, `&T`, `&mut T`
  views of scalars, `str`, and slices of copyable data.
- Move classes: `String`, `Vec[T]`, `Map[K,V]`, `Arena`, `resource struct`,
  structs containing a linear field, tagged unions with a linear member.
- `let b = a;` moves a linear value; later use of `a` is rejected (`E0503`).
- Partial moves out of a resource container's direct field are allowed and
  poison the container as a whole (`E0510`); deeper or non-resource moves are
  rejected (`E0511`).
- Returning a reference to a local is rejected (`E0512`).
- Deterministic cleanup runs at scope exit on supported paths; there are no
  destructor traits and no lifetime syntax.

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
- Struct **padding and total size** follow the platform C ABI; Zov does not
  currently guarantee a byte-exact layout across compilers.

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
cheader     = "<" { any-char-except-">" } ">" | string ;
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
stmt        = let | defer | if | while | for | return | break | continue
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
  Conversions between representable values (e.g. `u8 as u64`) are well
  defined. Narrowing casts are not range-checked at run time; their exact
  truncation rule is listed in §16 as remaining formalization work.
- **Arithmetic.** `+ - * / %` emit the C99 operator directly; only `/` and
  `%` trap (on a zero divisor, `E1003`). Unsigned wraparound is defined
  (§8); signed overflow follows the C99 platform and is not trapped.

## 16. Formalization status

Not yet specified, tracked for future spec revisions:

1. Borrow-checker region rules in normative form (currently prose only in
   `docs/ownership.md`).
2. Narrowing-cast truncation rule and signed-overflow wrapping rule in
   normative form (§15 states what traps and what follows C, but the exact
   conversion semantics per width are not pinned).
3. Guaranteed byte-exact struct layout across compilers (§8 defers to the
   platform C ABI).
4. An automated grammar check (the §14 EBNF is machine-derived and
   corpus-checked, but not mechanically verified against the parser).
5. Concurrency (none exists in 0.9.0).
