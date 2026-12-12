`timescale 1ns/1ps
// Digital sample timing oracle; this does not simulate analog metastability.
module samples_tb;
reg clk_b=0,rst_n=1,d=0;
reg s1,s2,s3,q1,q2,q3;
always #6.5 clk_b=~clk_b;
always @(posedge clk_b or negedge rst_n)
 if(!rst_n)begin s1<=0;s2<=0;s3<=0;end
 else begin s1<=1;s2<=s1;s3<=s2;end
always @(posedge clk_b or negedge s1)if(!s1)q1<=0;else q1<=d;
always @(posedge clk_b or negedge s2)if(!s2)q2<=0;else q2<=d;
always @(posedge clk_b or negedge s3)if(!s3)q3<=0;else q3<=d;
initial begin
 $dumpfile("readers.vcd");$dumpvars(0,samples_tb);
 #1 rst_n=0;
 #22 rst_n=1;d=1;
 #10.5;
 if(s1!==1 || s2!==0 || s3!==0)
  $fatal(1,"only first stage may release at the first sample");
 #13;
 if(s2!==1 || s3!==0 || q1!==1 || q2!==0 || q3!==0)
  $fatal(1,"second stage must release after two samples; first-stage reader releases early");
 #13;
 if(s3!==1 || q2!==1 || q3!==0)
  $fatal(1,"second-stage reader can update while final-stage reader still holds reset");
 #13;
 if(q3!==1)
  $fatal(1,"final-stage reader must update on its next clock after release");
 $display("PASS: internal reset releases at samples 1/2/3; q1/q2/q3 update at 45.5/58.5/71.5ns");
 $finish;
end
endmodule
