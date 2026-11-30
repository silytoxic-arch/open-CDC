`timescale 1ns/1ps
module vector_output_tb;
    reg clk_a = 0, clk_b = 0;
    reg [1:0] data = 2'b01;
    wire good, faulted;
    always #5.5 clk_a = ~clk_a;
    always #10 clk_b = ~clk_b;
    vector_output golden(clk_a, clk_b, data, good);
    vector_output delayed(clk_a, clk_b, data, faulted);
    initial begin
        #36 data = 2'b10;
        #4 force delayed.sync.b1 = 0;
        #11 release delayed.sync.b1;
        #20;
        if (good !== 0 || faulted !== 1) $fatal(1, "expected an incoherent value at 71 ns");
        #20;
        if (good !== 0 || faulted !== 0) $fatal(1, "expected the value to recover at 91 ns");
        $display("One delayed destination sample makes a legal one-hot transition appear invalid for one cycle");
        $finish;
    end
endmodule
