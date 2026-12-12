module launch(input clk, input d, output reg q);
    always @(posedge clk) q <= d;
endmodule

module receive(input clk, input rst_n, input d, output reg q);
    always @(posedge clk or negedge rst_n)
        if (!rst_n) q <= 1'b0;
        else q <= d;
endmodule

module receive_pair(input clk, input rst_n, input d, output [1:0] q);
    receive left(.clk(clk), .rst_n(rst_n), .d(d), .q(q[0]));
    receive right(.clk(clk), .rst_n(rst_n), .d(d), .q(q[1]));
endmodule

module top(input clk_a, input clk_b, input rst_n, input d, output [21:0] q);
    wire data;
    launch u_tx(.clk(clk_a), .d(d), .q(data));
    receive u_rx(.clk(clk_b), .rst_n(rst_n), .d(data), .q(q[0]));
    receive U_RX(.clk(clk_b), .rst_n(rst_n), .d(data), .q(q[1]));

    // Enough destinations to span both the listed and omitted reset-group members.
    genvar i;
    generate for (i = 0; i < 18; i = i + 1) begin : banks
        receive sink(.clk(clk_b), .rst_n(rst_n), .d(data), .q(q[i+2]));
    end endgenerate
    receive_pair pair(.clk(clk_b), .rst_n(rst_n), .d(data), .q(q[21:20]));
endmodule
