// top_1e_link.sv — 1E hardware test: FPGA → MCU link with a counter pattern.
//
// Flash this INSTEAD of final_project.sv and set COUNTER_TEST = 1 in main.c.
//
// No ADC, filter or features: a counter n goes up at 32 Hz and every frame
// field is filled from n, so the MCU (checkPattern() in main.c) can check each
// byte. The frame and SPI slave are the real gsr_frame + spi_slave_tx, so this
// test runs the same link code as the final design.
//
//   raw        = n
//   filtered   = -n
//   baseline   = PATTERN_BASELINE (0x1234, must match main.c)
//   delta      = n - PATTERN_BASELINE
//   scr_active = n[0]
//   scr_count  = n[7:0]
//   scr_amp    = n
//   seq, new_sample flag, header and XOR checksum come from gsr_frame.
//
// Ports use the same names as final_project.sv, so the same pin mapping works.
// The ADC and mcu_cal pins are left out; leave them unassigned in Radiant.
//
// Pass: hdr_err, csum_err, seq_gaps, pattern_err and sample_skips all stay 0
// for 5 minutes (main.c stats line, printed once a second).
module top_1e_link #(
    parameter int TICK_PERIOD = 375_000            // 12 MHz / 375,000 = 32 Hz
) (
    // STM32 (FPGA is SPI slave, mode 0)
    input  logic mcu_sclk,     // STM32 PA5
    input  logic mcu_cs_n,     // STM32 PA11
    output logic mcu_miso,     // STM32 PA6

    output logic led           // toggles every 16 samples (blinks ~1 Hz)
);
    localparam logic signed [15:0] PATTERN_BASELINE = 16'sb0001_0010_0011_0100;  // 0x1234

    // ---------------- clock and power-on reset (same as final_project) ----
    logic clk;
    HSOSC #(.CLKHF_DIV("0b10")) hf_osc (       // 48 MHz / 4 = 12 MHz
        .CLKHFPU(1'b1), .CLKHFEN(1'b1), .CLKHF(clk)
    );

    logic [3:0] por_cnt = 4'b0000;             // FFs start at 0 after configuration
    logic       rst_n;
    always_ff @(posedge clk)
        if (por_cnt != 4'b1111) por_cnt <= por_cnt + 4'b0001;
    assign rst_n = (por_cnt == 4'b1111);

    // ---------------- 32 Hz counter pattern ----------------
    logic               tick;
    logic signed [15:0] n;

    tick_gen #(.PERIOD(TICK_PERIOD)) u_tick (.clk, .rst_n, .tick);

    // gsr_frame captures its inputs on the same edge that n increments, so
    // each sample carries the value of n from BEFORE the increment. All fields
    // come from that same n, so the pattern stays consistent (first sample: n = 0).
    always_ff @(posedge clk or negedge rst_n)
        if (!rst_n)    n <= '0;
        else if (tick) n <= n + 16'sd1;

    // ---------------- 1E: real frame builder + SPI slave ----------------
    gsr_frame u_frame (
        .clk, .rst_n,
        .sample_valid(tick),
        .raw         (n),
        .filtered    (-n),
        .baseline    (PATTERN_BASELINE),
        .delta       (n - PATTERN_BASELINE),
        .scr_active  (n[0]),
        .scr_count   (n[7:0]),
        .scr_amp     (n),
        .sclk(mcu_sclk), .cs_n(mcu_cs_n), .miso(mcu_miso)
    );

    assign led = n[4];
endmodule
