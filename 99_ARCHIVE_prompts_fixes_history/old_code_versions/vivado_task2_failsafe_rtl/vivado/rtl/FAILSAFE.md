# failsafe.v – hardware failsafe module

## CONFIRM THESE DEFAULTS BEFORE USE

The Shared Contract was not available, so **every default below is an assumption**. Do not connect this to real heaters, feeders, generators or contactors until you have confirmed each one.

| Assumption | Default | Where to change |
|---|---|---|
| Output bit mapping | bits 15:0 = fans F01..F16 (bit 0 = F01), bit 16 = ALARM_RELAY, bits 23:17 = heater / feed / generator / contactor / other | `SAFE_PATTERN`, `ESTOP_PATTERN` |
| Fans ON in failsafe | F01..F08 (`SAFE_PATTERN = 24'h0100FF`) | `SAFE_PATTERN` |
| Everything else in failsafe | OFF (any bit not set in `SAFE_PATTERN`) | `SAFE_PATTERN` |
| Heartbeat timeout | 10 s | `TIMEOUT_MS` |
| What counts as a stable heartbeat | no gap > 3 s, at least 3 edges, for 5 s | `HB_MAX_GAP_MS`, `MIN_EDGES`, `RECOVER_MS` |
| Behaviour after reset / power-up | starts in failsafe (alarm ON, fans F01..F08 ON) until a stable heartbeat arrives | `START_IN_FAILSAFE` |
| `estop_ok` low | treated as a failsafe condition; outputs = `ESTOP_PATTERN` (same as `SAFE_PATTERN`); recovery also needs a stable heartbeat | `ESTOP_PATTERN` |
| `alarm_force` | same signal as `failsafe_active` | edit RTL |

## Ports

| Port | Dir | Description |
|---|---|---|
| `clk` | in | single clock for everything (100 MHz FCLK_CLK0 in Task 1) |
| `rst_n` | in | active-low; asynchronous assert, synchronised release (2-FF) |
| `heartbeat` | in | Linux toggles at least every 2 s; both edges count; 2-FF synchroniser |
| `relay_in[N-1:0]` | in | from AXI GPIO (same clock domain, no synchroniser) |
| `estop_ok` | in | 1 = e-stop healthy; 2-FF synchroniser; power-up value is "not ok" |
| `relay_out[N-1:0]` | out | registered; `relay_in` in normal mode, forced pattern in failsafe |
| `failsafe_active` | out | high while in failsafe or while `estop_ok` is low |
| `alarm_force` | out | same as `failsafe_active` (the ALARM bit in the pattern is ON whenever it is high) |

## Parameters

| Parameter | Default | Meaning |
|---|---|---|
| `N` | 24 | number of relay outputs |
| `CLK_HZ` | 100_000_000 | clock frequency; must be ≥ 1000 (the 1 ms tick is `CLK_HZ/1000` cycles) |
| `TIMEOUT_MS` | 10_000 | time without a heartbeat edge before failsafe |
| `HB_MAX_GAP_MS` | 3_000 | largest edge-to-edge gap still counted as alive (Linux period is ≤ 2 s, so 3 s leaves margin) |
| `RECOVER_MS` | 5_000 | time the heartbeat must stay alive before leaving failsafe |
| `MIN_EDGES` | 3 | minimum edges inside that window (values < 1 are treated as 1) |
| `SAFE_PATTERN` | `24'h0100FF` | complete output vector in failsafe |
| `ESTOP_PATTERN` | `24'h0100FF` | complete output vector while `estop_ok` is low |
| `START_IN_FAILSAFE` | 1 | 1 = failsafe after reset; 0 = start normal (outputs follow `relay_in` right away) |

Timeouts are parameters only (no runtime register). To make them software-adjustable, add ports for the three ms values and use them in place of the parameters in `failsafe.v`.

Resolution is 1 ms; the actual timeout is `TIMEOUT_MS` minus up to 1 ms.

## Recovery rule

Failsafe is left only when all of these hold at the same time:
1. `estop_ok` is high;
2. the time since the last heartbeat edge is below `HB_MAX_GAP_MS`;
3. `rec_ms ≥ RECOVER_MS` (time spent meeting 1 and 2 without interruption);
4. at least `MIN_EDGES` heartbeat edges were seen during that time.

If 1 or 2 is violated the window restarts from zero. A single edge after a long silence therefore never recovers the system, and the edge that ends a long silence is not counted itself.

With a 2 s heartbeat, recovery takes about 6 s (3 edges after the first); with a 1 s heartbeat, about 5 s.

## Timing diagram (text, not to scale)

```
heartbeat   __|‾|_|‾|_|‾|_|‾|_|‾|_|‾|_ . . . . . . . . . . . . . . . . . _|‾|_|‾|_|‾|_|‾|_|‾|_|‾|_|‾|_
              ^ edges, <= 2 s apart      ^ last edge
                                         |<------ TIMEOUT_MS (10 s) ------>|
gap_ms      ..0.1.0.1.0.1.0.1.0.1.0......1 2 3 ........................ 10000   0  ...0.1.2.0.1.2.0
failsafe_active
            ____________________________________________________________|‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾|______
relay_out   <---- follows relay_in ------------------------------------->|<------- SAFE_PATTERN ----------->|<-- relay_in
alarm_force ____________________________________________________________|‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾|______
                                                                         |        heartbeat resumes: window  |
                                                                         |        (gap < HB_MAX_GAP_MS,      |
                                                                         |         >= MIN_EDGES)             |
                                                                         |<-------- RECOVER_MS (5 s) ------->|
```

Interrupted recovery:

```
heartbeat   |‾|_|‾|_|‾|_ . . . . . . . . . |‾|_|‾|_|‾|_|‾|_|‾|_|‾|_
            |<- 3 s ->|  gap > HB_MAX_GAP_MS
rec_ms      0 ........ 2.5 s -> reset to 0 ->  0 ........ 5 s
failsafe    ‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾|____ normal
```

E-stop:

```
estop_ok    ‾‾‾‾‾‾‾‾‾‾|______________|‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾
relay_out   relay_in  | ESTOP_PATTERN| SAFE_PATTERN ... (until recovery) ... | relay_in
failsafe    ______________|‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾|______
```

Latency: `estop_ok`/`heartbeat` → 2 cycles (synchroniser) → 1 cycle (output register). All sequential logic is in one clock domain with no latches and no combinational loops; the only asynchronous inputs are `rst_n`, `heartbeat` and `estop_ok`, each through a 2-FF synchroniser.

## Simulation (Vivado xsim, Windows)

The testbench scales time (100 kHz clock, timeout 100 ms, recovery 50 ms) and checks 8 scenarios: reset state, early recovery blocked, recovery, pass-through, timeout, lone edge, interrupted recovery window, e-stop, async reset. It prints `TB PASS` or `TB FAIL (n errors)`.

```bat
call C:\Xilinx\Vivado\2023.2\settings64.bat
cd /d C:\fs\vivado\sim

xvlog ..\rtl\failsafe.v failsafe_tb.v
xelab -debug typical failsafe_tb -s tb_snap
xsim tb_snap -runall
```

Waveforms: `xsim tb_snap -gui`, then `add_wave /failsafe_tb/*` and `run all`.

## Integration with the Task 1 block design

Task 1's `build.tcl` assumed the placeholder module (`heartbeat_in`, `relay_override_out`, `rstn`) and did the relay gating outside. For this module, the following must change in `build.tcl`:
- set `FAILSAFE_SRC` to `vivado/rtl/failsafe.v`;
- connect `axi_gpio_out/gpio_io_o` → `relay_in`, `relay_out` → port `relay_out[23:0]` (remove the external gating, i.e. `GATE_RELAYS 0`), `heartbeat` ← `axi_gpio_hb` bit, `rst_n` ← `peripheral_aresetn`;
- add an `estop_ok` input port (with a `pins.xdc` entry) and drive `axi_gpio_hb/gpio2_io_i` from `failsafe_active`.

## Not verified

- **Not simulated:** no simulator was available while writing this, so neither the RTL nor the testbench has been compiled or run. Run the commands above and fix any syntax or check failures.
- Not synthesised, so no timing or resource numbers. (The design is small: about five 32-bit counters/registers, one N-bit register and a few comparators.)
- Pattern mapping, estop handling and power-up behaviour: see the table at the top.
- A heartbeat that toggles by itself (stuck oscillator, runaway script) is accepted as alive. Detecting a frozen application that keeps toggling needs a challenge-response or a minimum edge spacing.
