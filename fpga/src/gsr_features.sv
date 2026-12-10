// gsr_features.sv
// Ishita Raje and Kathy Guo
// E155 MicroPs Final Project, Fall 2026
//
// Turns the filtered GSR signal into baseline, delta, and SCR count/amplitude for gsr_frame.
// Baseline: while cal is high, averages blocks of 2^CAL_SHIFT samples and keeps the last full block's average.
// SCR detector: steps once per sample (IDLE -> RISING -> PEAK); off during cal and skips the first sample.
module gsr_features #(
    parameter int                 CAL_SHIFT = 9,      // 2^9 = 512 cal samples (testbench can shrink it)
    parameter logic signed [15:0] SLOPE_TH  = 16'sd8  // min rise per sample to start an SCR
) (
    input  logic               clk,
    input  logic               rst_n,
    input  logic               cal,         // high during calibration
    input  logic               in_valid,    // from gsr_filter out_valid
    input  logic signed [15:0] filtered,    // from gsr_filter y

    output logic signed [15:0] baseline,
    output logic signed [15:0] delta,       // filtered - baseline
    output logic               scr_active,  // 1 during an SCR
    output logic        [7:0]  scr_count,   // SCRs so far (wraps at 255)
    output logic        [15:0] scr_amp      // peak - onset of the last SCR
);
    localparam int CAL_SAMPLES = 1 << CAL_SHIFT;

    // baseline
    logic signed [15+CAL_SHIFT:0] acc;      // running sum, sized so it can't overflow
    logic        [CAL_SHIFT-1:0]  cal_cnt;  // samples in the current block

    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            acc      <= '0;
            cal_cnt  <= '0;
            baseline <= '0;
        end else if (!cal) begin
            acc     <= '0;                  // fresh block for next calibration
            cal_cnt <= '0;
        end else if (in_valid) begin
            if (cal_cnt == CAL_SAMPLES - 1) begin
                // block done: average it and start over
                baseline <= (acc + filtered) >>> CAL_SHIFT;
                acc      <= '0;
                cal_cnt  <= '0;
            end else begin
                acc     <= acc + filtered;
                cal_cnt <= cal_cnt + 1;
            end
        end
    end

    // delta
    assign delta = filtered - baseline;

    // SCR detector
    typedef enum logic [1:0] {IDLE, RISING, PEAK} statetype;
    statetype state;

    logic signed [15:0] prev;    // previous sample
    logic signed [15:0] onset;   // where the rise started
    logic signed [15:0] peak;    // highest value during the rise
    logic               primed;  // 0 until prev is valid

    logic signed [15:0] slope;
    assign slope = filtered - prev;

    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            state     <= IDLE;
            prev      <= '0;
            onset     <= '0;
            peak      <= '0;
            primed    <= 1'b0;
            scr_count <= '0;
            scr_amp   <= '0;
        end else if (in_valid) begin
            prev   <= filtered;
            primed <= 1'b1;
            if (primed && !cal) begin
                case (state)
                    IDLE:   if (slope > SLOPE_TH) begin
                                onset <= prev;
                                peak  <= filtered;
                                state <= RISING;
                            end
                    RISING: begin
                                if (filtered > peak) peak <= filtered;
                                if (slope <= 16'sd0) state <= PEAK;
                            end
                    PEAK:   begin
                                scr_amp   <= peak - onset;
                                scr_count <= scr_count + 8'd1;
                                state     <= IDLE;
                            end
                    default: state <= IDLE;
                endcase
            end
        end
    end

    assign scr_active = (state != IDLE);
endmodule
