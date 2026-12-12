module reset_mixed(input clk,reset_clk,rst_n,d,output release_n,q);
reg [2:0] stages;
always @(posedge clk or negedge rst_n)
 if(!rst_n)stages<=3'b0;else stages<={d,stages[0],1'b1};
assign release_n=stages[1];assign q=stages[2];
endmodule

module reset_clean(input clk,reset_clk,rst_n,d,output release_n,q);
reg [2:0] stages;
always @(posedge clk or negedge rst_n)
 if(!rst_n)stages<=3'b0;else stages<={stages[1],stages[0],1'b1};
assign release_n=stages[1];assign q=stages[2];
endmodule

module reset_zero(input clk,reset_clk,rst_n,d,output release_n,q);
reg [2:0] stages;
always @(posedge clk or negedge rst_n)
 if(!rst_n)stages<=3'b0;else stages<={1'b0,stages[0],1'b1};
assign release_n=stages[1];assign q=stages[2];
endmodule

module reset_held(input clk,reset_clk,rst_n,d,output release_n,q);
reg [2:0] stages;
always @(posedge clk or negedge rst_n)
 if(!rst_n)stages<=3'b0;else stages<={stages[2],stages[0],1'b1};
assign release_n=stages[1];assign q=stages[2];
endmodule
