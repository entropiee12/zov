# Stable addresses and automatic regions

[ENT-54](https://linear.app/entropiee/issue/ENT-54/investigate-goose-inspired-stable-address-containers-and-automatic)
records a **no-go for automatic regions or stable growth as a Zov default**.
Keep ordinary locals, [scalar promotion](native-ir.md#storage-placement-ent-53),
and explicit [region and arena ownership](ownership.md#byte-regions-and-raw-arenas).
A caller that knows its maximum size can reserve a fixed region today.
For a future container that specifically needs stable element addresses,
test an opt-in segmented design first. It sacrifices contiguous slices.

The [standalone prototype](https://github.com/entropiee12/zov/tree/f126208b3441d6b2c0b3921d2d97a9926182a7d1/bench/regions)
is a research fixture outside the shipping build. This decision changes no
ABI, compiler flag, library guarantee or freestanding runtime contract.

## Storage choices

The [Goose draft, sections 1.2–1.3](https://aardappel.github.io/goose/docs/goose_spec.html)
organizes dynamic storage by nested lifetimes. The live growable object
must have exclusive use of the top of its stack. Two objects that can
grow concurrently need distinct stacks. That is stronger than just
proving that neither object escapes a function.

| Strategy | What survives append | Price and lifetime restriction |
| --- | --- | --- |
| Conventional vector | Indices into the live prefix | A resize can move the buffer. Reacquire pointers and views. One contiguous slice, arbitrary owner lifetime. |
| Fixed bump arena | Addresses below the cursor | Choose capacity first, account for alignment padding, reject exhaustion. Rewind invalidates every later allocation. Reset alone runs no destructor. |
| Segmented vector | Existing element addresses while blocks are retained | Allocate blocks on demand. A directory can move without moving the elements. Full traversal crosses blocks. Erase, compaction and destruction need separate invalidation rules. |
| Reserved data stack | Addresses within one reserved range | Grow in pages inside a finite contiguous reservation. Rewind can retain high-water pages. Enforce nesting, exclusive growth, overflow checks and cleanup before reuse. |

An address that stays fixed does not extend a loan. A saved raw pointer
can become invalid at reset even if the next allocation has identical
address bits. Moving the owner, returning a view, callbacks, unknown FFI
retention and asynchronous use all require proof beyond a stable base.
No strategy here licenses retyping live storage.

### Platform costs

The optional host arm requests 64 MiB of inaccessible virtual address
space, then enables one writable page at a time. On this 4 KiB-page host
that gives 16,384 pages per stack. Eight simultaneous growable buffers
on each of 16 threads would reserve 8 GiB. Even one such stack takes
1/64 of the theoretical 32-bit address space. The usable contiguous
range can be much smaller.

- On [macOS](https://developer.apple.com/library/archive/documentation/System/Conceptual/ManPages_iPhoneOS/man2/mmap.2.html)
  and [Linux](https://man7.org/linux/man-pages/man2/mmap.2.html), an
  anonymous mapping can fail. Change [page protections](https://man7.org/linux/man-pages/man2/mprotect.2.html)
  only at aligned boundaries. Linux [address-space limits](https://man7.org/linux/man-pages/man2/getrlimit.2.html)
  count virtual size. Making pages writable does not guarantee physical
  backing or make later memory pressure recoverable.
- Windows [VirtualAlloc](https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-virtualalloc)
  separates reservation from commitment. Commit charges backing before
  first touch. A port would have to query allocation granularity and page
  size and handle both failure points. No Windows VM arm was run.
- ISO C99 and freestanding targets have no required mapping service.
  Omit the VM arm and keep normal lowering. A failed reservation cannot
  justify moving already published addresses. Fall back before exposure
  or report exhaustion under the original contract.

## Compiler selection and cleanup

The harness parses, type-checks and borrow-checks a Zov fixture. It asks
ENT-53's shared storage lowering for a plan, verifies the IR and admits
only a straight-line return with parameter stores and scalar loads. The
fixture reads through a private slice helper. The selector emits C for
four typed i32 cells in an eight-cell region. A capacity check precedes
all writes. Insufficient space calls the ordinary compiled function.
On success it saves the result as a scalar and restores the cursor.
The typed array provides i32 alignment. There is no observable address,
owner, destructor, defer or early exit on the selected path.

The prototype rejects dynamic indexing, an address-taking function and
a String owner with deferred cleanup. It also tests the freestanding
eligibility gate. This is a host probe for one function shape, not a
general allocator or a new backend. The timing wrapper uses single-thread
scratch. No shared scratch is proposed for recursion or concurrent calls.
A real extension would need an activation-specific mark, proof for every
exit and reverse-order cleanup before rewind. Arbitrary lifetimes and
explicit heap hooks keep the conventional path, including failure behavior.

The driver compares 201 inputs (a from −100 to 100, b fixed at 37) at each
of nine initial cursor positions. It checks all 1,809 results, the restored cursor and every
cell, including the live prefix, exact fit and four insufficient-capacity
positions. The container harness checks the arithmetic sum and retains
the first address across growth for the three stable strategies.

## Reproduce

From a clone with the research branch available, use a separate checkout.
The base compiler is 6855208. The pinned revision adds only the study files.

```sh
git fetch origin feat/ent-54-region-study
git worktree add --detach ../zov-region-study f126208b3441d6b2c0b3921d2d97a9926182a7d1
cd ../zov-region-study
make zovc
python3 bench/regions/run.py
python3 bench/regions/run.py --vm
python3 bench/regions/run.py --vm --sanitize --runs 2
```

The default run needs no VM APIs. Use the optional VM arm on macOS or
Linux. Sanitizer runs check the harness and generated C. The compiler
objects are the existing build. Only the selector process disables leak
detection for process-lifetime frontend arenas. Exclude sanitizer times
from comparisons.

## Measurements

The storage loop appends 100,003 consecutive unsigned 32-bit integers,
reads them back, checks the sum and releases storage. Payload is 400,012
bytes. These are C models of storage strategies. They isolate growth and
traversal from library-specific bounds, zero-fill, ownership and panic
costs. The vector follows [Vec's growth rule](../lib/std/vec.zov).
The exact-size arena has advance knowledge of the final size, an
advantage unavailable to a general streaming container.

| Strategy | Allocation or VM calls | Requested or writable bytes | Excess over payload |
| --- | ---: | ---: | ---: |
| Vector, capacity doubles plus one | 17 | 524,284 | 124,272 |
| Exact-size arena, one cursor | 1 | 400,012 | 0 |
| Segments, 1,024 values each | 99 | 402,192 | 2,180 |
| Reserved stack, 4 KiB pages | 99 | 401,408 | 1,396 |

Counts exclude release. The vector column counts every realloc request,
including the initial allocation. The segmented model uses 98 blocks plus
one pre-sized directory of 98 eight-byte pointers. Growing that directory
would add work but would not move the blocks. The stack issues one mapping
and 98 protection changes. The table excludes allocator headers, temporary
copies, page tables and the inaccessible remainder of the 64 MiB mapping.
These byte counts are not measurements of resident memory.

The separate function benchmark calls either the ordinary compiled
four-element local or the generated region wrapper one million times.
Both use the same two-argument function-pointer boundary and a checked
result on every call. The host compiler may optimize either body. The
local baseline uses default Zov C99 emission without ENT-53 release
promotion. The comparison measures the complete wrapper, including any
fallback branch that survives optimization.

### Results on one host

Intel x86-64, macOS 15.8.3, Apple Clang 17.0.0, C99 at -O2, 4 KiB
pages. These are process CPU microseconds from clock(), nine separate
processes per case, alternating the call cases and rotating storage order.
The storage interval includes setup and release. The call interval
excludes compilation and process startup. Compare rows within each
workload only.

| Workload | Median µs | Samples µs |
| --- | ---: | --- |
| Million calls, local | 1,640 | 1727, 1635, 1640, 1532, 2497, 1708, 1525, 1633, 1752 |
| Million calls, region | 2,704 | 3544, 2346, 3364, 2704, 2454, 2869, 2586, 3694, 2532 |
| Append and scan, vector | 580 | 489, 736, 649, 533, 605, 467, 481, 580, 611 |
| Append and scan, bump | 509 | 654, 480, 534, 509, 511, 452, 569, 460, 463 |
| Append and scan, segments | 617 | 682, 734, 707, 566, 589, 617, 567, 577, 749 |
| Append and scan, reserved stack | 1,008 | 1436, 1299, 1325, 1008, 829, 761, 1119, 966, 756 |

The region wrapper cost 1,064 µs more per million calls at the median.
This small copy-only case already fits ordinary locals. It provides no
reason to introduce a cursor or reserve address space by default. The
vector, bump and segmented timings overlap. The segmented representation
merits further study only when address stability matters more than a
contiguous slice. The VM result includes a protection change per page.
Larger batches could trade more writable memory for fewer calls.

Reconsider only with an application workload that requires stable growth,
an agreed performance and memory budget, evidence on multiple hosts and
a checked invalidation and cleanup contract. Test exhaustion, nested
growth, recursion, thread isolation and non-VM fallback before proposing
an RFC. Until then the compiler and allocator interfaces stay unchanged.
