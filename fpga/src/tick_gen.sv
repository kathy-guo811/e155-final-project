// tick_gen.sv
// Ishita Raje and Kathy Guo
// E155 MicroPs Final Project, Fall 2026
//
// Outputs a 1-cycle pulse every PERIOD clocks; this tick sets the 32 Hz sample rate.
module tick_gen #(
    parameter int PERIOD = 375_000,          // 12 MHz / 375,000 = 32 Hz
    parameter int W      = $clog2(PERIOD)    // counter width
) (
    input  logic clk,
    input  logic rst_n,
    output logic tick
);
    logic [W-1:0] cnt;

    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            cnt  <= '0;
            tick <= 1'b0;
        end else if (cnt == PERIOD - 1) begin
            cnt  <= '0;
            tick <= 1'b1;
        end else begin
            cnt  <= cnt + 1'b1;
            tick <= 1'b0;
        end
    end
endmodule
