// spi_slave_tx.sv
// Ishita Raje and Kathy Guo
// E155 MicroPs Final Project, Fall 2026
//
// SPI slave (mode 0, MSB first) that sends a fixed-length frame to the STM32; MOSI is unused.
// Latches frame_in when CS falls and shifts the next bit onto MISO on each SCLK falling edge.
// SCLK and CS are synchronized (~250 ns delay), so keep SCLK at 1 MHz (works to 2 MHz in sim).
module spi_slave_tx #(
    parameter int NBITS = 128            // 16 bytes
) (
    input  logic             clk,        // 12 MHz
    input  logic             rst_n,
    input  logic             sclk,       // from STM32 (async)
    input  logic             cs_n,       // from STM32 (async)
    output logic             miso,
    input  logic [NBITS-1:0] frame_in,   // MSB sent first
    output logic             load        // 1-cycle pulse on the edge that latches frame_in
);
    // [1:0] synchronize, [2] holds the previous value for edge detection
    logic [2:0] sclk_s, cs_s;
    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            sclk_s <= 3'b000;   // SCLK idles low
            cs_s   <= 3'b111;   // CS idles high
        end else begin
            sclk_s <= {sclk_s[1:0], sclk};
            cs_s   <= {cs_s[1:0],   cs_n};
        end
    end

    logic cs_fall, cs_active, sclk_fall;
    assign cs_fall   =  cs_s[2]   & ~cs_s[1];
    assign cs_active = ~cs_s[1];
    assign sclk_fall =  sclk_s[2] & ~sclk_s[1];

    logic [NBITS-1:0] shreg;

    // combinational so it lines up with the latch edge (keeps new_sample correct in gsr_frame)
    assign load = cs_fall;

    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            shreg <= '0;
        end else begin
            if (cs_fall) begin
                shreg <= frame_in;                    // snapshot the whole frame
            end else if (cs_active && sclk_fall) begin
                shreg <= {shreg[NBITS-2:0], 1'b0};    // next bit onto MISO
            end
        end
    end

    assign miso = shreg[NBITS-1];
endmodule
