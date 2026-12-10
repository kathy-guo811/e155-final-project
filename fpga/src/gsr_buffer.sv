// gsr_buffer.sv
// Ishita Raje and Kathy Guo
// E155 MicroPs Final Project, Fall 2026
//
// Circular buffer of raw GSR samples in block RAM: each we pulse stores one sample at wptr and advances it.
// AW = 10 holds 1024 samples (32 s); wptr wraps on its own and the newest sample is at wptr - 1.
// Registered read and no memory reset so Radiant maps the array to iCE40 block RAM.
module gsr_buffer #(
    parameter int AW = 10              // depth = 2^AW
) (
    input  logic          clk,
    input  logic          rst_n,
    input  logic          we,          // 1-cycle write pulse (data_valid)
    input  logic [15:0]   wdata,       // ADS1118 code
    input  logic [AW-1:0] raddr,
    output logic [15:0]   rdata,       // mem[raddr], one clock later
    output logic [AW-1:0] wptr         // next address to write
);
    logic [15:0] mem [0:(1<<AW)-1];

    // write and registered read, no reset
    always_ff @(posedge clk) begin
        if (we) mem[wptr] <= wdata;
        rdata <= mem[raddr];
    end

    // write pointer
    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n)  wptr <= '0;
        else if (we) wptr <= wptr + 1'b1;
    end
endmodule
