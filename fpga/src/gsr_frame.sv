// gsr_frame.sv
// Ishita Raje and Kathy Guo
// E155 MicroPs Final Project, Fall 2026
//
// Builds the 16-byte FPGA-to-MCU frame and sends it over SPI.
// Bytes (high byte first): 0xA5, seq, raw(2), filtered(2), baseline(2), delta(2), status, scr_count, scr_amp(2), 0, XOR checksum of bytes 0-14.
// status = {6'b0, scr_active, new_sample}; the MCU reads every 10 ms, so most frames repeat data with new_sample = 0.
module gsr_frame (
    input  logic               clk,
    input  logic               rst_n,

    // GSR data, all captured when sample_valid pulses
    input  logic               sample_valid,
    input  logic signed [15:0] raw,
    input  logic signed [15:0] filtered,
    input  logic signed [15:0] baseline,
    input  logic signed [15:0] delta,
    input  logic               scr_active,
    input  logic        [7:0]  scr_count,
    input  logic        [15:0] scr_amp,

    // SPI to the STM32
    input  logic               sclk,
    input  logic               cs_n,
    output logic               miso
);
    localparam logic [7:0] HEADER = 8'b1010_0101;

    // hold the latest values so the frame stays stable between samples
    logic signed [15:0] raw_r, filt_r, base_r, delta_r;
    logic               scr_active_r;
    logic        [7:0]  scr_count_r;
    logic        [15:0] scr_amp_r;
    logic        [7:0]  seq;
    logic               new_sample;
    logic               load;            // from spi_slave_tx: frame latched

    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            raw_r <= '0; filt_r <= '0; base_r <= '0; delta_r <= '0;
            scr_active_r <= 1'b0; scr_count_r <= '0; scr_amp_r <= '0;
            seq        <= '0;
            new_sample <= 1'b0;
        end else begin
            if (sample_valid) begin
                raw_r        <= raw;
                filt_r       <= filtered;
                base_r       <= baseline;
                delta_r      <= delta;
                scr_active_r <= scr_active;
                scr_count_r  <= scr_count;
                scr_amp_r    <= scr_amp;
            end

            // set by a new sample, cleared when a frame is sent (a sample on the same cycle stays new)
            if (load)              new_sample <= sample_valid;
            else if (sample_valid) new_sample <= 1'b1;

            if (load) seq <= seq + 8'b0000_0001;
        end
    end

    // bytes 0-14, then checksum
    logic [7:0] status;
    assign status = {6'b000000, scr_active_r, new_sample};

    logic [119:0] body;
    assign body = { HEADER,
                    seq,
                    raw_r,
                    filt_r,
                    base_r,
                    delta_r,
                    status,
                    scr_count_r,
                    scr_amp_r,
                    8'b0000_0000 };          // reserved

    logic [7:0] checksum;
    always_comb begin
        checksum = 8'b0000_0000;
        for (int i = 0; i < 15; i++)
            checksum = checksum ^ body[119 - 8*i -: 8];
    end

    spi_slave_tx #(.NBITS(128)) u_slave (
        .clk, .rst_n, .sclk, .cs_n, .miso,
        .frame_in ({body, checksum}),
        .load
    );
endmodule
