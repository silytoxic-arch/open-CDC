module reset_pipe(input clk, rst_n, output reg [2:0] stages);
    always @(posedge clk or negedge rst_n)
        if (!rst_n) stages <= 3'b000;
        else stages <= {stages[1:0], 1'b1};
endmodule

module reset_first(input clk, rst_n, output release_n);
    wire [2:0] stages;
    reset_pipe pipe(clk, rst_n, stages);
    assign release_n = stages[0];
endmodule

module reset_second(input clk, rst_n, output release_n);
    wire [2:0] stages;
    reset_pipe pipe(clk, rst_n, stages);
    assign release_n = stages[1];
endmodule

module reset_last(input clk, rst_n, output release_n);
    wire [2:0] stages;
    reset_pipe pipe(clk, rst_n, stages);
    assign release_n = stages[2];
endmodule

// The packed register participates in a safe scalar chain and contains the
// first stage of another chain. Grouping by its first bit must not hide it.
module reset_packed(input clk, rst_n, output release_n, final_n);
    reg seed;
    reg [1:0] stages;
    reg tail;
    always @(posedge clk or negedge rst_n)
        if (!rst_n) begin seed<=0; stages<=0; tail<=0; end
        else begin seed<=1; stages<={1'b1,seed}; tail<=stages[1]; end
    assign release_n = stages[1];
    assign final_n = tail;
endmodule
