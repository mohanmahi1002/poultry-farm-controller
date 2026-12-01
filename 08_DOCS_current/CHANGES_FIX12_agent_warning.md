# Fix 12 (small): agent.c snprintf truncation warning

**Changed:** one line, `agent.c` line 853 (409 "settings kept changing" message):
`char m2[96]` -> `char m2[160]`.

**Why:** the text "not applied: settings kept changing (%s)" adds about 40 characters to a message `m` that can be up to 95 characters, so a 96-byte buffer could be cut short, which newer compilers warn about. The final result message is still stored in a 96-byte field by `set_result()`, so behaviour on the wire is unchanged; the cut now happens in one intended place.

**Files (identical edit in both):**
- `03_BOARD/cloud_agent/agent.c`
- `07_PC_TESTS_full_tree/code/3_DEVICE_board/D_cloud_agent/agent/agent.c`

**Note:** the warning could not be reproduced here (gcc 13.3 does not show it, even with `-Wformat-truncation=2 -O3`), so the fix is by construction. Rebuild with your own compiler to confirm the warning is gone.

**Not done yet:** everything else in the GPIO plan (audit table, `gpio_pins.json`, Apps Script `gpio_*` actions, Pins page, agent GPIO sync, FPGA change).
