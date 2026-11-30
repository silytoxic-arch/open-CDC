`timescale 1ns/1ps

module rejoin_tb;
    reg clk_a = 0, clk_b = 0, data = 0;
    wire golden_mismatch, injected_mismatch;
    wire golden_pipelined_mismatch, injected_pipelined_mismatch;
    always #5.5 clk_a = ~clk_a;
    always #10 clk_b = ~clk_b;

    output_rejoin golden(clk_a, clk_b, data, golden_mismatch);
    output_rejoin injected(clk_a, clk_b, data, injected_mismatch);
    pipelined_rejoin golden_pipe(clk_a, clk_b, data, 1'b1, 1'b1, golden_pipelined_mismatch);
    pipelined_rejoin injected_pipe(clk_a, clk_b, data, 1'b1, 1'b1, injected_pipelined_mismatch);

    initial begin
        #36 data = 1;
        // Model one synchronizer observing the new level one sample later.
        #4 force injected.chain.b1 = 0;
        force injected_pipe.pipe.chain.b1 = 0;
        #11 release injected.chain.b1;
        release injected_pipe.pipe.chain.b1;
        #20;
        if (golden_mismatch !== 1'b0 || injected_mismatch !== 1'b1)
            $fatal(1, "a delayed capture in one chain must create a false mismatch");
        #20;
        if (golden_mismatch !== 1'b0 || injected_mismatch !== 1'b0)
            $fatal(1, "the mismatch should clear when the delayed chain catches up");
        if (golden_pipelined_mismatch !== 1'b0 || injected_pipelined_mismatch !== 1'b1)
            $fatal(1, "the extra destination registers must carry the false mismatch one cycle later");
        #20;
        if (golden_pipelined_mismatch !== 1'b0 || injected_pipelined_mismatch !== 1'b0)
            $fatal(1, "the pipelined mismatch should clear after one cycle");
        $display("One delayed capture produces a one-cycle false mismatch at the top-level output");
        $display("Separate destination registers delay the false XOR mismatch by one cycle");
        $finish;
    end
endmodule
