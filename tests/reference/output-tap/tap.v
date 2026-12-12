module sync_chain(input clk_a, clk_b, data,
                  output wire [2:0] stages);
    reg tx = 0;
    reg meta = 0, sync = 0, settled = 0;
    always @(posedge clk_a) tx <= data;
    always @(posedge clk_b) begin
        meta <= tx;
        sync <= meta;
        settled <= sync;
    end
    assign stages = {settled, sync, meta};
endmodule

module early_tap(input clk_a, clk_b, data, output wire early, stable);
    wire [2:0] chain;
    sync_chain c(clk_a, clk_b, data, chain);
    assign early = chain[0];
    assign stable = chain[1];
endmodule

module clean_chain(input clk_a, clk_b, data, output wire stable);
    wire [2:0] chain;
    sync_chain c(clk_a, clk_b, data, chain);
    assign stable = chain[1];
endmodule

module deep_chain(input clk_a, clk_b, data, output wire stable);
    wire [2:0] chain;
    sync_chain c(clk_a, clk_b, data, chain);
    assign stable = chain[2];
endmodule
