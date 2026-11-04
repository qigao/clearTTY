# ClearTTY HarfBuzz buffer-owned Unicode callbacks

Local port11.3.3#8 preserves the pinned source/hash, upstream patches and original
COPYING/src/ms-use/COPYING. unicode-owner-allocator.patch follows the previous
seven ownership patches. Paired consumers rebuild; rollback pin/port together.

Explicit allocator buffers admit an immutable built-in UCD callback object through
their original allocator, alongside their buffer/info/position storage. Existing
UCD tables and callbacks are reused, with no per-codepoint allocation or new data
algorithm. Required UCD construction failure returns NULL after exact cleanup;
no global provider, empty Unicode implementation, alternate backend or retry.
UCD-disabled builds cannot admit that selected constructor. No new public API or
INI/archive setting. Buffer private layout gains one pointer and construction one
carrier request; this is ownership, not a throughput claim.

Each buffer holds its admitted default separately from its current provider.
Reset or selecting NULL restores that default without allocation; it does not
clear a terminal buffer failure. Similar buffers retain current provider identity
and own an independently admitted reset default. Supplying a custom provider is
an explicit caller operation. Independent standard buffer/Unicode constructors
and the standard global provider keep their existing mode/behavior.

All heap Unicode objects use the existing exact prefix, including standard-mode
objects; inert static instances never enter prefix cleanup. Retaining an owned
Unicode object, or deriving a child from it, retains the original storage after
the creating buffer retires. Descriptor callback/code/context must outlive every
such reference/child. The prefix does not retain an arbitrary external context.
Mutation/reset/final buffer destruction remain exclusive. Immutable callback
queries/reference counting can be concurrent; parent release callbacks must
support the last-reference thread. First-party Font clones already create fresh
buffer owners, so none borrow a retired handle's callback context. No new thread,
lock, queue or shutdown path.

Optional generic user-data/explicit custom-provider allocation remains a separate
domain; the first-party path does not attach generic Unicode data. Terminal text
uses Salts::Unicode; this boundary reuses HB's complete shaping UCD callback set.
Language/shaper/process globals, VARC, accelerator/plan-builder/boundary strings
and other CPU owners remain open. No complete process CPU quota is claimed.
Original copyright plus all eight local notes ship under
share/cleartty/licenses/harfbuzz.
