# Proposed automatic memory management

ENT-49 defines the language contract. ENT-50 implements cleanup, ENT-56 migrates the standard library, and ENT-53 covers allocation placement optimizations. See [current ownership behavior](ownership.md).

## Allocation and ownership

Ordinary locals use compiler-managed storage. Returning or moving a value transfers ownership, independent of where its storage lives. Owned library values such as String, Vec, and Map allocate backing storage as needed. Their owners release that storage automatically at scope exit. There is no garbage collector or mandatory reference counting.

The first implementation preserves existing storage choices and allocator failure behavior. Raw allocation, reallocation, and release remain explicit operations for low-level code. A raw pointer or borrowed view never owns the pointee. FFI transfers ownership only through an explicit owning wrapper or API contract. Escape analysis can change storage placement only when address identity, lifetime, cleanup, alignment, and observable failure behavior are preserved.

## Cleanup

- A successfully initialized owner becomes eligible for cleanup. A move, consuming free method, or explicit mem::drop ends that responsibility at the source. Return transfers the saved result to the caller.
- On fallthrough, return, break, continue, and error or null propagation, clean up each exited scope from inner to outer. Within each scope, run explicit defers in reverse registration order, then automatically destroy remaining owners in reverse declaration order. A defer that consumes an owner clears its cleanup state.
- Evaluate a return operand once before running cleanup, including on an orelse return path. Fix the existing C99 ordering discrepancy before enabling that path.
- Overwrite evaluates the replacement once, destroys initialized old contents, then stores the replacement. Reinitialization after a move or drop must not destroy the old contents. A move back into the same place must not destroy the transferred value.
- Track initialization per owned place and per directly movable field. At scope exit, destroy only remaining fields of a partially moved resource. Preserve existing aggregate destruction order. Destroy only the active union payload and initialized array elements. Reject cases where a custom destructor requires an intact value and the compiler cannot prove it still has one.
- Initially reject mixed initialization at a join where the existing checker cannot prove a single state. Add runtime cleanup flags only when the compiler can update them correctly on every relevant edge. Preserve restrictions on moving indexed elements and on ending ownership while loans are active.
- Aborts and traps do not unwind. Freestanding cleanup uses only supported operations and explicit platform hooks. Reject owning constructs that require unavailable runtime support.

## Implementation order

1. Define backend-independent cleanup actions from checked ownership state. Handle definitely live whole owners and explicit consuming operations first. Reuse existing destruction helpers.
2. Apply the plan to C99 for fallthrough and all early exits. Cover return operands and defer ordering before enabling conditional and partial cleanup.
3. Add path-sensitive and partial cleanup with borrow and move regression coverage. Validate normal exits, loops, propagation, overwrite, early drop, and allocator failures, including sanitizer and leak checks where supported.
4. Carry the same cleanup actions into native IR when that backend supports owners. Migrate standard-library call sites and document compatibility for existing free methods after both paths are qualified.
