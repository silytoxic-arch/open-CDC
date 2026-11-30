module correct_release(input clk, rst_n, output wire release_n);
    reg first, second;
    wire reset_high = ~rst_n;
    always @(posedge clk or negedge rst_n)
        if (!rst_n) first <= 1'b0;
        else first <= 1'b1;
    always @(posedge clk or posedge reset_high)
        if (reset_high) second <= 1'b1;
        else second <= ~first;
    assign release_n = ~second;
endmodule

module wrong_reset_value(input clk, rst_n, output wire release_n);
    reg [1:0] stages;
    always @(posedge clk or negedge rst_n)
        if (!rst_n) stages <= 2'b10;
        else stages <= {stages[0], 1'b1};
    assign release_n = stages[1];
endmodule

module wrong_reset_polarity(input clk, rst_n, output wire release_n);
    reg first, second;
    always @(posedge clk or negedge rst_n)
        if (!rst_n) first <= 1'b0;
        else first <= 1'b1;
    always @(posedge clk or posedge rst_n)
        if (rst_n) second <= 1'b0;
        else second <= first;
    assign release_n = second;
endmodule

module shared_bus(input clk, rst_n, output wire release_n);
    reg [3:0] stages;
    always @(posedge clk or negedge rst_n)
        if (!rst_n) stages <= 4'b1000;
        else stages <= {stages[1:0], 2'b11};
    assign release_n = stages[3];
endmodule

module unverified_reset(input clk, rst_n, mode, output wire release_n);
    reg first, second;
    wire first_reset_n = rst_n & mode;
    wire second_reset_n = rst_n | mode;
    always @(posedge clk or negedge first_reset_n)
        if (!first_reset_n) first <= 1'b0;
        else first <= 1'b1;
    always @(posedge clk or negedge second_reset_n)
        if (!second_reset_n) second <= 1'b0;
        else second <= first;
    assign release_n = second;
endmodule
