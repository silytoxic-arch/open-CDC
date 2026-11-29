// OpenCDC: models of Gowin cells whose names are generic (CLKDIV, OSER10, ...).
// They are used only in Gowin projects (a .gprj, or the project option
// "gowinPrimitives"): elsewhere a module of such a name that the design does
// not define stays unknown, as a missing user module must.
// The register structure follows the Gowin primitive user guide (UG289).

// CLKDIV: HCLKIN divided by DIV_MODE ("2", "3.5", "4", "5", "8"); a clock
// derived from HCLKIN.
module CLKDIV #(parameter DIV_MODE = "2", parameter GSREN = "false")
               (output CLKOUT, input HCLKIN, input RESETN, input CALIB);
    localparam real DIV = DIV_MODE == "3.5" ? 3.5 : DIV_MODE == "4" ? 4.0 : DIV_MODE == "5" ? 5.0 :
                          DIV_MODE == "8" ? 8.0 : 2.0;
    (* OPENCDC_CLOCK_PIN = "CLKOUT", OPENCDC_CLOCK_RATIO = DIV *) reg o = 1'b0;
    always @(posedge HCLKIN) o <= ~o;
    assign CLKOUT = o;
endmodule

// CLKDIV2: HCLKIN divided by 2.
module CLKDIV2 #(parameter GSREN = "false") (output CLKOUT, input HCLKIN, input RESETN);
    (* OPENCDC_CLOCK_PIN = "CLKOUT", OPENCDC_CLOCK_RATIO = 2.0 *) reg o = 1'b0;
    always @(posedge HCLKIN) o <= ~o;
    assign CLKOUT = o;
endmodule

// DHCEN: a clock enable on a high-speed clock (the clock passes through).
module DHCEN (output CLKOUT, input CLKIN, input CE);
    assign CLKOUT = CLKIN;
endmodule

// Serializers: the parallel word is loaded on PCLK and shifted out on FCLK
// (PCLK is FCLK divided, from the same clock source: a CLKDIV).
module OSER4 #(parameter GSREN = "false", parameter LSREN = "true", parameter HWL = "false",
               parameter TXCLK_POL = 1'b0)
              (output Q0, output Q1, input D0, input D1, input D2, input D3, input TX0, input TX1, input PCLK,
               input FCLK, input RESET);
    reg [3:0] word, sh;
    reg [1:0] tx;
    always @(posedge PCLK or posedge RESET)
        if (RESET) begin word <= 4'd0; tx <= 2'd0; end
        else begin word <= {D3, D2, D1, D0}; tx <= {TX1, TX0}; end
    always @(posedge FCLK) sh <= {1'b0, sh[3:1]} | word;
    assign Q0 = sh[0];
    assign Q1 = |tx;
endmodule

module OSER8 #(parameter GSREN = "false", parameter LSREN = "true", parameter HWL = "false",
               parameter TXCLK_POL = 1'b0)
              (output Q0, output Q1, input D0, input D1, input D2, input D3, input D4, input D5, input D6, input D7,
               input TX0, input TX1, input TX2, input TX3, input PCLK, input FCLK, input RESET);
    reg [7:0] word, sh;
    reg [3:0] tx;
    always @(posedge PCLK or posedge RESET)
        if (RESET) begin word <= 8'd0; tx <= 4'd0; end
        else begin word <= {D7, D6, D5, D4, D3, D2, D1, D0}; tx <= {TX3, TX2, TX1, TX0}; end
    always @(posedge FCLK) sh <= {1'b0, sh[7:1]} | word;
    assign Q0 = sh[0];
    assign Q1 = |tx;
endmodule

module OSER10 #(parameter GSREN = "false", parameter LSREN = "true")
               (output Q, input D0, input D1, input D2, input D3, input D4, input D5, input D6, input D7, input D8,
                input D9, input PCLK, input FCLK, input RESET);
    reg [9:0] word, sh;
    always @(posedge PCLK or posedge RESET)
        if (RESET) word <= 10'd0;
        else word <= {D9, D8, D7, D6, D5, D4, D3, D2, D1, D0};
    always @(posedge FCLK) sh <= {1'b0, sh[9:1]} | word;
    assign Q = sh[0];
endmodule

// Deserializers: shifted in on FCLK, the word is output on PCLK.
module IDES4 #(parameter GSREN = "false", parameter LSREN = "true")
              (output Q0, output Q1, output Q2, output Q3, input D, input FCLK, input PCLK, input CALIB,
               input RESET);
    reg [3:0] sh, word;
    always @(posedge FCLK) sh <= {D, sh[3:1]};
    always @(posedge PCLK or posedge RESET)
        if (RESET) word <= 4'd0;
        else word <= sh;
    assign {Q3, Q2, Q1, Q0} = word;
endmodule

module IDES8 #(parameter GSREN = "false", parameter LSREN = "true")
              (output Q0, output Q1, output Q2, output Q3, output Q4, output Q5, output Q6, output Q7, input D,
               input FCLK, input PCLK, input CALIB, input RESET);
    reg [7:0] sh, word;
    always @(posedge FCLK) sh <= {D, sh[7:1]};
    always @(posedge PCLK or posedge RESET)
        if (RESET) word <= 8'd0;
        else word <= sh;
    assign {Q7, Q6, Q5, Q4, Q3, Q2, Q1, Q0} = word;
endmodule

module IDES10 #(parameter GSREN = "false", parameter LSREN = "true")
               (output Q0, output Q1, output Q2, output Q3, output Q4, output Q5, output Q6, output Q7, output Q8,
                output Q9, input D, input FCLK, input PCLK, input CALIB, input RESET);
    reg [9:0] sh, word;
    always @(posedge FCLK) sh <= {D, sh[9:1]};
    always @(posedge PCLK or posedge RESET)
        if (RESET) word <= 10'd0;
        else word <= sh;
    assign {Q9, Q8, Q7, Q6, Q5, Q4, Q3, Q2, Q1, Q0} = word;
endmodule

// Differential I/O buffers (emulated and true LVDS).
module ELVDS_OBUF (output O, output OB, input I);
    assign O = I;
    assign OB = ~I;
endmodule

module TLVDS_OBUF (output O, output OB, input I);
    assign O = I;
    assign OB = ~I;
endmodule

module ELVDS_IBUF (output O, input I, input IB);
    assign O = I;
endmodule

module TLVDS_IBUF (output O, input I, input IB);
    assign O = I;
endmodule

// OSC: the internal oscillator, 250 MHz / FREQ_DIV (GW1N-1/GW1NZ-1: 240 MHz)
module OSC #(parameter integer FREQ_DIV = 100, parameter DEVICE = "GW1N-4") (output OSCOUT);
    localparam real MHZ = (DEVICE == "GW1N-1" || DEVICE == "GW1NZ-1" ? 240.0 : 250.0) / FREQ_DIV;
    (* OPENCDC_CLOCK_PIN = "OSCOUT", OPENCDC_CLOCK_FREQ = MHZ *) wire osc;
    opencdc_async_source u_osc (osc);
    assign OSCOUT = osc;
endmodule

// Gowin UG285, single-port 16 kbit BSRAM. Only enabled for Gowin projects:
// the generic name SP must not hide missing user modules in other designs.
module SP #(parameter READ_MODE = 1'b0, parameter WRITE_MODE = 2'b00,
            parameter integer BIT_WIDTH = 32, parameter BLK_SEL = 3'b000,
            parameter RESET_MODE = "SYNC")
           (output [31:0] DO, input CLK, input OCE, input CE, input RESET,
            input WRE, input [2:0] BLKSEL, input [13:0] AD, input [31:0] DI);
    localparam integer SHIFT = $clog2(BIT_WIDTH);
    reg [BIT_WIDTH-1:0] mem [0:(16384 / BIT_WIDTH)-1];
    reg [BIT_WIDTH-1:0] q, pipe_q;
    wire selected = CE && (BLKSEL == BLK_SEL);
    always @(posedge CLK) if (selected && WRE) mem[AD[13:SHIFT]] <= DI[BIT_WIDTH-1:0];
    generate if (RESET_MODE == "ASYNC") begin
        always @(posedge CLK or posedge RESET)
            if (RESET) q <= 0;
            else if (selected) begin
                if (!WRE || WRITE_MODE == 2'b10) q <= mem[AD[13:SHIFT]];
                else if (WRITE_MODE == 2'b01) q <= DI[BIT_WIDTH-1:0];
            end
        always @(posedge CLK or posedge RESET)
            if (RESET) pipe_q <= 0;
            else if (OCE) pipe_q <= q;
    end else begin
        always @(posedge CLK)
            if (RESET) q <= 0;
            else if (selected) begin
                if (!WRE || WRITE_MODE == 2'b10) q <= mem[AD[13:SHIFT]];
                else if (WRITE_MODE == 2'b01) q <= DI[BIT_WIDTH-1:0];
            end
        always @(posedge CLK)
            if (RESET) pipe_q <= 0;
            else if (OCE) pipe_q <= q;
    end endgenerate
    assign DO = READ_MODE ? pipe_q : q;
endmodule

// Arora V PLL, UG306 section 5.1. Distinct from Microchip PolarFire PLL.
module PLL #(
    parameter FCLKIN = "100.0",
    parameter integer IDIV_SEL = 1,
    parameter integer FBDIV_SEL = 1,
    parameter integer MDIV_SEL = 8,
    parameter integer MDIV_FRAC_SEL = 0,
    parameter CLKFB_SEL = "INTERNAL",
    parameter DYN_IDIV_SEL = "FALSE",
    parameter DYN_FBDIV_SEL = "FALSE",
    parameter DYN_MDIV_SEL = "FALSE",
    parameter DYN_ODIV0_SEL = "FALSE",
    parameter DYN_ODIV1_SEL = "FALSE",
    parameter DYN_ODIV2_SEL = "FALSE",
    parameter DYN_ODIV3_SEL = "FALSE",
    parameter DYN_ODIV4_SEL = "FALSE",
    parameter DYN_ODIV5_SEL = "FALSE",
    parameter DYN_ODIV6_SEL = "FALSE",
    parameter integer ODIV0_SEL = 8,
    parameter CLKOUT0_EN = "TRUE",
    parameter CLK0_IN_SEL = 0,
    parameter CLK0_OUT_SEL = 0,
    parameter integer ODIV1_SEL = 8,
    parameter CLKOUT1_EN = "FALSE",
    parameter CLK1_IN_SEL = 0,
    parameter CLK1_OUT_SEL = 0,
    parameter integer ODIV2_SEL = 8,
    parameter CLKOUT2_EN = "FALSE",
    parameter CLK2_IN_SEL = 0,
    parameter CLK2_OUT_SEL = 0,
    parameter integer ODIV3_SEL = 8,
    parameter CLKOUT3_EN = "FALSE",
    parameter CLK3_IN_SEL = 0,
    parameter CLK3_OUT_SEL = 0,
    parameter integer ODIV4_SEL = 8,
    parameter CLKOUT4_EN = "FALSE",
    parameter CLK4_IN_SEL = 0,
    parameter CLK4_OUT_SEL = 0,
    parameter integer ODIV5_SEL = 8,
    parameter CLKOUT5_EN = "FALSE",
    parameter CLK5_IN_SEL = 0,
    parameter CLK5_OUT_SEL = 0,
    parameter integer ODIV6_SEL = 8,
    parameter CLKOUT6_EN = "FALSE",
    parameter CLK6_IN_SEL = 0,
    parameter CLK6_OUT_SEL = 0,
    parameter integer ODIV0_FRAC_SEL = 0)
    (input CLKIN, input CLKFB, input RESET, input PLLPWD, input RESET_I, input RESET_O,
     output LOCK, output CLKFBOUT, output CLKOUT0, output CLKOUT1, output CLKOUT2, output CLKOUT3, output CLKOUT4, output CLKOUT5, output CLKOUT6);
    localparam real MULT = FBDIV_SEL * (MDIV_SEL + MDIV_FRAC_SEL / 8.0);
    localparam STATIC = CLKFB_SEL == "INTERNAL" && DYN_IDIV_SEL == "FALSE" && DYN_FBDIV_SEL == "FALSE" && DYN_MDIV_SEL == "FALSE";
    generate if (CLKOUT0_EN != "TRUE") begin
        assign CLKOUT0 = 1'b0;
    end else if (STATIC && DYN_ODIV0_SEL == "FALSE" && CLK0_IN_SEL == 0 && CLK0_OUT_SEL == 0) begin
        (* OPENCDC_CLOCK_PIN = "CLKOUT0", OPENCDC_CLOCK_RATIO = 1.0 * IDIV_SEL * (ODIV0_SEL + ODIV0_FRAC_SEL / 8.0) / MULT,
           OPENCDC_CLOCK_FREQ_IN = FCLKIN *) reg q = 1'b0;
        always @(posedge CLKIN) q <= ~q;
        assign CLKOUT0 = q;
    end else begin
        opencdc_async_source u_dynamic(CLKOUT0);
    end endgenerate
    generate if (CLKOUT1_EN != "TRUE") begin
        assign CLKOUT1 = 1'b0;
    end else if (STATIC && DYN_ODIV1_SEL == "FALSE" && CLK1_IN_SEL == 0 && CLK1_OUT_SEL == 0) begin
        (* OPENCDC_CLOCK_PIN = "CLKOUT1", OPENCDC_CLOCK_RATIO = 1.0 * IDIV_SEL * (ODIV1_SEL) / MULT,
           OPENCDC_CLOCK_FREQ_IN = FCLKIN *) reg q = 1'b0;
        always @(posedge CLKIN) q <= ~q;
        assign CLKOUT1 = q;
    end else begin
        opencdc_async_source u_dynamic(CLKOUT1);
    end endgenerate
    generate if (CLKOUT2_EN != "TRUE") begin
        assign CLKOUT2 = 1'b0;
    end else if (STATIC && DYN_ODIV2_SEL == "FALSE" && CLK2_IN_SEL == 0 && CLK2_OUT_SEL == 0) begin
        (* OPENCDC_CLOCK_PIN = "CLKOUT2", OPENCDC_CLOCK_RATIO = 1.0 * IDIV_SEL * (ODIV2_SEL) / MULT,
           OPENCDC_CLOCK_FREQ_IN = FCLKIN *) reg q = 1'b0;
        always @(posedge CLKIN) q <= ~q;
        assign CLKOUT2 = q;
    end else begin
        opencdc_async_source u_dynamic(CLKOUT2);
    end endgenerate
    generate if (CLKOUT3_EN != "TRUE") begin
        assign CLKOUT3 = 1'b0;
    end else if (STATIC && DYN_ODIV3_SEL == "FALSE" && CLK3_IN_SEL == 0 && CLK3_OUT_SEL == 0) begin
        (* OPENCDC_CLOCK_PIN = "CLKOUT3", OPENCDC_CLOCK_RATIO = 1.0 * IDIV_SEL * (ODIV3_SEL) / MULT,
           OPENCDC_CLOCK_FREQ_IN = FCLKIN *) reg q = 1'b0;
        always @(posedge CLKIN) q <= ~q;
        assign CLKOUT3 = q;
    end else begin
        opencdc_async_source u_dynamic(CLKOUT3);
    end endgenerate
    generate if (CLKOUT4_EN != "TRUE") begin
        assign CLKOUT4 = 1'b0;
    end else if (STATIC && DYN_ODIV4_SEL == "FALSE" && CLK4_IN_SEL == 0 && CLK4_OUT_SEL == 0) begin
        (* OPENCDC_CLOCK_PIN = "CLKOUT4", OPENCDC_CLOCK_RATIO = 1.0 * IDIV_SEL * (ODIV4_SEL) / MULT,
           OPENCDC_CLOCK_FREQ_IN = FCLKIN *) reg q = 1'b0;
        always @(posedge CLKIN) q <= ~q;
        assign CLKOUT4 = q;
    end else begin
        opencdc_async_source u_dynamic(CLKOUT4);
    end endgenerate
    generate if (CLKOUT5_EN != "TRUE") begin
        assign CLKOUT5 = 1'b0;
    end else if (STATIC && DYN_ODIV5_SEL == "FALSE" && CLK5_IN_SEL == 0 && CLK5_OUT_SEL == 0) begin
        (* OPENCDC_CLOCK_PIN = "CLKOUT5", OPENCDC_CLOCK_RATIO = 1.0 * IDIV_SEL * (ODIV5_SEL) / MULT,
           OPENCDC_CLOCK_FREQ_IN = FCLKIN *) reg q = 1'b0;
        always @(posedge CLKIN) q <= ~q;
        assign CLKOUT5 = q;
    end else begin
        opencdc_async_source u_dynamic(CLKOUT5);
    end endgenerate
    generate if (CLKOUT6_EN != "TRUE") begin
        assign CLKOUT6 = 1'b0;
    end else if (STATIC && DYN_ODIV6_SEL == "FALSE" && CLK6_IN_SEL == 0 && CLK6_OUT_SEL == 0) begin
        (* OPENCDC_CLOCK_PIN = "CLKOUT6", OPENCDC_CLOCK_RATIO = 1.0 * IDIV_SEL * (ODIV6_SEL) / MULT,
           OPENCDC_CLOCK_FREQ_IN = FCLKIN *) reg q = 1'b0;
        always @(posedge CLKIN) q <= ~q;
        assign CLKOUT6 = q;
    end else begin
        opencdc_async_source u_dynamic(CLKOUT6);
    end endgenerate
    opencdc_async_source u_lock(LOCK);
    opencdc_async_source u_feedback(CLKFBOUT);
endmodule
