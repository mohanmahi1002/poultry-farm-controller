// =============================================================================
// failsafe_tb.v -- self-checking testbench for failsafe.v (xsim / Verilog-2001)
// Time is scaled: CLK_HZ = 100 kHz (10 us clock), timeouts in the 10s of ms.
//   TIMEOUT_MS=100  HB_MAX_GAP_MS=30  RECOVER_MS=50  MIN_EDGES=3
// Prints "TB PASS" or "TB FAIL (n errors)". Total simulated time ~0.9 s.
// =============================================================================
`timescale 1ns/1ps

module failsafe_tb;
    localparam integer N          = 24;
    localparam integer CLK_HZ     = 100_000;
    localparam integer CLK_PERIOD = 10_000;        // ns  (1e9 / CLK_HZ)
    localparam integer MS         = 1_000_000;     // ns per ms
    localparam [N-1:0] SAFE       = 24'h0100FF;
    localparam [N-1:0] ESTOP_PAT  = 24'h010000;    // different on purpose, to test the path

    reg              clk = 1'b0;
    reg              rst_n = 1'b1;   // dropped after 3 clocks so the DUT sees a real falling edge
    reg              heartbeat = 1'b0;
    reg              estop_ok = 1'b1;
    reg  [N-1:0]     relay_in = {N{1'b0}};
    wire [N-1:0]     relay_out;
    wire             failsafe_active;
    wire             alarm_force;

    failsafe #(
        .N(N), .CLK_HZ(CLK_HZ),
        .TIMEOUT_MS(100), .HB_MAX_GAP_MS(30), .RECOVER_MS(50), .MIN_EDGES(3),
        .SAFE_PATTERN(SAFE), .ESTOP_PATTERN(ESTOP_PAT), .START_IN_FAILSAFE(1)
    ) dut (
        .clk(clk), .rst_n(rst_n), .heartbeat(heartbeat), .relay_in(relay_in),
        .estop_ok(estop_ok), .relay_out(relay_out),
        .failsafe_active(failsafe_active), .alarm_force(alarm_force)
    );

    always #(CLK_PERIOD/2) clk = ~clk;

    // heartbeat generator: toggles every 10 ms while hb_en = 1
    reg hb_en = 1'b0;
    always begin
        #(10*MS);
        if (hb_en) heartbeat = ~heartbeat;
    end

    integer errors = 0;
    task check(input cond, input [8*48-1:0] msg);
        begin
            if (!cond) begin
                errors = errors + 1;
                $display("[%0t ns] CHECK FAILED: %0s", $time, msg);
            end
        end
    endtask

    task wait_ms(input integer n);
        begin #(n*MS); end
    endtask

    task wait_clk(input integer n);
        begin repeat (n) @(posedge clk); #100; end
    endtask

    initial begin
        // ---- 1. reset: failsafe pattern immediately ------------------------
        wait_clk(3);
        rst_n = 1'b0;
        wait_clk(5);
        check(failsafe_active === 1'b1,      "reset: failsafe_active");
        check(relay_out       === SAFE,      "reset: relay_out = SAFE");
        rst_n = 1'b1;
        wait_clk(10);
        check(failsafe_active === 1'b1,      "post-reset w/o heartbeat: still failsafe");

        // ---- 2. heartbeat starts: must NOT recover early, then recovers -----
        relay_in = 24'hA5A5A5;
        hb_en = 1'b1;
        wait_ms(20);
        check(failsafe_active === 1'b1,      "recovery not before RECOVER_MS");
        check(relay_out       === SAFE,      "still SAFE during recovery");
        wait_ms(120);
        check(failsafe_active === 1'b0,      "recovered after stable heartbeat");
        check(alarm_force     === 1'b0,      "alarm_force low in normal");
        check(relay_out       === relay_in,  "normal: relay_out follows relay_in");

        // ---- 3. pass-through of changing input -------------------------------
        relay_in = 24'h123456;
        wait_clk(5);
        check(relay_out === 24'h123456,      "pass-through update");

        // ---- 4. heartbeat stops: timeout at 100 ms ---------------------------
        hb_en = 1'b0;
        heartbeat = ~heartbeat;                       // last edge = now
        wait_ms(90);
        check(failsafe_active === 1'b0,      "no failsafe before TIMEOUT_MS");
        check(relay_out === 24'h123456,      "outputs unchanged before timeout");
        wait_ms(20);                                   // 110 ms after last edge
        check(failsafe_active === 1'b1,      "failsafe after TIMEOUT_MS");
        check(alarm_force     === 1'b1,      "alarm_force asserted");
        check(relay_out       === SAFE,      "relay_out = SAFE pattern");
        check(relay_out[16]   === 1'b1,      "ALARM bit on");
        check((relay_out & ~SAFE) === 24'h0, "heater/feed/gen/contactor bits off");

        // ---- 5. a lone edge must not recover --------------------------------
        heartbeat = ~heartbeat;
        wait_ms(120);
        check(failsafe_active === 1'b1,      "single edge does not recover");

        // ---- 6. interrupted recovery window restarts -------------------------
        hb_en = 1'b1;
        wait_ms(35);                                   // < RECOVER_MS
        hb_en = 1'b0;
        wait_ms(45);                                   // gap > HB_MAX_GAP_MS
        check(failsafe_active === 1'b1,      "interrupted heartbeat: still failsafe");
        hb_en = 1'b1;
        wait_ms(30);
        check(failsafe_active === 1'b1,      "window restarted: not recovered at +30 ms");
        wait_ms(120);
        check(failsafe_active === 1'b0,      "recovered after clean window");
        check(relay_out === relay_in,        "normal again");

        // ---- 7. e-stop ------------------------------------------------------
        relay_in = 24'hFFFFFF;
        wait_clk(5);
        check(relay_out === 24'hFFFFFF,      "all outputs follow input before estop");
        estop_ok = 1'b0;
        wait_clk(8);
        check(failsafe_active === 1'b1,      "estop low -> failsafe_active");
        check(relay_out === ESTOP_PAT,       "estop pattern applied");
        estop_ok = 1'b1;                               // heartbeat still running
        wait_ms(30);
        check(failsafe_active === 1'b1,      "estop released: still held for recovery");
        check(relay_out === SAFE,            "SAFE pattern after estop release");
        wait_ms(120);
        check(failsafe_active === 1'b0,      "recovered after estop + stable heartbeat");
        check(relay_out === relay_in,        "normal after estop recovery");

        // ---- 8. asynchronous reset in normal operation -----------------------
        #(1234);                                       // not clock aligned
        rst_n = 1'b0;
        #(100);
        check(relay_out === SAFE,            "async reset forces SAFE immediately");
        rst_n = 1'b1;
        wait_ms(150);
        check(failsafe_active === 1'b0,      "recovers after reset with heartbeat");

        hb_en = 1'b0;
        if (errors == 0) $display("TB PASS");
        else             $display("TB FAIL (%0d errors)", errors);
        $finish;
    end
endmodule
