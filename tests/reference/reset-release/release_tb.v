`timescale 1ns/1ps

module release_tb;
    reg clk = 0, rst_n = 1;
    wire good, wrong_value, wrong_polarity, shared_word;
    always #5 clk = ~clk;

    correct_release gold(clk, rst_n, good);
    wrong_reset_value value_dut(clk, rst_n, wrong_value);
    wrong_reset_polarity polarity_dut(clk, rst_n, wrong_polarity);
    shared_bus shared_dut(clk, rst_n, shared_word);

    initial begin
        #1 rst_n = 0;
        #1;
        if (good !== 1'b0 || wrong_value !== 1'b1 || shared_word !== 1'b1)
            $fatal(1, "the wrong reset value leaves the output deasserted during raw reset");
        #5 rst_n = 1;
        #9;
        if (gold.first !== 1'b1 || good !== 1'b0)
            $fatal(1, "the reference output must stay asserted on the first clock sample after release");
        #10;
        if (good !== 1'b1 || wrong_polarity !== 1'b0)
            $fatal(1, "the reference releases at the second clock sample while the wrong polarity holds reset");
        #30;
        if (wrong_polarity !== 1'b0)
            $fatal(1, "the wrong polarity still holds the output in reset");
        $display("Reference releases after two samples; wrong reset value and wrong polarity fail independently");
        $finish;
    end
endmodule
