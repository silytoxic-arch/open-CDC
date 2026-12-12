// Each Gray bit crosses through one or more separate two-flop synchronizers.
module sync2(input wire clk, d, output wire q);
    (* ASYNC_REG = "TRUE" *) reg a, b;
    always @(posedge clk) begin a <= d; b <= a; end
    assign q = b;
endmodule

module bank #(parameter W = 8, COPIES = 1)
    (input wire clk_a, clk_b, inc, output wire [W * COPIES - 1:0] q);
    reg [W-1:0] bin, gray;
    wire [W-1:0] bin_next = bin + {{(W-1){1'b0}}, inc};
    always @(posedge clk_a) begin bin <= bin_next; gray <= (bin_next >> 1) ^ bin_next; end
    genvar i, j;
    generate for (i = 0; i < W; i = i + 1) begin : bit_lane
        for (j = 0; j < COPIES; j = j + 1) begin : copy
            sync2 u(clk_b, gray[i], q[i * COPIES + j]);
        end
    end endgenerate
endmodule

module top(input wire clk_a, clk_b, inc, output wire [7:0] narrow_out, output wire [255:0] wide_out);
    bank narrow(clk_a, clk_b, inc, narrow_out);
    bank #(.W(64), .COPIES(4)) wide(clk_a, clk_b, inc, wide_out);
endmodule
