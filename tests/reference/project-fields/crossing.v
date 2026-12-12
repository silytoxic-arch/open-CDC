module top #(parameter UNSAFE=0)(input clk_a, clk_b, d, output y);
reg tx, meta, sync;
always @(posedge clk_a) tx <= d;
always @(posedge clk_b) begin meta <= tx; sync <= meta; end
assign y = UNSAFE ? meta : sync;
endmodule
