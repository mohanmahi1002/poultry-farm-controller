// Poultry Shed Controller PL failsafe.
//
// HOLD_RESET_VALUE deliberately defaults to an UNCONFIGURED X sentinel.
// The Vivado build is blocked until the owner confirms EB/GEN contactor output
// polarity from the schematic and supplies OWNER_CONFIRMED_HOLD_RESET_VALUE.
// Do not guess this value. FPGA reset cannot recover a physical "last value"
// that was never latched; external interlocks remain mandatory.
//
// Heartbeat recovery is intentionally conservative: after failsafe, normal
// outputs are released only after RECOVERY_EDGES transitions have occurred,
// no transition gap exceeded RECOVERY_MAX_GAP_S, and at least
// RECOVERY_MIN_STABLE_S have elapsed since the first recovery edge.
`timescale 1ns/1ps
module poultry_failsafe #(
    parameter integer CLK_HZ = 100_000_000,
    parameter integer TIMEOUT_S = 10,
    parameter integer RECOVERY_EDGES = 3,
    parameter integer RECOVERY_MAX_GAP_S = 3,
    parameter integer RECOVERY_MIN_STABLE_S = 5,
    parameter [31:0] FORCE_MASK  = 32'hF97F_FFFF,
    parameter [31:0] FORCE_VALUE = 32'h0003_00FF,
    parameter [31:0] HOLD_MASK = 32'h0680_0000,
    parameter [31:0] HOLD_RESET_VALUE = 32'hXXXX_XXXX
) (
    input  wire        clk,
    input  wire        rstn,
    input  wire        heartbeat_in,
    input  wire        estop_ok,
    input  wire [31:0] relay_in,
    output wire [31:0] relay_out,
    output reg         failsafe_active,
    output wire        alarm_force
);
    localparam integer TIMEOUT_CYCLES = CLK_HZ * TIMEOUT_S;
    localparam integer RECOVERY_MAX_GAP_CYCLES = CLK_HZ * RECOVERY_MAX_GAP_S;
    localparam integer RECOVERY_MIN_STABLE_CYCLES = CLK_HZ * RECOVERY_MIN_STABLE_S;
    localparam integer TIMEOUT_W = (TIMEOUT_CYCLES < 2) ? 1 : $clog2(TIMEOUT_CYCLES + 1);
    localparam integer GAP_W = (RECOVERY_MAX_GAP_CYCLES < 2) ? 1 : $clog2(RECOVERY_MAX_GAP_CYCLES + 1);
    localparam integer STABLE_W = (RECOVERY_MIN_STABLE_CYCLES < 2) ? 1 : $clog2(RECOVERY_MIN_STABLE_CYCLES + 1);
    localparam integer EDGE_W = (RECOVERY_EDGES < 2) ? 1 : $clog2(RECOVERY_EDGES + 1);

    reg [1:0] hb_sync;
    reg hb_prev;
    reg [TIMEOUT_W-1:0] hb_count;
    reg [GAP_W-1:0] recovery_gap_count;
    reg [STABLE_W-1:0] recovery_stable_count;
    reg [EDGE_W-1:0] recovery_edge_count;
    reg [31:0] last_hold_value;
    reg hold_valid;

    wire hb_edge = hb_sync[1] ^ hb_prev;
    wire [31:0] held_bits = hold_valid ? last_hold_value : (HOLD_RESET_VALUE & HOLD_MASK);
    wire [31:0] forced_bits = (relay_in & ~FORCE_MASK) | (FORCE_VALUE & FORCE_MASK);
    wire [31:0] safe_bits = (forced_bits & ~HOLD_MASK) | (held_bits & HOLD_MASK);

    assign relay_out = failsafe_active ? safe_bits : relay_in;
    // The safety/alarm path is also exposed independently for the PL top level.
    assign alarm_force = failsafe_active | ~estop_ok;

    always @(posedge clk) begin
        if (!rstn) begin
            hb_sync <= 2'b00;
            hb_prev <= 1'b0;
            hb_count <= {TIMEOUT_W{1'b0}};
            recovery_gap_count <= {GAP_W{1'b0}};
            recovery_stable_count <= {STABLE_W{1'b0}};
            recovery_edge_count <= {EDGE_W{1'b0}};
            failsafe_active <= 1'b1;
            last_hold_value <= HOLD_RESET_VALUE & HOLD_MASK;
            hold_valid <= 1'b0;
        end else begin
            hb_sync <= {hb_sync[0], heartbeat_in};
            hb_prev <= hb_sync[1];

            // An unhealthy e-stop loop always re-enters failsafe and cancels
            // heartbeat recovery. Actual emergency power isolation remains an
            // external, hard-wired safety function.
            if (!estop_ok) begin
                failsafe_active <= 1'b1;
                hb_count <= {TIMEOUT_W{1'b0}};
                recovery_gap_count <= {GAP_W{1'b0}};
                recovery_stable_count <= {STABLE_W{1'b0}};
                recovery_edge_count <= {EDGE_W{1'b0}};
            end else if (hb_edge) begin
                hb_count <= {TIMEOUT_W{1'b0}};
                if (failsafe_active) begin
                    if ((recovery_edge_count == 0) ||
                        (recovery_gap_count > RECOVERY_MAX_GAP_CYCLES)) begin
                        // First edge of a new stable recovery window.
                        recovery_edge_count <= {{(EDGE_W-1){1'b0}}, 1'b1};
                        recovery_gap_count <= {GAP_W{1'b0}};
                        recovery_stable_count <= {STABLE_W{1'b0}};
                    end else begin
                        recovery_gap_count <= {GAP_W{1'b0}};
                        if (recovery_edge_count < RECOVERY_EDGES)
                            recovery_edge_count <= recovery_edge_count + 1'b1;
                        if ((recovery_edge_count + 1'b1 >= RECOVERY_EDGES) &&
                            (recovery_stable_count >= RECOVERY_MIN_STABLE_CYCLES)) begin
                            failsafe_active <= 1'b0;
                            recovery_edge_count <= {EDGE_W{1'b0}};
                            recovery_stable_count <= {STABLE_W{1'b0}};
                            last_hold_value <= relay_in & HOLD_MASK;
                            hold_valid <= 1'b1;
                        end
                    end
                end else begin
                    // Healthy operation: refresh the timeout and hold latch.
                    last_hold_value <= relay_in & HOLD_MASK;
                    hold_valid <= 1'b1;
                end
            end else if (failsafe_active) begin
                if (recovery_edge_count != 0) begin
                    if (recovery_gap_count >= RECOVERY_MAX_GAP_CYCLES) begin
                        recovery_edge_count <= {EDGE_W{1'b0}};
                        recovery_gap_count <= {GAP_W{1'b0}};
                        recovery_stable_count <= {STABLE_W{1'b0}};
                    end else begin
                        recovery_gap_count <= recovery_gap_count + 1'b1;
                        if (recovery_stable_count < RECOVERY_MIN_STABLE_CYCLES)
                            recovery_stable_count <= recovery_stable_count + 1'b1;
                    end
                end
            end else begin
                if (hb_count >= TIMEOUT_CYCLES - 1) begin
                    failsafe_active <= 1'b1;
                    hb_count <= hb_count;
                    recovery_gap_count <= {GAP_W{1'b0}};
                    recovery_stable_count <= {STABLE_W{1'b0}};
                    recovery_edge_count <= {EDGE_W{1'b0}};
                end else begin
                    hb_count <= hb_count + 1'b1;
                    last_hold_value <= relay_in & HOLD_MASK;
                    hold_valid <= 1'b1;
                end
            end
        end
    end

    initial begin
        if (CLK_HZ <= 0 || TIMEOUT_S <= 0)
            $error("CLK_HZ and TIMEOUT_S must be positive");
        if (RECOVERY_EDGES < 2 || RECOVERY_MAX_GAP_S <= 0 || RECOVERY_MIN_STABLE_S <= 0)
            $error("heartbeat recovery parameters must be positive (at least 2 edges)");
        if ((FORCE_MASK & HOLD_MASK) != 0)
            $error("FORCE_MASK and HOLD_MASK must not overlap");
        if ((^HOLD_RESET_VALUE) === 1'bx)
            $error("HOLD_RESET_VALUE is unconfigured: confirm contactor polarity and set the parameter");
    end
endmodule
