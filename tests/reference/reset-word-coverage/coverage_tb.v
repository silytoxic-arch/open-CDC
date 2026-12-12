`timescale 1ns/1ps
module coverage_tb;
    reg clk=0,rst_n=1,d=1;
    wire mixed_release,mixed_q,clean_release,clean_q;
    always #5 clk=~clk;
    reset_mixed mixed(clk,1'b0,rst_n,d,mixed_release,mixed_q);
    reset_clean clean(clk,1'b0,rst_n,d,clean_release,clean_q);
    initial begin
        #1 rst_n=0;
        #6 rst_n=1;
        #9;
        if({mixed_release,mixed_q,clean_release,clean_q}!==4'b0100)
            $fatal(1,"the data bit updates on sample one while both reset chains are still asserted");
        #10;
        if({mixed_release,mixed_q,clean_release,clean_q}!==4'b1110)
            $fatal(1,"the reset chain releases at sample two, independently of the data bit");
        #10;
        if({mixed_release,mixed_q,clean_release,clean_q}!==4'b1111)
            $fatal(1,"the clean third stage updates at sample three");
        $display("ordinary data bit samples at 16 ns; reset chain releases at 26 ns; clean third stage at 36 ns");
        $finish;
    end
endmodule
