# ClearTTY HarfBuzz contextual lookup scratch ownership extension

Local revision 11.3.3#20 adds context-owner-allocator.patch after the nineteen
qualified ownership patches. Pinned source/hash and original notices remain.
OT context/chained-context apply match-position scratch uses its current Buffer's
existing exact storage prefix, including recursive replacement peaks and frees.
The four-entry stack path, matching and substitution algorithms remain unchanged.

Initial or growth refusal immediately marks Buffer unsuccessful. Selected Buffer
allocation failure is terminal, including clear/reset; first-party Font rows
propagate original OOM/CAP with zero publication. Failure cannot become a healthy
nonmatching lookup. Replacement preserves old scratch until admission succeeds;
all nested, partial and successful arrays release before the exclusive call ends.
Byte products are checked; the existing context-length limit remains authoritative.
Failed apply stops before later lookup/stage admission or positioning; the common
exit still releases GSUB/Unicode variable slots and restores direction/enter state.
Failed contextual positioning also stops later kerning, finishing and postprocess
work while preserving the same cleanup, without changing healthy GPOS behavior.

Each call owns its scratch exclusively; distinct Buffers may shape concurrently.
Allocator callbacks/context outlive Buffer and last-reference-thread cleanup.
One Buffer cannot be mutated concurrently. Independent allocator mode keeps its
ordinary heap and matching cleanup. No new public API, container, pool, worker,
global allocator or CPU quota key. Other active CPU owners remain separate.
Rebuild port/consumers together and roll them back together; local revisions have
no cross-revision ABI promise. This twentieth note ships with original copyright.
