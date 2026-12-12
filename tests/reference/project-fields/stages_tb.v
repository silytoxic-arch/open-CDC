`timescale 1ns/1ps
module stages_tb;
reg clk_a=0, clk_b=0, d=0;
wire early, stable;
always #5 clk_a=~clk_a;
always #3.5 clk_b=~clk_b;
top #(.UNSAFE(1)) tapped(clk_a,clk_b,d,early);
top #(.UNSAFE(0)) clean(clk_a,clk_b,d,stable);
initial begin
    #12 d=1;
    #7;
    if (early !== 1 || stable !== 0)
        $fatal(1,"UNSAFE=1 must expose the first sample at 19 ns while UNSAFE=0 waits");
    #7;
    if (early !== 1 || stable !== 1)
        $fatal(1,"UNSAFE=0 must expose the second sample by 26 ns");
    $display("UNSAFE=1 exposes the first sample; UNSAFE=0 waits for two destination samples");
    $finish;
end
endmodule
