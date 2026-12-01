# Fix 9 W4 — Daemon

Files: active consolidated `code/3_DEVICE_board/daemon/` tree, settings defaults, HTTP server/tests.

Changed manual override default to 14,400 seconds; aligned source names to LOCAL_AUTO/ONLINE_WEB/ETH_CTRL/UART_HMI; generator stop in default AMF mode returns 409 `not_applicable_amf`. Updated HTTP test expectation for canonical ONLINE_WEB source.

Verification: core 92/92; HAL 11/11; modules 46/46; storage CSV 50/50; main 357/357 and simulator self-test PASS. Latest long HTTP test timed out after early tests; no fresh full-suite pass claimed. Physical power loss and SQLite target build not run.
