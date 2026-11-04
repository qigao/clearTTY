# ClearTTY HarfBuzz OT plan map ownership

Local port11.3.3#11 preserves source/hash, original copyright and the previous
ten local ownership patches. Rebuild paired consumers; rollback pins/port together.
No public API, configuration, archive or process CPU quota setting is added.

OT plan feature/lookup/stage vectors use a descriptor copied in the stable,
non-relocated plan map. A retained plan may outlive Face: its arrays never borrow
a retired Face or stack builder. The parent context/code still outlive all plan
refs. Builder feature/stage vectors and temporary feature-index maps borrow the
Face descriptor only until construction returns. Their payloads use exact
original callback extents; plan arrays retire before plan storage. Published
plans are immutable, mutation/destruction require no active borrowers, and
independent/cached construction may race through existing publication protocols.
Callbacks support the actual concurrent admission/release topology.

The existing private hash map receives an empty-map borrowed storage binding,
restricted to trivial values for the selected feature-index tables. It adds one
pointer per hash map; normal independent maps retain their ordinary heap mode.
Destination assignment preserves its mode; successful move/swap carries its
binding with payload storage. Reset cannot erase selected failure. Checked
growth rejects integer/shift/byte overflow before allocation. Old and candidate
rehash arrays overlap and are charged until the original array retires. No new
container/framework, global/TLS scope or measured performance claim. The plan
map's copied descriptor adds its fixed size to its owning allocation.

All potentially allocating builder/vector/map operations consume failure before
further owner admissions. Failed collection/compilation records terminal Face
failure, cleans temporary/persistent arrays and returns the existing error
sentinel before shaper data or plan publication. No successful empty plan,
alternate heap/shaper or retry. Original first-party OOM/CAP propagates before
row publication. Empty feature tables need no temporary index storage. AAT and
script-specific plan data, other sets/VARC/globals/strings/platform domains
remain separate; the entire process CPU budget is still open. This eleventh
local note ships with original notices in share/cleartty/licenses/harfbuzz.
