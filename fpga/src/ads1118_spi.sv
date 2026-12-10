// ads1118_spi.sv
// Ishita Raje and Kathy Guo
// E155 MicroPs Final Project, Fall 2026
//
// SPI master for the ADS1118 in mode 1: drives MOSI on SCLK rising edges, samples MISO on falling edges.
// Each start pulse sends CFG and reads back the PREVIOUS conversion (one-sample delay, so no DRDY polling).
// CFG: single-shot, AIN0 vs GND, +/-2.048 V (62.5 uV/LSB), 64 SPS so the conversion fits in the 31.25 ms tick.
module ads1118_spi #(
    parameter logic [15:0] CFG   = 16'b1100010101101011,
    parameter int          HALF  = 6,   // clk cycles per SCLK half-period (1 MHz SCLK)
    parameter int          SETUP = 6    // CS low to first SCLK edge (>= 100 ns)
) (
    input  logic        clk,
    input  logic        rst_n,
    input  logic        start,      // 1-cycle pulse from tick_gen
    output logic        cs_n,
    output logic        sclk,
    output logic        mosi,
    input  logic        miso,       // ADS1118 DOUT/DRDY
    output logic [15:0] data,       // last conversion (two's complement)
    output logic        data_valid, // 1-cycle pulse when data updates
    output logic        busy
);
    typedef enum logic [1:0] {IDLE, CS_SETUP, SHIFT, CS_HOLD} state_t;
    state_t state;

    logic [7:0]  div;      // half-period / setup counter
    logic [4:0]  nbits;    // falling edges so far
    logic [15:0] tx, rx;

    // two-flop synchronizer for MISO
    logic miso_s1, miso_s2;
    always_ff @(posedge clk) begin
        miso_s1 <= miso;
        miso_s2 <= miso_s1;
    end

    assign busy = (state != IDLE);

    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            state      <= IDLE;
            cs_n       <= 1'b1;
            sclk       <= 1'b0;
            mosi       <= 1'b0;
            div        <= '0;
            nbits      <= '0;
            tx         <= '0;
            rx         <= '0;
            data       <= '0;
            data_valid <= 1'b0;
        end else begin
            data_valid <= 1'b0;
            case (state)
                IDLE: begin
                    sclk <= 1'b0;
                    if (start) begin
                        cs_n  <= 1'b0;
                        tx    <= CFG;
                        div   <= '0;
                        nbits <= '0;
                        state <= CS_SETUP;
                    end
                end

                CS_SETUP: begin
                    if (div == SETUP - 1) begin
                        div   <= '0;
                        state <= SHIFT;
                    end else div <= div + 1'b1;
                end

                SHIFT: begin
                    if (div == HALF - 1) begin
                        div  <= '0;
                        sclk <= ~sclk;
                        if (!sclk) begin
                            // rising edge: shift out next config bit, MSB first
                            mosi <= tx[15];
                            tx   <= {tx[14:0], 1'b0};
                        end else begin
                            // falling edge: shift in DOUT, MSB first
                            rx    <= {rx[14:0], miso_s2};
                            nbits <= nbits + 1'b1;
                            if (nbits == 5'd15) state <= CS_HOLD;
                        end
                    end else div <= div + 1'b1;
                end

                CS_HOLD: begin
                    if (div == HALF - 1) begin
                        cs_n       <= 1'b1;
                        mosi       <= 1'b0;
                        data       <= rx;
                        data_valid <= 1'b1;
                        div        <= '0;
                        state      <= IDLE;
                    end else div <= div + 1'b1;
                end
            endcase
        end
    end
endmodule
