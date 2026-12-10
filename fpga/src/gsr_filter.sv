// gsr_filter.sv
// Ishita Raje and Kathy Guo
// E155 MicroPs Final Project, Fall 2026
//
// First-order IIR low-pass: y[n] = y[n-1] + (x[n] - y[n-1]) / 2^K, using one register instead of a sample window.
// acc keeps K extra fraction bits (acc = y * 2^K) so small changes aren't lost to rounding.
// The first sample loads acc directly so the output starts at the input level; gen_filter_vectors.py matches this bit-for-bit.
module gsr_filter #(
    parameter int K = 3            // alpha = 1 / 2^K
) (
    input  logic               clk,
    input  logic               rst_n,
    input  logic               in_valid,   // 1-cycle pulse: new x
    input  logic signed [15:0] x,          // raw ADC code
    output logic               out_valid,  // 1-cycle pulse: y updated
    output logic signed [15:0] y           // filtered code
);
    logic signed [15+K:0] acc;             // y scaled by 2^K
    logic                 primed;          // 0 until the first sample

    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            acc       <= '0;
            primed    <= 1'b0;
            out_valid <= 1'b0;
        end else begin
            out_valid <= in_valid;
            if (in_valid) begin
                if (!primed) begin
                    acc    <= $signed(x) <<< K;
                    primed <= 1'b1;
                end else begin
                    acc <= acc + x - (acc >>> K);
                end
            end
        end
    end

    assign y = acc >>> K;   // valid when out_valid is high
endmodule
