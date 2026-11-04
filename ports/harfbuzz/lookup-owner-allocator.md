# ClearTTY HarfBuzz lookup cache ownership

Local port11.3.3#10 retains the pinned source/hash, upstream notices and previous
nine local ownership patches. Rebuild paired consumers; rollback pins/port as a
unit. This patch changes no public API, configuration or archive format.

GSUB/GPOS lookup slot arrays, lazy per-lookup flexible objects and the existing
LigatureSubst/PairPos1/PairPos2 caches use the creating Face's original allocator.
Existing exact-prefix helpers check sizes, zero candidates and preserve exact
release extents. Zero lookups request no slot storage. CREATE's internal payload
is the creating Face; other cache operations retain their original payloads.
Arabic synthesized-lookup accelerator callers/releases follow the same storage
contract; synthesized tables and Arabic plan storage remain separate domains.

The owning Face outlives its slot array and lookup accelerators. The accelerator
borrows that Face during lazy construction; destruction frees copied prefixes
without dereferencing the Face. Context/code outlives all retained Font/Face refs.
Existing atomic CAS publication remains unchanged; losing candidates free their
cache/object immediately. Parent callbacks support concurrent candidate creation
and release, and final destruction requires quiescence. An already admitted
in-flight request can finish before another caller publishes failure.

Allocation refusal records terminal Face failure and returns failure, never a
successful disabled cache or empty table. Partial candidates are released;
subsequent lookup requests admit no storage. Existing shape/Font boundaries
consume that state and retain the original parent's OOM/CAP. Standard independent
Face objects use the same exact prefix with their ordinary heap owner, also
recording positive allocation failure. No global/TLS allocator or new framework.
No change to cache selection cost, lookup algorithms or cache concurrency and
no measured performance claim. Plan builders, other internal sets, VARC/global/
string/platform owners remain separate. Original notices and this tenth local
note ship in share/cleartty/licenses/harfbuzz.
