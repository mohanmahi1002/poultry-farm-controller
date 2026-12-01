// =============================================================================
// failsafe.v  --  PL hardware safety net (single clock domain, Verilog-2001)
//
// !!! ALL DEFAULTS BELOW (output bit mapping, safe pattern, timeouts, estop
// !!! behaviour) ARE ASSUMPTIONS. The Shared Contract was not available.
// !!! THE USER MUST CONFIRM THEM BEFORE THIS CONTROLS REAL EQUIPMENT.
//
// Behaviour
//   normal   : relay_out = relay_in (registered, 1 clk latency)
//   failsafe : entered when no heartbeat edge for TIMEOUT_MS, when estop_ok is
//              low, or out of reset (START_IN_FAILSAFE=1).
//              relay_out = SAFE_PATTERN (ESTOP_PATTERN while estop_ok is low)
//   recovery : only after the heartbeat has been "stable":
//                - estop_ok high, and
//                - continuously for RECOVER_MS no gap between edges longer than
//                  HB_MAX_GAP_MS, and
//                - at least MIN_EDGES edges seen in that window.
//              Any gap > HB_MAX_GAP_MS (or estop low) restarts the window.
//
// Default output mapping (ASSUMED, N = 24, matches Task 1 GPIO width):
//   bits [15:0]  = fans F01..F16 (bit0 = F01 ... bit15 = F16)
//   bit  16      = ALARM_RELAY
//   bits [23:17] = heater / feed / generator / contactor / other  -> OFF
// Default SAFE_PATTERN = 24'h0100FF : F01..F08 ON, ALARM ON, everything else OFF.
//
// Parameters
//   N                  number of relay outputs                       (24)
//   CLK_HZ             clk frequency in Hz, must be >= 1000          (100_000_000)
//   TIMEOUT_MS         no-edge time before failsafe                  (10_000)
//   HB_MAX_GAP_MS      max edge-to-edge gap that counts as "alive"   (3_000)
//   RECOVER_MS         required stable time before leaving failsafe  (5_000)
//   MIN_EDGES          min edges inside the recovery window (>=1)    (3)
//   SAFE_PATTERN       full N-bit output value in failsafe           (24'h0100FF)
//   ESTOP_PATTERN      full N-bit output value while estop_ok = 0    (= SAFE_PATTERN)
//   START_IN_FAILSAFE  1 = failsafe after reset until heartbeat OK   (1)
//
// Both heartbeat edges (rising and falling) count. A heartbeat that toggles
// by itself (stuck oscillator) is NOT detected; only a missing edge is.
// =============================================================================
`timescale 1ns/1ps

module failsafe #(
    parameter integer N                 = 24,
    parameter integer CLK_HZ            = 100_000_000,
    parameter integer TIMEOUT_MS        = 10_000,
    parameter integer HB_MAX_GAP_MS     = 3_000,
    parameter integer RECOVER_MS        = 5_000,
    parameter integer MIN_EDGES         = 3,
    parameter [N-1:0] SAFE_PATTERN      = 24'h0100FF,
    parameter [N-1:0] ESTOP_PATTERN     = 24'h0100FF,
    parameter integer START_IN_FAILSAFE = 1
)(
    input  wire           clk,
    input  wire           rst_n,            // async assert, synchronised release
    input  wire           heartbeat,        // Linux toggles at least every 2 s
    input  wire [N-1:0]   relay_in,         // from AXI GPIO (same clock domain)
    input  wire           estop_ok,         // 1 = e-stop healthy
    output reg  [N-1:0]   relay_out,
    output wire           failsafe_active,
    output wire           alarm_force
);

    localparam [31:0] TICK_LAST = (CLK_HZ / 1000) - 1;   // clk cycles per ms - 1
    localparam [7:0]  EDGES_REQ = (MIN_EDGES < 1) ? 1 : MIN_EDGES;
    localparam [N-1:0] RST_OUT  = (START_IN_FAILSAFE != 0) ? SAFE_PATTERN : {N{1'b0}};

    // ---------------- synchronisers (2-FF) -----------------------------------
    (* ASYNC_REG = "TRUE" *) reg [1:0] rst_sync = 2'b00;
    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) rst_sync <= 2'b00;
        else        rst_sync <= {rst_sync[0], 1'b1};
    end
    wire rst_s_n = rst_sync[1];

    (* ASYNC_REG = "TRUE" *) reg [1:0] hb_s    = 2'b00;
    (* ASYNC_REG = "TRUE" *) reg [1:0] estop_s = 2'b00;   // power-up = "not ok" (safe)
    reg hb_prev = 1'b0;
    always @(posedge clk) begin
        hb_s    <= {hb_s[0], heartbeat};
        estop_s <= {estop_s[0], estop_ok};
        hb_prev <= hb_s[1];
    end
    wire hb_edge   = hb_s[1] ^ hb_prev;
    wire estop_bad = ~estop_s[1];

    // ---------------- 1 ms tick ----------------------------------------------
    reg [31:0] tick_cnt;
    wire       tick = (tick_cnt == TICK_LAST);
    always @(posedge clk or negedge rst_s_n) begin
        if (!rst_s_n)   tick_cnt <= 32'd0;
        else if (tick)  tick_cnt <= 32'd0;
        else            tick_cnt <= tick_cnt + 32'd1;
    end

    // ---------------- time since last heartbeat edge (ms, saturating) --------
    reg [31:0] gap_ms;
    always @(posedge clk or negedge rst_s_n) begin
        if (!rst_s_n)                                gap_ms <= 32'd0;
        else if (hb_edge)                            gap_ms <= 32'd0;
        else if (tick && (gap_ms != 32'hFFFFFFFF))   gap_ms <= gap_ms + 32'd1;
    end
    wire hb_alive    = (gap_ms <  HB_MAX_GAP_MS);
    wire timeout_hit = (gap_ms >= TIMEOUT_MS);

    // ---------------- failsafe state + recovery window -----------------------
    reg        fs_active;
    reg [31:0] rec_ms;
    reg [7:0]  edge_cnt;
    always @(posedge clk or negedge rst_s_n) begin
        if (!rst_s_n) begin
            fs_active <= (START_IN_FAILSAFE != 0);
            rec_ms    <= 32'd0;
            edge_cnt  <= 8'd0;
        end else if (!fs_active) begin
            rec_ms    <= 32'd0;
            edge_cnt  <= 8'd0;
            if (timeout_hit || estop_bad) fs_active <= 1'b1;
        end else begin
            if (estop_bad || !hb_alive) begin
                rec_ms   <= 32'd0;            // window restarts
                edge_cnt <= 8'd0;
            end else begin
                if (tick    && (rec_ms   != 32'hFFFFFFFF)) rec_ms   <= rec_ms + 32'd1;
                if (hb_edge && (edge_cnt != 8'hFF))        edge_cnt <= edge_cnt + 8'd1;
            end
            if (!estop_bad && hb_alive && (rec_ms >= RECOVER_MS) && (edge_cnt >= EDGES_REQ))
                fs_active <= 1'b0;
        end
    end

    // ---------------- outputs -------------------------------------------------
    always @(posedge clk or negedge rst_s_n) begin
        if (!rst_s_n)        relay_out <= RST_OUT;
        else if (estop_bad)  relay_out <= ESTOP_PATTERN;
        else if (fs_active)  relay_out <= SAFE_PATTERN;
        else                 relay_out <= relay_in;
    end

    assign failsafe_active = fs_active | estop_bad;
    assign alarm_force     = fs_active | estop_bad;

endmodule
