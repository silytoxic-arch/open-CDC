`timescale 1ns/1ps
module release_tb;
    reg clk = 0, rst_n = 1;
    wire first_n, second_n, last_n;
    always #5 clk = ~clk;
    reset_first first_stage(clk, rst_n, first_n);
    reset_second second_stage(clk, rst_n, second_n);
    reset_last last_stage(clk, rst_n, last_n);
    initial begin
        #1 rst_n = 0;
        #1;
        if ({first_n, second_n, last_n} !== 3'b000)
            $fatal(1, "all stages must assert reset asynchronously");
        #5 rst_n = 1;
        #9;
        if ({first_n, second_n, last_n} !== 3'b100)
            $fatal(1, "the first-stage output releases after only one sample");
        #10;
        if ({first_n, second_n, last_n} !== 3'b110)
            $fatal(1, "the second-stage output releases after two samples");
        #10;
        if ({first_n, second_n, last_n} !== 3'b111)
            $fatal(1, "the last-stage output releases after three samples");
        $display("reset outputs release after 1, 2 and 3 destination samples at 16, 26 and 36 ns");
        $finish;
    end
endmodule
