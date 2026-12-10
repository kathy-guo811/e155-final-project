// stm32_spi_master_model.sv
// Ishita Raje and Kathy Guo
// E155 MicroPs Final Project, Fall 2026
//
// Fake STM32 SPI master for simulation: every FRAME_PERIOD, CS low, 128 SCLKs in mode 0, CS high.
// Received bits go in rx, and n_frames counts up when each frame finishes.
`timescale 1ns/1ps
module stm32_spi_master_model #(
    parameter real SCLK_HALF_NS   = 500.0,      // 1 MHz SCLK
    parameter real CS_SETUP_NS    = 2000.0,     // CS low to first SCLK (software CS is slow)
    parameter real FRAME_PERIOD_NS = 200_000.0, // real MCU: 10 ms
    parameter int  NBITS          = 128
) (
    output logic             cs_n,
    output logic             sclk,
    input  logic             miso,
    output logic [NBITS-1:0] rx,
    output int               n_frames
);
    initial begin
        cs_n     = 1'b1;
        sclk     = 1'b0;
        rx       = '0;
        n_frames = 0;
        #(FRAME_PERIOD_NS / 3);              // start a bit after reset
        forever begin
            cs_n = 1'b0;
            #(CS_SETUP_NS);
            for (int i = 0; i < NBITS; i++) begin
                sclk = 1'b1;
                rx   = {rx[NBITS-2:0], miso};  // sample on rising edge
                #(SCLK_HALF_NS);
                sclk = 1'b0;                   // slave changes MISO here
                #(SCLK_HALF_NS);
            end
            #(CS_SETUP_NS);
            cs_n     = 1'b1;
            n_frames = n_frames + 1;
            #(FRAME_PERIOD_NS - 2*CS_SETUP_NS - 2*NBITS*SCLK_HALF_NS);
        end
    end
endmodule
