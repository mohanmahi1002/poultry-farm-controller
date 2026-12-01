# HMI screen requirements (Fix 9)

These are design requirements for the touchscreen client; the UART bridge is the
transport layer. Do not display controls that the current bridge refuses.

| Screen | Display | Controls / current support |
|---|---|---|
| Home | temperature, RH, flock target/stage, controller mode, alarm state, source, link and sensor age | read-only `GET_STATE`; show stale/offline indication |
| Fan status | 16 fan rows: installed, role, mode, desired/commanded/actual and manual expiry | read-only state; no raw relay toggle |
| Manual | 16 fan channel selectors, AUTO / MANUAL_ON / MANUAL_OFF, duration | canonical `set_fan_mode`; bridge caps manual duration at 4 hours |
| Lights | mode and schedule summary | `set_light_mode` command only; schedule editing remains disabled until complete settings mapping is implemented |
| Feed / Power | feed state, last start, power source and last transfer | feed start/stop/reset and power reset commands; require confirm for generator actions |
| Alarms | active alarm IDs, severity, state and time | per-alarm acknowledge; mute 15 / 60 / 240 minutes |
| Settings | full version, applied version and pending indicator | read with `GET_SETTINGS`; save is disabled because bridge currently refuses legacy partial settings payloads |
| Link / About | UART status, last ACK, daemon version, agent and source | `PING`, GET state/settings |

## Safety and interaction

- Never provide an `ALL OFF` control. The fan controller is life-safety equipment.
- Show read-back from the daemon, not the last value sent by the HMI.
- Show `UART_HMI` as the source; do not let the client send a source field.
- On timeout, retry at most once, then show Controller Offline and block writes.
- Show the daemon's conflict/rejection text. Do not silently retry a stale settings version.
- Settings edit/save remains unavailable until the HMI supports a bounded complete
  settings document with `base_version`, role checks and conflict handling.

The physical touchscreen layout, touch targets, colours and readability have not
been tested on the target panel.
