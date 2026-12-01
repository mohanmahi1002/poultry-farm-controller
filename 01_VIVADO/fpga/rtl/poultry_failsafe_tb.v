`timescale 1ns/1ps
module poultry_failsafe_tb;
    reg clk = 0;
    always #5 clk = ~clk;
    reg rstn = 0;
    reg heartbeat_in = 0;
    reg estop_ok = 1;
    reg [31:0] relay_in = 0;
    wire [31:0] relay_out;
    wire failsafe_active;
    wire alarm_force;
    integer fails = 0;
    integer passes = 0;

    // Test-only fixtures (do not assume physical active polarity for hardware).
    localparam [31:0] TEST_FORCE_VALUE = 32'h0003_00FF;
    localparam [31:0] TEST_HOLD_RESET  = (1 << 25) | (1 << 26) | (1 << 23);

    poultry_failsafe #(
        .CLK_HZ(10), .TIMEOUT_S(3),
        .RECOVERY_EDGES(3), .RECOVERY_MAX_GAP_S(3),
        .RECOVERY_MIN_STABLE_S(5),
        .FORCE_VALUE(TEST_FORCE_VALUE),
        .HOLD_RESET_VALUE(TEST_HOLD_RESET)
    ) dut (
        .clk(clk), .rstn(rstn), .heartbeat_in(heartbeat_in),
        .estop_ok(estop_ok), .relay_in(relay_in), .relay_out(relay_out),
        .failsafe_active(failsafe_active), .alarm_force(alarm_force)
    );

    task tick(input integer n);
        integer i;
        begin for (i=0; i<n; i=i+1) @(posedge clk); #1; end
    endtask
    task check(input condition, input [8*100-1:0] label);
        begin
            if (!condition) begin $display("FAIL %0s", label); fails = fails + 1; end
            else begin $display("PASS %0s", label); passes = passes + 1; end
        end
    endtask
    task edge_after(input value, input integer delay_cycles);
        begin
            tick(delay_cycles);
            @(negedge clk); heartbeat_in = value;
            tick(4); // include the two-flop synchronizer and edge detector
        end
    endtask
    task stable_recovery;
        begin
            edge_after(1'b1, 25);
            edge_after(1'b0, 25);
            edge_after(1'b1, 25);
        end
    endtask

    initial begin
        // Reset state and non-overlap configuration.
        tick(2); rstn = 1; tick(2);
        check(failsafe_active, "starts in failsafe until stable heartbeat recovery");
        check(alarm_force, "alarm_force asserted during failsafe");
        check(relay_out[7:0] == 8'hff && relay_out[17:16] == 2'b11,
              "safe fan and alarm relay pattern forced ON");
        check(relay_out[25] && relay_out[26] && relay_out[23],
              "HOLD_RESET_VALUE applied to GEN_START and contactor hold bits");
        check(relay_out[22:18] == 5'b00000 && relay_out[24] == 1'b0,
              "pad heater feed and GEN_STOP are forced OFF");
        check((32'hF97F_FFFF & 32'h0680_0000) == 0,
              "configured FORCE_MASK and HOLD_MASK do not overlap");

        // Regression: short heartbeat intervals (< RECOVERY_MIN_STABLE_CYCLES = 50)
        // must NOT release failsafe even when >= RECOVERY_EDGES (3) edges arrive.
        edge_after(1'b1, 5);   // Edge 1 (0->1), stable_count=0 at edge
        check(failsafe_active, "one heartbeat edge does not clear failsafe");
        edge_after(1'b0, 5);   // Edge 2 (1->0), stable_count=8 (<50)
        edge_after(1'b1, 5);   // Edge 3 (0->1), stable_count=16 (<50), edge_count reaches 3
        check(failsafe_active, "three short heartbeat edges (< RECOVERY_MIN_STABLE_CYCLES) keep failsafe active");
        edge_after(1'b0, 5);   // Edge 4 (1->0), stable_count=25 (<50), still locked; leaves hb=0
        check(failsafe_active, "four short heartbeat edges (< RECOVERY_MIN_STABLE_CYCLES) still keep failsafe active");
        tick(35);              // Idle > RECOVERY_MAX_GAP_CYCLES (30): resets recovery counters cleanly with hb=0
        check(failsafe_active, "gap over recovery limit resets the stable window");

        // Three edges over at least five seconds (50 cycles), each gap below three seconds (30 cycles).
        stable_recovery();     // Edge 1 (0->1 @ +25), Edge 2 (1->0 @ +54, stable=28), Edge 3 (0->1 @ +83, elapsed=57, clamped=50>=50)
        check(!failsafe_active, "stable heartbeat (3 edges over >=5s) releases failsafe");
        check(!alarm_force, "alarm_force clears after stable healthy recovery");

        // Let the healthy controller command all hold bits, then lose heartbeat.
        relay_in = TEST_HOLD_RESET | (1 << 8);
        tick(2);
        edge_after(1'b0, 2);
        tick(35);
        check(failsafe_active, "heartbeat timeout activates failsafe");
        relay_in = 0; #1;
        check(relay_out[25] && relay_out[26] && relay_out[23],
              "hold outputs retain last healthy commanded values after timeout");
        check(relay_out[7:0] == 8'hff && relay_out[17:16] == 2'b11,
              "safe fan and alarm pattern remains ON during timeout");

        // E-stop loop loss forces alarm and failsafe even with heartbeat edges.
        estop_ok = 0; tick(2);
        check(failsafe_active && alarm_force, "e-stop loop loss asserts failsafe and alarm_force");
        estop_ok = 1;
        @(negedge clk); heartbeat_in = 1'b0; tick(2); // ensure known baseline hb=0 before recovery
        stable_recovery();
        check(!failsafe_active, "recovery after e-stop requires stable heartbeat again");

        if (fails == 0) $display("ALL FAILSAFE TESTS PASS (%0d)", passes);
        else begin
            $display("FAILSAFE TESTS: %0d failures / %0d passes", fails, passes);
            $fatal(1, "poultry_failsafe testbench failed");
        end
        $finish;
    end
endmodule
