# ClearTTY HarfBuzz CFF2 blend scalar ownership extension

Local revision11.3.3#17 adds cff-blend-owner-allocator.patch after the sixteen
qualified ownership patches. Pinned source/hash and original notices remain.
The CFF2 scalar-vector shell and its float storage belong to the creating Face,
with the existing exact allocation prefix and bound vector. Cached descriptor
borrows never point to a querying Font or interpreter stack. Original atomic
checkout/return gives each query an exclusive lease and retains at most one idle
vector; concurrent return losers release payload before the exact shell extent.
Values are cleared and recomputed for each lease/coordinate set.

Allocation/resize refusal records terminal Face/interpreter failure before
operand access or later admission. Failed scratch is destroyed, not recached as
healthy. Initialized region counts and checked blend operand products preserve
the permitted zero-value case. Default/absent coordinates and empty regions retain
their legitimate semantics. Existing outer native format fences propagate failure;
no alternate heap, retry, successful default outline, global/TLS hook, new lock,
worker, public API or CPU quota key. Final release requires quiescence while Face
remains live; original callbacks support concurrent candidates/release.

Native extent/draw uses fixed number_t argument/call stacks; blend_arg_t delta
vectors belong to independent subset APIs. Other listed CPU domains remain
separate. Rebuild consumers together and roll back pin/port/consumers together;
no ABI promise across local revisions. This seventeenth note ships with original
copyright in Runtime packages.
