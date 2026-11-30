module split_samples(input clk_a, clk_b, input [1:0] data, output reg a2, b2);
    reg [1:0] source;
    reg a1, b1;
    always @(posedge clk_a) source <= data;
    always @(posedge clk_b) begin
        a1 <= source[0];
        a2 <= a1;
        b1 <= source[1];
        b2 <= b1;
    end
endmodule
module vector_output(input clk_a, clk_b, input [1:0] data, output wire invalid);
    wire a2, b2;
    split_samples sync(clk_a, clk_b, data, a2, b2);
    assign invalid = ~(a2 ^ b2);
endmodule
module vector_register(input clk_a, clk_b, input [1:0] data, output reg invalid);
    wire a2, b2;
    split_samples sync(clk_a, clk_b, data, a2, b2);
    always @(posedge clk_b) invalid <= ~(a2 ^ b2);
endmodule
module vector_separate(input clk_a, clk_b, input [1:0] data, output wire [1:0] samples);
    split_samples sync(clk_a, clk_b, data, samples[0], samples[1]);
endmodule
module vector_word(input clk_a, clk_b, input [1:0] data, output wire invalid);
    reg [1:0] source, stage1, stage2;
    always @(posedge clk_a) source <= data;
    always @(posedge clk_b) begin stage1 <= source; stage2 <= stage1; end
    assign invalid = ~^stage2;
endmodule

module vector_exclusive(input clk_a, clk_b, choose, input [1:0] data, output wire selected);
    wire a2, b2;
    split_samples sync(clk_a, clk_b, data, a2, b2);
    assign selected = choose ? a2 : b2;
endmodule

module vector_pipelined(input clk_a, clk_b, mask, input [1:0] data, output wire invalid);
    wire a2, b2;
    reg gate, left, right;
    split_samples sync(clk_a, clk_b, data, a2, b2);
    always @(posedge clk_b) begin
        gate <= mask;
        left <= a2 & gate;
        right <= b2 & gate;
    end
    assign invalid = ~(left ^ right);
endmodule

module vector_guarded(input clk_a, clk_b, mask, input [1:0] data, output wire selected);
    wire a2, b2;
    reg gate, left, right;
    split_samples sync(clk_a, clk_b, data, a2, b2);
    always @(posedge clk_b) begin
        gate <= mask;
        left <= gate ? a2 : 1'b0;
        right <= gate ? 1'b0 : b2;
    end
    assign selected = left | right;
endmodule

module vector_word_register(input clk_a, clk_b, input [1:0] data, output reg invalid);
    reg [1:0] source, stage1, stage2;
    always @(posedge clk_a) source <= data;
    always @(posedge clk_b) begin stage1 <= source; stage2 <= stage1; invalid <= ~^stage2; end
endmodule

module vector_word_dynamic(input clk_a, clk_b, input [31:0] data, input [4:0] index,
                           output wire selected);
    reg [31:0] source, stage1, stage2;
    always @(posedge clk_a) source <= data;
    always @(posedge clk_b) begin stage1 <= source; stage2 <= stage1; end
    assign selected = stage2[index];
endmodule
