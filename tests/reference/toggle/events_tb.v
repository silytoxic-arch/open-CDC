`timescale 1ns/1ps

module events_tb;
    reg clk_a = 0, clk_b = 0;
    reg spaced_event = 0, burst_event = 0;
    wire spaced_pulse, burst_pulse;
    integer spaced_sent = 0, burst_sent = 0;
    integer spaced_received = 0, burst_received = 0;

    always #5 clk_a = ~clk_a;
    always #20 clk_b = ~clk_b;

    toggle_bridge spaced(clk_a, clk_b, spaced_event, spaced_pulse);
    toggle_bridge burst(clk_a, clk_b, burst_event, burst_pulse);

    always @(posedge clk_a) begin
        if (spaced_event) spaced_sent = spaced_sent + 1;
        if (burst_event) burst_sent = burst_sent + 1;
    end

    always @(posedge clk_b) begin
        #1;
        if (spaced_pulse) spaced_received = spaced_received + 1;
        if (burst_pulse) burst_received = burst_received + 1;
    end

    initial begin
        // Both burst events occur between the destination samples at 20 and 60 ns.
        #22 burst_event = 1;
            spaced_event = 1;
        #6  spaced_event = 0;
        #10 burst_event = 0;
        #34 spaced_event = 1;
        #6  spaced_event = 0;
        #272;
        $display("spaced: %0d source, %0d destination; burst: %0d source, %0d destination",
                 spaced_sent, spaced_received, burst_sent, burst_received);
        if (spaced_sent != 2 || spaced_received != 2 || burst_sent != 2 || burst_received != 0)
            $fatal(1, "unexpected pulse counts");
        $finish;
    end
endmodule
