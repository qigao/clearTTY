# ClearTTY TRE instance allocator extension

Local port revision1 retains TRE0.9.0 commit
71bfcaf0af3994384987c6c2679ed7d078ffe189 and its BSD-2-Clause license.
The cache recipe's pointer-width alignment patch is applied first. ClearTTY's
instance-allocator.patch and tre-alloc.c/h are local modifications, not upstream
APIs. The original LICENSE is installed unchanged as copyright.

`tre_regwncomp_with_allocator(preg, pattern, length, flags, allocator)` requires
an empty regex_t (`value == NULL`) and both allocate/deallocate callbacks.
Length counts wchar_t units. The descriptor is copied; its callback code and
context must survive every match and tre_regfree. Allocate returns sufficiently
aligned storage or NULL. Deallocate receives the original pointer and exact
requested size. REG_EINVAL rejects invalid descriptors/occupied output before
allocation; REG_ESPACE reports refusal/overflow. Other errors retain TRE syntax
semantics. Failure leaves preg unchanged and releases all temporary storage.

The initial controller, compile arenas/stacks/state graph and matcher work use
that instance's callbacks. Private aligned prefixes preserve extent and owner;
growth charges old and new storage concurrently and keeps old storage on failure.
Free graph/work before controller. One active operation per instance is required;
independent instances may nest or execute concurrently. No global/TLS hook exists.
Any callback refusal is terminal for that instance: return REG_ESPACE without
retry or switching allocators; only tre_regfree is allowed afterward. Recompiling
requires a fresh instance. Matching does not publish successful captures after
refusal. Standard TRE constructors retain their standard allocator behavior.
ClearTTY production exclusively uses this explicit wide constructor.

Example: zero regex_t; construct with a complete descriptor; check REG_OK;
call tre_regwexec or tre_reguexec; check its result; tre_regfree before releasing
the descriptor context. A failed construction needs no regfree.

The port requires heap matcher work and private regex_t: ALLOCA, malloc debugging
and system regex layouts are rejected. Public regex_t layout and existing enum
values remain unchanged; REG_EINVAL is appended. All static consumers must rebuild
with this port. Reverting requires reverting the project callers, public project
allocator parameters and manifest pin together; no runtime compatibility path.
