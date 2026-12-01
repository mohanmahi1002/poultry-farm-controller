# Fix 9 W5 — HMI and LAN

Files: `code/3_DEVICE_board/E_hmi_lan/hmi/`, `eth/`, `docs/lan_api.md`.

UART bridge uses `/api/state`, `/api/settings`, `/api/command`, `X-Auth-Token`, a mode-0600 token file and token-bound UART_HMI source. 16-fan canonical commands are supported. Partial settings writes are intentionally refused until full-document/base_version mapping exists. Added/verified ETH_CTRL C gateway with separate RO/RW keys, rate limiting, auth lockout, 2048-byte body limit and forwarding with token-bound ETH_CTRL source. Corrected protocol docs; documented that Modbus TCP is not implemented.

Verification: both C sources strict C11 `-Werror` syntax/build pass; ETH_CTRL loopback tests 9/9. Legacy UART 50/50 and LAN 74/74 are not fresh results for this new API. Hardware UART/LAN tests not run.
