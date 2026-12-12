`timescale 1ns/1ps
module data_path(input clk_a,clk_b,d,output early,stable);
reg source;always @(posedge clk_a)source<=d;
reg m,s;always @(posedge clk_b)begin m<=source;s<=m;end
assign early=m;assign stable=s;
endmodule
module reset_path(input clk_b,rst_n,output early,stable);
reg m,s;always @(posedge clk_b or negedge rst_n)if(!rst_n)begin m<=0;s<=0;end else begin m<=1;s<=m;end
assign early=m;assign stable=s;
endmodule

module samples_tb;
reg clk_a=0,clk_b=0,d=0,rst_n=1;
wire data_early,data_stable,reset_early,reset_stable;
data_path data_dut(clk_a,clk_b,d,data_early,data_stable);
reset_path reset_dut(clk_b,rst_n,reset_early,reset_stable);
always #5 clk_a=~clk_a;
always #6.5 clk_b=~clk_b;
initial begin
 $dumpfile("samples.vcd");$dumpvars(0,samples_tb);
 #1 rst_n=0;
 #22 rst_n=1;d=1;
 #10.5;
 if(data_early!==1 || data_stable!==0 || reset_early!==1 || reset_stable!==0)
   $fatal(1,"first destination sample must expose early outputs only");
 #13;
 if(data_stable!==1 || reset_stable!==1)
   $fatal(1,"second destination sample must update normal outputs");
 $display("PASS: data and reset first-stage outputs update at sample 1; normal outputs at sample 2");
 $finish;
end
endmodule
