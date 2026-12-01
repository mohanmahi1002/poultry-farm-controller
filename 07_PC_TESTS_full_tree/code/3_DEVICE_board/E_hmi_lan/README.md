# Local HMI and Ethernet clients (Fix 9)

This folder contains two local clients for the canonical daemon API:

- `hmi/`: UART framed protocol bridge (`UART_HMI`), serial device supplied at
  runtime, daemon token supplied through a mode-0600 file.
- `eth/`: LAN HTTP gateway (`ETH_CTRL`) with read/write API keys, request limits,
  lockout and daemon token forwarding.
- `docs/lan_api.md`: supported ETH_CTRL HTTP API and limitations.
- `hmi/protocol.md`: currently supported UART frames, commands and deliberate
  rejection of unsafe partial settings writes.

Host build commands:

```sh
make -C hmi clean all
make -C eth clean all
```

Run the ETH_CTRL test with:

```sh
python3 eth/tests/test_eth_ctrl.py
```

The Fix 9 host run passed the strict C compilation for both programs and the
ETH_CTRL loopback suite 9/9. The historical UART 50/50 and LAN/Modbus 74/74
mock results use an earlier mock protocol; they are not fresh end-to-end passes
for the new API. Modbus TCP is not implemented. Actual serial hardware, LAN
interface, physical target, key provisioning and daemon token binding require
board commissioning.
