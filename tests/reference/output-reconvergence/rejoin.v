module duplicate_sync(input clk_a, clk_b, data, output reg a2, b2);
    reg source;
    (* preserve = "true", DONT_TOUCH = "TRUE" *) reg a1, b1;
    always @(posedge clk_a) source <= data;
    always @(posedge clk_b) begin
        a1 <= source;
        a2 <= a1;
        b1 <= source;
        b2 <= b1;
    end
endmodule

module output_rejoin(input clk_a, clk_b, data, output wire mismatch);
    wire a2, b2;
    duplicate_sync chain(clk_a, clk_b, data, a2, b2);
    assign mismatch = a2 ^ b2;
endmodule

module registered_rejoin(input clk_a, clk_b, data, output reg mismatch);
    wire a2, b2;
    duplicate_sync chain(clk_a, clk_b, data, a2, b2);
    always @(posedge clk_b) mismatch <= a2 ^ b2;
endmodule

module bidirectional_rejoin(input clk_a, clk_b, data, drive, inout wire mismatch);
    wire a2, b2;
    duplicate_sync chain(clk_a, clk_b, data, a2, b2);
    assign mismatch = drive ? (a2 ^ b2) : 1'bz;
endmodule

module output_exclusive(input clk_a, clk_b, data, sel, output wire selected);
    wire a2, b2;
    duplicate_sync chain(clk_a, clk_b, data, a2, b2);
    assign selected = sel ? a2 : b2;
endmodule

module output_independent(input clk_a, clk_b, data, output wire [1:0] samples);
    wire a2, b2;
    duplicate_sync chain(clk_a, clk_b, data, a2, b2);
    assign samples = {a2, b2};
endmodule

module output_pipeline(input clk_a, clk_b, data, mask, sel,
                       output reg left, right);
    wire a2, b2;
    reg gate_left, gate_right;
    duplicate_sync chain(clk_a, clk_b, data, a2, b2);
    always @(posedge clk_b) begin
        gate_left <= mask;
        gate_right <= sel;
        left <= a2 & gate_left;
        right <= b2 & gate_right;
    end
endmodule

module pipelined_rejoin(input clk_a, clk_b, data, mask, sel, output wire mismatch);
    wire left, right;
    output_pipeline pipe(clk_a, clk_b, data, mask, sel, left, right);
    assign mismatch = left ^ right;
endmodule

module pipelined_deep(input clk_a, clk_b, data, mask, sel, output wire mismatch);
    wire left, right;
    reg gate, right_delayed;
    output_pipeline pipe(clk_a, clk_b, data, mask, sel, left, right);
    always @(posedge clk_b) begin
        gate <= sel;
        right_delayed <= right & gate;
    end
    assign mismatch = left ^ right_delayed;
endmodule

module pipelined_packed(input clk_a, clk_b, data, mask, sel, output wire mismatch);
    wire a2, b2;
    reg gate, first, third;
    reg [1:0] second;
    duplicate_sync chain(clk_a, clk_b, data, a2, b2);
    always @(posedge clk_b) begin
        gate <= mask & sel;
        first <= a2 & gate;
        second <= {first & gate, b2 & gate};
        third <= second[1] & gate;
    end
    assign mismatch = third ^ second[0];
endmodule

module pipelined_exclusive(input clk_a, clk_b, data, mask, sel, choose, output wire selected);
    wire left, right;
    output_pipeline pipe(clk_a, clk_b, data, mask, sel, left, right);
    assign selected = choose ? left : right;
endmodule

module pipelined_independent(input clk_a, clk_b, data, mask, sel, output wire [1:0] samples);
    wire left, right;
    output_pipeline pipe(clk_a, clk_b, data, mask, sel, left, right);
    assign samples = {left, right};
endmodule
