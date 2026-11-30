`timescale 1ns/1ps

module rejoin_tb;
    reg clk_a = 0, clk_b = 0, data = 0;
    wire golden_mismatch, injected_mismatch;
    always #5.5 clk_a = ~clk_a;
    always #10 clk_b = ~clk_b;

    output_rejoin golden(clk_a, clk_b, data, golden_mismatch);
    output_rejoin injected(clk_a, clk_b, data, injected_mismatch);

    initial begin
        #36 data = 1;
        // Model one synchronizer observing the new level one sample later.
        #4 force injected.chain.b1 = 0;
        #11 release injected.chain.b1;
        #20;
        if (golden_mismatch !== 1'b0 || injected_mismatch !== 1'b1)
            $fatal(1, "a delayed capture in one chain must create a false mismatch");
        #20;
        if (golden_mismatch !== 1'b0 || injected_mismatch !== 1'b0)
            $fatal(1, "the mismatch should clear when the delayed chain catches up");
        $display("One delayed capture produces a one-cycle false mismatch at the top-level output");
        $finish;
    end
endmodule
