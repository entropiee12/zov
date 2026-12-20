# Proposed automatic memory management

ENT-49 defines the language contract. ENT-50 implements cleanup, ENT-56 migrates the standard library, and ENT-53 covers allocation placement optimizations. See [current ownership behavior](ownership.md).

The [ENT-54 region study](region-study.md) explains why the compiler keeps conventional storage as the default and when stable addresses may justify a separate container.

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

## Consuming free methods

Keep existing by-value free methods as the type's custom destructor. Explicit free calls, mem::drop, overwrite destruction, and automatic scope cleanup use the same ownership rules. A deferred consuming free reserves the place under the existing borrow checker rules. When the defer runs it consumes the owner, so the subsequent automatic cleanup skips that place.

A custom destructor receives the intact value exactly once. Its receiver is exempt from implicit cleanup in that invocation, including cleanup of its fields. The method body remains responsible for releasing or transferring what it owns, and it must not dispatch destruction back to the same receiver. Other local owners in the method receive normal automatic cleanup. A field move that would leave a custom destructor with a partial receiver is rejected until the type can be made intact again under a supported rule. Plain aggregates without a custom destructor can eventually clean up their remaining initialized fields independently.

## Acceptance examples

| Scenario | Expected behavior |
| --- | --- |
| Outer defer, inner defer, and an owner in each scope | Inner defer, inner owner, outer defer, outer owner |
| Return or orelse return whose operand has a side effect | Operand evaluated once before cleanup, then the saved value is returned |
| Deferred consuming free and automatic cleanup for the same owner | The method runs once at the defer, and automatic cleanup skips the owner |
| A custom free method owns a receiver and creates a separate local owner | The method handles its receiver, and the local owner receives normal cleanup |
| Move an owned field out of a value requiring an intact destructor receiver | Reject the move in the initial implementation |

## Raw allocation, C interop, and termination

- Raw allocators manage storage, not the lifetime of a typed value stored
  there. Zeroed bytes do not establish that a resource value is initialized.
  The caller must initialize before use, destroy live contents before
  releasing storage, and use the matching allocator family. `std::mem`
  checks size arithmetic, maps zero-count requests to one element, and uses
  the standard assertion panic if its hosted allocation hook returns null.
  This terminates the process; it does not return a recoverable allocation
  error or unwind Zov scopes.
- A pointer passed to or returned from C carries no ownership information. Borrowed pointers must stay valid for the agreed call or retention period. An owning wrapper must record the matching release operation. To transfer ownership out, consume the wrapper and disarm Zov cleanup as part of the transfer. A failed transfer retains the original owner unless the foreign API explicitly says otherwise.
- Zov error and null propagation follow ordinary scope cleanup. Abort, traps, and foreign nonlocal exits do not unwind Zov scopes. Crossing a live owning Zov frame with C longjmp is unsupported.
- Freestanding automatic cleanup may reuse drop helpers only when every reachable operation is supported by the target. Reject heap-backed owners with no available allocator and release hooks before emitting code. Pure value types and resource wrappers with supported release operations need no hosted allocator.

| Boundary case | Expected behavior |
| --- | --- |
| Raw pointer local goes out of scope | No implicit release |
| Foreign ownership transfer succeeds or fails | Exactly one owner after success. The wrapper remains live after failure unless the API consumes it |
| Recoverable Zov error propagates | Run exited scope cleanup |
| Process aborts or traps | No unwinding |
| Freestanding owner requires an unavailable release operation | Compile-time diagnostic |

## Implementation order

1. Define backend-independent cleanup actions from checked ownership state. Handle definitely live whole owners and explicit consuming operations first. Reuse existing destruction helpers.
2. Apply the plan to C99 for fallthrough and all early exits. Cover return operands and defer ordering before enabling conditional and partial cleanup.
3. Add path-sensitive and partial cleanup with borrow and move regression coverage. Validate normal exits, loops, propagation, overwrite, early drop, and allocator failures, including sanitizer and leak checks where supported.
4. Carry the same cleanup actions into native IR when that backend supports owners. Migrate standard-library call sites and document compatibility for existing free methods after both paths are qualified.


## Hosted C99 implementation status

The current implementation cleans up proven whole local String owners. A
direct assignment from String::new or String::from reestablishes cleanup
eligibility after a definite move or explicit destruction. On conditional
cleanup paths, a successful assignment sets the live flag after the new
value is stored. Assigning after a join where the old value may still be
live remains rejected. This does not change the public mem::drop API.
