// tb_gsr_features.sv
// Ishita Raje and Kathy Guo
// E155 MicroPs Final Project, Fall 2026
//
// Tests gsr_features with CAL_SHIFT = 2 (4 cal samples) and the default SLOPE_TH = 8.
// Plan: calibrate to baseline 1000, flat sample (delta 8), step to 1208 (SCR, amp 200),
// slow drift (no SCR), bump 1212 -> 1292 (SCR, amp 80, count 2).
`timescale 1ns/1ps
module tb_gsr_features;
    logic clk = 0;
    always #5 clk = ~clk;   // period doesn't matter, everything moves on in_valid

    logic               rst_n = 0, cal = 0, in_valid = 0;
    logic signed [15:0] filtered = 0;
    logic signed [15:0] baseline, delta;
    logic               scr_active;
    logic        [7:0]  scr_count;
    logic        [15:0] scr_amp;

    integer errors = 0;

    gsr_features #(.CAL_SHIFT(2)) dut (
        .clk, .rst_n, .cal, .in_valid, .filtered,
        .baseline, .delta, .scr_active, .scr_count, .scr_amp
    );

    initial begin
        $dumpfile("tb_gsr_features.vcd");
        $dumpvars(0, tb_gsr_features);

        #20; rst_n = 1; cal = 1; #10;

        // calibration: 4 samples averaging to 1000
        filtered = 16'sd992;  in_valid = 1; #10; in_valid = 0; #30;
        filtered = 16'sd1000; in_valid = 1; #10; in_valid = 0; #30;
        filtered = 16'sd1000; in_valid = 1; #10; in_valid = 0; #30;
        filtered = 16'sd1008; in_valid = 1; #10; in_valid = 0; #30;

        if (baseline !== 16'sd1000) begin
            errors = errors + 1;
            $display("FAIL: baseline = %0d, expected 1000", baseline);
        end
        if (scr_count !== 8'd0) begin
            errors = errors + 1;
            $display("FAIL: scr_count = %0d during cal, expected 0", scr_count);
        end

        cal = 0; #10;

        // flat sample: delta only
        filtered = 16'sd1008; in_valid = 1; #10; in_valid = 0; #30;
        if (delta !== 16'sd8) begin
            errors = errors + 1;
            $display("FAIL: delta = %0d, expected 8", delta);
        end

        // step 1008 -> 1208 starts an SCR
        filtered = 16'sd1208; in_valid = 1; #10; in_valid = 0; #30;
        if (delta !== 16'sd208) begin
            errors = errors + 1;
            $display("FAIL: delta = %0d after step, expected 208", delta);
        end
        if (scr_active !== 1'b1) begin
            errors = errors + 1;
            $display("FAIL: scr_active = %b after step, expected 1", scr_active);
        end

        filtered = 16'sd1208; in_valid = 1; #10; in_valid = 0; #30; // slope 0 -> PEAK
        filtered = 16'sd1208; in_valid = 1; #10; in_valid = 0; #30; // PEAK latches result

        if (scr_amp !== 16'd200) begin
            errors = errors + 1;
            $display("FAIL: scr_amp = %0d for step, expected 200", scr_amp);
        end
        if (scr_count !== 8'd1) begin
            errors = errors + 1;
            $display("FAIL: scr_count = %0d after step, expected 1", scr_count);
        end
        if (scr_active !== 1'b0) begin
            errors = errors + 1;
            $display("FAIL: scr_active = %b back in idle, expected 0", scr_active);
        end

        // slow drift: slope 4 is under the threshold
        filtered = 16'sd1212; in_valid = 1; #10; in_valid = 0; #30;
        if (scr_active !== 1'b0) begin
            errors = errors + 1;
            $display("FAIL: slow drift triggered the detector");
        end

        // SCR bump: rise 1212 -> 1292, then fall
        filtered = 16'sd1232; in_valid = 1; #10; in_valid = 0; #30; // slope 20 -> RISING
        filtered = 16'sd1272; in_valid = 1; #10; in_valid = 0; #30; // slope 40
        filtered = 16'sd1292; in_valid = 1; #10; in_valid = 0; #30; // slope 20, peak
        filtered = 16'sd1282; in_valid = 1; #10; in_valid = 0; #30; // slope -10 -> PEAK
        filtered = 16'sd1262; in_valid = 1; #10; in_valid = 0; #30; // PEAK latches result

        if (scr_amp !== 16'd80) begin
            errors = errors + 1;
            $display("FAIL: scr_amp = %0d for bump, expected 80 (1292-1212)", scr_amp);
        end
        if (scr_count !== 8'd2) begin
            errors = errors + 1;
            $display("FAIL: scr_count = %0d after bump, expected 2", scr_count);
        end

        $display("--------------------------------------------");
        $display("errors: %0d", errors);
        $display("%s", (errors == 0) ? "PASS" : "FAIL");
        $finish;
    end
endmodule
