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
