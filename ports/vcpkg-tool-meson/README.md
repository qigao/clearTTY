# Meson helper concurrency patch

Copied from the manifest-selected vcpkg port1.9.0 at baseline
`b1b19307e2d2ec1eefbdb7ea069de7d4bcd31f01`, port tree
`f91a5263f78808a991854f39d5596a8bb2a9141c`. Upstream scripts/patches are
retained; local port revision1 changes only the install Ninja command to pass
`-j ${VCPKG_CONCURRENCY}`. The normal vcpkg setting derives this from
`VCPKG_MAX_CONCURRENCY`; no implicit serial policy or alternate tool is added.

The selected helper calls Ninja directly, so CMAKE_BUILD_PARALLEL_LEVEL and
VCPKG_MAX_CONCURRENCY previously failed to bound simultaneous HarfBuzz compilers.
This caused LLVM frontend out-of-memory failures on the16GiB development host.
The helper has no runtime ABI, background service or application dependency.
Upstream vcpkg scripts are MIT; the acquired Meson tool is Apache-2.0, with
the original installed copyright notices. Remove this overlay when the pinned
upstream helper propagates the concurrency setting itself. Validation is the
normal full preset dependency/build graph on both supported Windows toolchains.
