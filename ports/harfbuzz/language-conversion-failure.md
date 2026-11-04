# ClearTTY HarfBuzz nullable language conversion correction

Local revision 11.3.3#22 adds language-conversion-failure.patch after the
twenty-one storage patches. Pinned source/hash and original notices remain.

hb_ot_tags_to_script_and_language consumes hb_ot_tag_to_language's nullable
result before constructing a script suffix. A default language, failed intern
allocation or terminal/closed selected scope now returns that invalid language
without dereferencing NULL or allocating suffix scratch. The script output and
original language-storage error are preserved. Normal non-null mappings, tag
round trips, canonical handles, ownership and optional outputs are unchanged.

There is no replacement language, retry, allocator substitution or ABI change.
The reverse conversion is an independent consumer API with no current GUI caller;
this correction does not establish a cause for unrelated application exits or
claim complete CPU allocation admission. Its existing ordinary suffix scratch
remains outside the GUI ledger. This note ships with original copyright.
