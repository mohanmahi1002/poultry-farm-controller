# Fix 9 W2 — Cloud agent

Files: `code/3_DEVICE_board/D_cloud_agent/agent/agent.c`, `agent_it.py`, `agent_real_it.py`, agent README.

Added periodic board diagnostics upload bounded to 8 KB, 10-minute reporting interval, 10-second pull while a command is unresolved and return to 60-second interval otherwise. Retained canonical token/header/event/command handling. Unsupported full settings document mapping is rejected without applying a partial document.

Verification: strict `-Werror` agent build PASS; mock integration 119/119. Latest real-daemon integration rerun exceeded the execution window; earlier 44/44 remains historical only. BusyBox wget test not run.
