// top_1e_link.sv
// Ishita Raje and Kathy Guo
// E155 MicroPs Final Project, Fall 2026
//
// 1E link test: flash instead of final_project.sv and set COUNTER_TEST = 1 in main.c.
// A 32 Hz counter n fills every frame field through the real gsr_frame + spi_slave_tx so checkPattern() can verify each byte.
// Pattern: raw = n, filtered = -n, baseline = 0x1234, delta = n - 0x1234, scr_active = n[0], scr_count = n[7:0], scr_amp = n.
// Pass: all error counts in main.c's stats line stay 0 for 5 minutes. Leave the ADC and mcu_cal pins unassigned.
module top_1e_link #(
    parameter int TICK_PERIOD = 375_000            // 12 MHz / 375,000 = 32 Hz
) (
    // STM32 (FPGA is SPI slave, mode 0)
    input  logic mcu_sclk,     // STM32 PA5
    input  logic mcu_cs_n,     // STM32 PA11
    output logic mcu_miso,     // STM32 PA6

    output logic led           // blinks ~1 Hz
);
    localparam logic signed [15:0] PATTERN_BASELINE = 16'sb0001_0010_0011_0100;  // 0x1234, must match main.c

    // clock and power-on reset (same as final_project)
    logic clk;
    HSOSC #(.CLKHF_DIV("0b10")) hf_osc (       // 48 MHz / 4 = 12 MHz
        .CLKHFPU(1'b1), .CLKHFEN(1'b1), .CLKHF(clk)
    );

    logic [3:0] por_cnt = 4'b0000;             // starts at 0 after configuration
    logic       rst_n;
    always_ff @(posedge clk)
        if (por_cnt != 4'b1111) por_cnt <= por_cnt + 4'b0001;
    assign rst_n = (por_cnt == 4'b1111);

    // 32 Hz counter pattern
    logic               tick;
    logic signed [15:0] n;

    tick_gen #(.PERIOD(TICK_PERIOD)) u_tick (.clk, .rst_n, .tick);

    // gsr_frame captures n before it increments, so every field uses the same n (first sample: n = 0)
    always_ff @(posedge clk or negedge rst_n)
        if (!rst_n)    n <= '0;
        else if (tick) n <= n + 16'sd1;

    // real frame builder + SPI slave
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
