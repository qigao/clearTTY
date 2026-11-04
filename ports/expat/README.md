# Expat overlay

Pins unmodified upstream Expat2.9.0 (tag R_2_9_0) through the project's existing
overlay port directory. Source archive SHA512 is recorded in portfile.cmake.
The recipe is adapted from microsoft/vcpkg ports/expat2.8.3 at checkout
04a9d8e5212d01ee1dd9478eadd9caade4f8b0d4;
its MIT port license is retained in LICENSE. The version bump includes upstream
security fixes through2.9.0; it is not a security guarantee. See upstream
https://github.com/libexpat/libexpat/blob/R_2_9_0/expat/Changes.

Unlike the older recipe,2.9.0 needs no MSVC source-charset rewrite. No upstream
source patches, tools, examples or tests are installed. ClearTTY consumes the
official expat::expat CONFIG target; no FindEXPAT wrapper is needed. Upstream's
MIT COPYING is installed unchanged with the runtime license notices. No shared
vcpkg checkout/cache or unrelated port is modified.
