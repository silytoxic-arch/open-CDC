`timescale 1ns/1ps

module stages_tb;
    reg clk_a = 0, clk_b = 0, data = 0;
    wire early, tapped_stable, clean_stable;
    always #5.5 clk_a = ~clk_a;
    always #10 clk_b = ~clk_b;

    early_tap tapped(clk_a, clk_b, data, early, tapped_stable);
    clean_chain clean(clk_a, clk_b, data, clean_stable);

    initial begin
        #12 data = 1;
        // The source captures at 16.5 ns. The first and second destination
        // stages capture the new value at 30 and 50 ns, respectively.
        #19;
        if (early !== 1'b1 || tapped_stable !== 1'b0 || clean_stable !== 1'b0)
            $fatal(1, "the first stage should be externally visible at 31 ns");
        #20;
        if (early !== 1'b1 || tapped_stable !== 1'b1 || clean_stable !== 1'b1)
            $fatal(1, "both second-stage outputs should agree at 51 ns");
        $display("early changes after one destination sample; stable changes after two");
        $finish;
    end
endmodule
