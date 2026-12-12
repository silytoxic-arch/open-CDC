`timescale 1ns/1ps
// Independent digital sampling oracle; this does not model analog metastability.
module data_chain(input clk_a,clk_b,d,output second,third);
reg source,s1,s2,s3;
always @(posedge clk_a)source<=d;
always @(posedge clk_b)begin s1<=source;s2<=s1;s3<=s2;end
assign second=s2;assign third=s3;
endmodule
module reset_chain(input clk_b,rst_n,output second,third);
reg s1,s2,s3;
always @(posedge clk_b or negedge rst_n)
 if(!rst_n)begin s1<=0;s2<=0;s3<=0;end
 else begin s1<=1;s2<=s1;s3<=s2;end
assign second=s2;assign third=s3;
endmodule
module samples_tb;
reg clk_a=0,clk_b=0,d=0,rst_n=1;
wire data_second,data_third,reset_second,reset_third;
data_chain data_dut(clk_a,clk_b,d,data_second,data_third);
reset_chain reset_dut(clk_b,rst_n,reset_second,reset_third);
always #5 clk_a=~clk_a;
always #6.5 clk_b=~clk_b;
initial begin
 $dumpfile("samples.vcd");$dumpvars(0,samples_tb);
 #1 rst_n=0;
 #22 rst_n=1;d=1;
 #10.5;
 if(data_second!==0 || data_third!==0 || reset_second!==0 || reset_third!==0)
  $fatal(1,"first sample must not update second or third output");
 #13;
 if(data_second!==1 || data_third!==0 || reset_second!==1 || reset_third!==0)
  $fatal(1,"second sample exposes the tap before the third stage");
 #13;
 if(data_third!==1 || reset_third!==1)
  $fatal(1,"third sample must update final outputs");
 $display("PASS: second-stage outputs update at 45.5ns; final third-stage outputs at 58.5ns");
 $finish;
end
endmodule
