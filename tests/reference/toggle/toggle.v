module toggle_bridge(input clk_a, clk_b, event_in, output reg pulse);
    reg source_toggle = 0;
    reg stage_1 = 0, stage_2 = 0, previous = 0;

    always @(posedge clk_a)
        source_toggle <= source_toggle ^ event_in;

    always @(posedge clk_b) begin
        stage_1 <= source_toggle;
        stage_2 <= stage_1;
        previous <= stage_2;
        pulse <= stage_2 ^ previous;
    end
endmodule
