# Zov ownership and destruction

This document describes what the compiler currently enforces. It is not a
claim of Rust-level memory safety: there are no destructor traits, no
scope-exit cleanup, and no lifetime syntax.

## Value classes

| Kind | Copy or move | Owns resources | Notes |
|---|---|---|---|
| scalars, `bool`, `char`, enums | copy | no | plain C values |
| raw pointers, `&T`, `&mut T`, `str`, slices | copy | no | pointers/views; raw pointers are outside tracked ownership |
| `String` | move | yes, one heap buffer | `String::new`, `String::from`, `String::fromowned` |
| `resource struct` | move | yes, its fields | linear by declaration |
| struct with a linear field | move | yes | linearity is propagated by the compiler |
| tagged union with a linear member | move | yes, active payload | tag selects what is destructible |
| `Vec[T]`, `Map[K,V]`, `Arena`, `Region` | move | yes | declared `resource struct` in `lib/std` |

`let b = a` moves a linear value (`E0503` on later use of `a`). Shared
references are copied; `&mut T` is linear. Passing by value moves, while
`&T` / `&mut T` parameters borrow. Returning a value moves it to the
caller; returning a reference to a local is rejected (`E0512`).

A direct field of a resource container may be moved out (a *partial
move*). The container then cannot be moved or freed as a whole
(`E0510`), but disjoint fields stay usable. Moving deeper than one field,
or moving a field out of a non-resource struct, is rejected (`E0511`).

Indexed places (`arr[i]` on a fixed array or slice) are different:
their initialization is not tracked per element. Moving or directly
destroying an owned element through an index is rejected (`E0518`) so a
later element overwrite cannot double-free an already-moved value.
Borrowing (`&arr[i]`) and overwriting (`arr[i] = value`) remain
available, and `mem::drop(arr)` destroys the whole array exactly once.
Dropping the array consumes its binding; later reads and a second drop are
rejected (`E0504` / `E0509`).
Use `Vec.replace`, `Vec.remove`, or `Vec.pop` when ownership must leave a
container element. Iterating owned elements by value (`for (x in arr)`) is
also rejected (`E0518`); iterate indices and borrow each element.

## Assignment and reassignment

A plain `place = value` on an *initialized* owned place destroys the old
value before storing the new one. The compiler emits one per-type helper
(`drop` then store) so the destination is evaluated once and the release
happens in C99-sequenced order:

- locals, struct fields, and fields reached through `&mut T` are covered;
- fixed-array elements (`arr[i] = value`) release the previous element
  before storing the replacement;
- tagged unions destroy only the active payload before the new tag/payload
  is written;
- the right-hand side is evaluated once, and self-assignment of a moved
  handle does not free the value being copied.

If the place is definitely uninitialized (moved or dropped), assignment
reinitializes it without trying to release the old contents (`E0503` and
`E0509` are cleared). Reassigning after a field was moved out of the whole
struct is rejected (`E0510`) because the remaining fields still own
resources.

Branch merges track surviving paths independently. If every surviving
branch moves or frees the same value, the value is definitely
uninitialized and a later assignment reinitializes it without `E0517`.
A branch that returns, breaks, or continues contributes no state to the
fallthrough. Only genuinely mixed state -- one surviving branch moves or
frees, another leaves the value live -- is rejected with `E0517`, because
the compiler cannot choose between destroying and reinitializing.

Loops check each back edge: an outer value moved, freed, or partially released
in the body must be reinitialized before another iteration (`E0513`). A
`continue` is a back edge. `break` exits carry their ownership state into the
post-loop join, where a later invalid use is rejected. This applies to
`while`, range, and foreach loops.

Assignment through a raw-pointer index or a slice is not automatically
destructive (the compiler does not track pointee ownership). Container
APIs such as `Vec.set`, `Vec.replace`, and `Map.insert` perform the
release themselves. Writes through a mutable slice binding still check for
other tracked borrows of the backing owner; the slice's own view loan does
not block its write. A mutable reference to a slice element also checks for
overlapping loans on the tracked backing owner. Because elements are not
tracked individually, the checker does not use element indices to prove that
two accesses are disjoint. A mutable reference to a slice element also checks for
overlapping loans on the tracked backing owner. Because elements are not
tracked individually, the checker does not use element indices to prove that
two accesses are disjoint.

## Explicit destruction

Zov has no scope-exit destructors. These operations release resources:

- `String.free()` returns the buffer; the handle is left empty.
- `mem::drop(place)` releases everything the place owns without
  releasing the place's own storage:
  - `String`: frees its buffer.
  - struct: recursively drops owned fields, unless the type has a
    by-value `free()` method, in which case that method is called.
  - union: switches on the tag and drops only the active payload.
  - array: drops each element.
  - trivial values (`i32`, `str`, slices, raw pointers): no-op.
  - `Vec` / `Map` / `Arena`: calls their `free()` method, which releases
    elements and backing storage.
  `mem::drop` requires a place (variable, field, or dereference); it
  rejects temporaries (`E0605`) and owned elements reached through an
  array/slice index (`E0518`). Drop the whole array, or use a container
  transfer API. If the place is reached through a
  reference (`*r`, `r.field`, `r.items[i]`), it is rejected with `E0605`:
  the owner would keep believing it still owns the resources, so a later
  `free()` could double-free. Drop the owning binding instead. Raw-pointer
  dereferences remain in the unchecked subset. The place is poisoned afterwards:
  use is `E0504`, a second drop is `E0509`, and dropping a moved value
  is `E0503`.
- `Vec.free()` drops every initialized element and the backing array.
  `Vec.clear()` drops elements but keeps the buffer.
  `Vec.pop()` and `Vec.remove(idx)` transfer the element to the caller.
  `Vec.replace(idx, val)` returns the old element.
  `Vec.set(idx, val)` drops the old element before storing the new one.
- `Map.free()` drops every occupied key/value pair and all tables.
  `Map.clear()` drops entries but keeps the tables. `Map.remove(key)`
  destroys the stored key and value; `Map.take(key)` returns the value.
  `Map.insert` drops the previous value when a key is replaced.
- `Arena.free()` releases the backing buffer. `Arena.reset()` only resets
  the bump offset; it destroys nothing.

Freeing or dropping while a borrow of the place is live is rejected
(`E0502`), as is freeing a moved field (`E0503`). Calling `free()` on a
field reached through a reference is rejected (`E0605`): the owner would
not know the field was released. Free the owning binding instead. Freeing
a value that a deferred cleanup already frees is rejected (`E0515`,
`tests/neg/96_defer_free_conflict.zov`).

## Structs

```zov
type Holder = resource struct {
    label: String,
    id: i32,
};
```

Moving a `Holder` transfers the owned label. Moving `h.label` out or freeing
it directly leaves `h` partially consumed: `h.id` stays readable, but `h`
cannot be moved or dropped. `mem::drop(h)` frees the label exactly once
when the whole owner remains intact.

A struct that contains a container but is itself not declared `resource`
is still linear, because a `Vec`/`Map` field is linear.

## Unions

```zov
type Result = (String | IoError);
```

`mem::drop(u)` reads the active tag and destroys only that payload.
Extracting a linear payload with `match` moves the union, so dropping the
union afterwards is rejected. Assigning a new variant to an initialized
union destroys the currently active payload first, so switching between
owned variants does not leak.

## Containers

`Vec[T]` uses a raw `*T` buffer, so the compiler cannot see element
ownership through the pointer. `Vec.free`/`clear` close that gap by
calling `mem::drop[T]` for each initialized element, which resolves the
element type at monomorphization. Nested containers work because a
`Vec`'s `free` method is itself a drop hook.

`Map[K,V]` destruction skips tombstones and copies keys/values during
growth without dropping them (ownership moves to the new tables). Hash
keys support `str`, owned `String` (hashed by bytes), integers, and enums.
`insert` of an equal key releases both the old value and the duplicate
`String` key passed by the caller. Read-only lookups (`get`, `getref`,
`findref`, `contains`) consume and release the owned lookup key exactly
once, matching their by-value signature.

`Vec.get` and `Map.get` return a shallow copy of the stored value. That
is safe only for copyable element types. Calling `get()` when the element
type owns resources (`String`, `Vec`, `Map`, `Arena`, `&mut T`, or a
resource-containing struct/union) is rejected with `E0611`, because the
returned copy would alias the container's allocation.

Use `Vec.getref(idx)` / `Map.getref(key)` for borrowed reads: they
return `&T` / `&V`, keep the container borrowed while the reference is
live, and raise the standard assertion panic on an out-of-bounds or missing
key. `Vec.findref(idx)` and `Map.findref(key)` are the fallible forms: they
return `(&T | Empty)` /
`(&V | MapNotFound)` and leave the container borrowed only on a hit.
Use `pop`, `remove`, `replace`, or `take` when ownership must move out of
the container. These APIs are deliberately distinct from `get()`: no
safe path hands out a second owner of a resource.

## Byte regions and raw arenas

Choose the storage policy when you create a hosted `std::arena::Region`.
Pass the region to code that needs scratch space. Both constructors return
a movable owner and delay allocation until the first nonempty request.

| Constructor | Storage policy |
| --- | --- |
| `arena::fixed(cap)` | Reserve the full capacity on first use. Reject a request that would exceed it, including padding. |
| `arena::heap()` | Grow the backing heap allocation as needed. A successful growth may move the buffer. |

```zov
use std::arena as arena;

export fn main() i32 = {
    let mut scratch = arena::fixed(64usize);
    defer scratch.free();
    if (!scratch.tryalloc(4usize, 4usize)) {
        return 1;
    };
    let mut data = scratch.bytes();
    data[0usize] = 42u8;
    assert(data[0usize] == 42u8);
    scratch.reset();
    return 0;
};
```

### Allocation and failure

- `tryalloc(size, alignment)` accepts byte alignments 1, 2, 4 and 8.
  It rounds the used offset up from a malloc-aligned base, then appends
  `size` bytes. The new range and any alignment padding are zeroed.
  The requested range occupies `[offset - size, offset)` after success.
  A zero-size request with valid alignment succeeds without adding padding
  or calling the allocator.
- Invalid alignment, overflow in either arithmetic step, capacity exhaustion
  and allocation failure return `false`. The old offset, capacity, pointer
  and contents remain valid. Callers can retry or choose another policy.
- `bytes()` lends the used prefix, including padding, as `[]u8`. An empty
  region has a valid zero-length view. A reset retains capacity, clears the
  used length and invalidates old views. Reusing bytes zeroes them again.
- `free()` consumes the region and releases its backing allocation with the
  matching allocator. Use it directly, via `defer`, or via `mem::drop`
  exactly once. A never-allocated region has nothing to release.

### Lifetime and destruction

Finish using slices, subslices and references to their elements before
growing, resetting, moving or releasing the region. A helper can return a
view from a borrowed region parameter. A local or a region consumed by
value cannot lend its storage past the call. Iteration borrows the backing
owner through the loop. The checker conservatively retains loans across
partial field updates and can reject an outer binding that carries a view
out of a block even when the next statement would replace it. Keep the
view inside the block or rebind it before leaving.

The checked API stores bytes only. It has no typed construction or hidden
destructor list. Keep owned resources in typed owners and destroy them
before resetting any storage they depend on. Direct field manipulation,
pointer casts and storing typed resources through raw pointers are outside
the checked API. The backing fields are implementation details.

The existing `arena::new(cap)` and `Arena.allocbytes` remain the raw bump
allocator. Its pointers carry no compiler-tracked lifetime. The caller must
destroy every initialized owned value exactly once before reset or release,
including on early exits. Reset and free never traverse raw storage.
`allocbytes` reports alignment overflow or exhaustion with `E1006`.

See [region behavior](../tests/69_region.zov) and the
[failure injection fixture](../tests/region_failure.zov). These hosted
APIs use C99 and the existing allocator hooks. Freestanding code keeps
its platform hooks. The experimental native backend does not yet lower
these resource and slice operations.

## Allocation

`std::mem` is hosted-only:

- `alloc[T](count)` zeroes memory and rejects `count * sizeof(T)`
  overflow (`E1006`).
- A zero count allocates one element, so the result is never null.
- The module uses the private `zov_alloc.h` capability. Requests passed to
  its hooks are nonzero, successful results have `malloc` alignment, and
  release accepts null. The hosted hooks adapt to the C allocator; the
  freestanding runtime exposes equivalent hooks for generated `String`
  support, while `std::mem` itself is not available freestanding.
- `reallocbuf[T]` rejects size overflow and stores the result only after
  success. A failed realloc leaves the original allocation live at the
  capability boundary; `std::mem` routes the null result through the
  language assertion panic, so no recoverable allocation-error value is
  returned.
- `tryresizebytes(ptr, size)` is the recoverable raw byte operation behind
  regions. Pass null or a live allocation from the same allocator family.
  Zero size returns null without calling the hook. A null result preserves
  the old allocation. On success use only the returned pointer, initialize
  any added bytes, and eventually release it with `freeptr[u8]`.
- `freeptr[T]` releases storage only. It does not destroy typed values in
  the allocation; call `mem::drop[T]` for each live value before release.

`String` growth checks `SIZE_MAX` overflow and raises `E1007` on
out-of-memory. The generated helpers use `realloc`/`free` in hosted builds
and `zov_rt_realloc`/`zov_rt_free` in freestanding builds.

Raw pointers do not encode provenance, allocation extent, or pointee
ownership. The compiler does not prove that a pointer is still live after
reallocation or that every resource value in a raw allocation is destroyed.
Treat allocation, typed initialization/destruction, pointer indexing, and
reallocation as one caller-managed unsafe boundary.

## Hosted and freestanding

Hosted builds can use all of `std`. Freestanding builds reject
`std::mem`, `std::vec`, `std::map`, `std::arena`, `std::io`, `std::fs`,
`std::env`, `std::time`, and `std::strsplit` with `E0306` at the call
site, plus `String::from` and string concatenation. Pure `std::math`
helpers (`min`, `max`, `clamp`, `abs`, `sqrt`, `popcnt`, `nextpow2`) and
all of `std::str` (`trim`, `startswith`, `endswith`, `findbyte`,
`eq`) work freestanding; the libm-backed math functions and allocating
splitting helpers are gated individually (`math::pow`, `strsplit::lines`,
...). `String::fromowned` remains available (`String::from_owned` is kept as a compatibility alias): the platform provides the
buffer and `String.free()` calls the `zov_rt_free` hook. See
[runtime/README.md](../runtime/README.md).

A module's `use <header.h> as alias;` binding is private to that module
in both hosted and freestanding builds. Importers cannot call through
`io::`'s private `u` alias, for example; a private alias is rejected with
`E0306`, while an unexported Zov function or type is simply absent from
the module's public name table (`E0403` / `E0408`).

## FFI boundary contract

Imported C declarations are checked for arity and compatible scalar and
pointer types. C pointer return types become nullable Zov pointers because
the compiler cannot prove that a C function returned a non-null address.
The checker does not infer C ownership, pointer lifetimes, aliasing, or
whether a callee stores a pointer for later use. A pointer-bearing FFI call
is therefore an unchecked boundary: the caller must keep passed storage
valid for every access the C function performs, obey the C API's mutability
and ownership rules, and ensure retained pointers outlive their use. Do not
free Zov-owned storage while C may still use it, or free C-owned storage
through a Zov owner. Use a Zov wrapper when a C API needs a stronger
checked contract.

## Module visibility

`export fn` and `export type` are visible to importers. A plain `fn` or
`type` in a module is private to that module: its body can call and name
it, while another file gets an "unknown"/"no such function" diagnostic.
Private functions are emitted under a module-qualified C name, so helper
names such as `dupz` can exist in several modules without colliding.
Private types are registered in the module's scope rather than the
global scope; their C struct names are currently not module-qualified, so
avoid giving two private helper types the same name.

## Known limits

- Overwrite destruction covers locals, struct fields, and fixed-array
  elements. Assigning through a raw-pointer index or a slice does not
  know the element's ownership; prefer `Vec.set`/`replace` or index
  assignment only for trivial types.
- Individual array/slice element moves are rejected rather than tracked
  per index (`E0518`). Overwriting `arr[i]` is safe because the element
  is still initialized; use `Vec.replace`/`Vec.remove` for owned elements
  when ownership must move out. Assigning through a slice still does not
  destroy the previous element; use `Vec.set` for owned values.
- Up to eight moved fields and eight freed fields are tracked per binding.
  If either list overflows, further partial-field accesses fail closed with
  `E0510` rather than permitting an untracked use or double release.
- A moved or freed field cannot be borrowed, and the partially changed owner
  cannot be borrowed as a whole. Known disjoint fields remain independently
  accessible.
- Dropping a raw-pointer value is a no-op: the pointer carries no
  ownership information. Dropping through `*p` is not checked against
  the allocation's real lifetime, so it belongs to the unsafe subset.
- Pointer-bearing FFI calls do not receive lifetime, retention, aliasing,
  or ownership checks. The caller must satisfy the C API's pointer contract.
- The borrow checker tracks bindings, first-level fields, views, and
  explicit loans. Ordinary array/slice references are checked at the owner
  level, not by element index. It does not track individual container
  elements, arbitrary raw-pointer provenance, or reallocation. Raw-pointer
  dereferences and any references or slices derived from raw pointers are outside the
  ownership guarantees. Zov currently has no `unsafe`-block gate for these
  operations, so this is a programmer contract rather than a compiler-enforced
  restriction.
- No destructor traits, scope-exit cleanup, or `defer`-based resource
  drop exists. `defer` only delays a call the program wrote.
- No concurrency model or thread-safety checks are implemented. The borrow
  checker does not prove that references remain valid across threads or
  synchronized foreign callbacks; pointer-bearing FFI is outside these checks.
  Programs that create threads through C must provide their own synchronization
  and ensure shared storage outlives every concurrent access.
