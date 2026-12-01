// =============================================================================
// PLACEHOLDER - NOT THE TASK 2 FAILSAFE. Exists only so vivado/build.tcl can run.
// Replace with the real module (and update FS_PORT_* in build.tcl) before hardware use.
// Behaviour: any edge on heartbeat_in re-arms a timeout; when it expires,
// relay_override_out = 1 until reset or until the heartbeat toggles again.
// =============================================================================
module failsafe #(
    parameter integer TIMEOUT_CYCLES = 100_000_000  // 1 s at 100 MHz
)(
    input  wire clk,
    input  wire rstn,
    input  wire heartbeat_in,
    output reg  relay_override_out
);
    reg [1:0] hb_sync;
    reg       hb_prev;
    reg [31:0] cnt;
    wire hb_edge = (hb_sync[1] ^ hb_prev);

    always @(posedge clk) begin
        if (!rstn) begin
            hb_sync <= 2'b00; hb_prev <= 1'b0; cnt <= 32'd0;
            relay_override_out <= 1'b1;   // safe state until first heartbeat
        end else begin
            hb_sync <= {hb_sync[0], heartbeat_in};
            hb_prev <= hb_sync[1];
            if (hb_edge) begin
                cnt <= 32'd0;
                relay_override_out <= 1'b0;
            end else if (cnt >= TIMEOUT_CYCLES) begin
                relay_override_out <= 1'b1;
            end else begin
                cnt <= cnt + 1'b1;
            end
        end
    end
endmodule
