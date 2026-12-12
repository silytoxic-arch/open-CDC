// OpenCDC behavioral models of Xilinx UNISIM primitives (register-transfer
// behavior only: what matters for clock-domain-crossing analysis). Each
// module is added to a compilation only when a design instantiates it.

// ---------------------------------------------------------------- flip-flops
module FDRE #(parameter [0:0] INIT = 1'b0, parameter [0:0] IS_C_INVERTED = 1'b0,
              parameter [0:0] IS_D_INVERTED = 1'b0, parameter [0:0] IS_R_INVERTED = 1'b0)
             (output reg Q, input C, input CE, input D, input R);
    wire c = C ^ IS_C_INVERTED;
    initial Q = INIT;
    always @(posedge c)
        if (R ^ IS_R_INVERTED) Q <= 1'b0;
        else if (CE) Q <= D ^ IS_D_INVERTED;
endmodule

module FDSE #(parameter [0:0] INIT = 1'b1, parameter [0:0] IS_C_INVERTED = 1'b0,
              parameter [0:0] IS_D_INVERTED = 1'b0, parameter [0:0] IS_S_INVERTED = 1'b0)
             (output reg Q, input C, input CE, input D, input S);
    wire c = C ^ IS_C_INVERTED;
    initial Q = INIT;
    always @(posedge c)
        if (S ^ IS_S_INVERTED) Q <= 1'b1;
        else if (CE) Q <= D ^ IS_D_INVERTED;
endmodule

module FDCE #(parameter [0:0] INIT = 1'b0, parameter [0:0] IS_C_INVERTED = 1'b0,
              parameter [0:0] IS_D_INVERTED = 1'b0, parameter [0:0] IS_CLR_INVERTED = 1'b0)
             (output reg Q, input C, input CE, input CLR, input D);
    wire c = C ^ IS_C_INVERTED;
    wire clr = CLR ^ IS_CLR_INVERTED;
    initial Q = INIT;
    always @(posedge c or posedge clr)
        if (clr) Q <= 1'b0;
        else if (CE) Q <= D ^ IS_D_INVERTED;
endmodule

module FDPE #(parameter [0:0] INIT = 1'b1, parameter [0:0] IS_C_INVERTED = 1'b0,
              parameter [0:0] IS_D_INVERTED = 1'b0, parameter [0:0] IS_PRE_INVERTED = 1'b0)
             (output reg Q, input C, input CE, input D, input PRE);
    wire c = C ^ IS_C_INVERTED;
    wire pre = PRE ^ IS_PRE_INVERTED;
    initial Q = INIT;
    always @(posedge c or posedge pre)
        if (pre) Q <= 1'b1;
        else if (CE) Q <= D ^ IS_D_INVERTED;
endmodule

module FD #(parameter [0:0] INIT = 1'b0) (output reg Q, input C, input D);
    initial Q = INIT;
    always @(posedge C) Q <= D;
endmodule

module FDE #(parameter [0:0] INIT = 1'b0) (output reg Q, input C, input CE, input D);
    initial Q = INIT;
    always @(posedge C) if (CE) Q <= D;
endmodule

module FDR #(parameter [0:0] INIT = 1'b0) (output reg Q, input C, input D, input R);
    initial Q = INIT;
    always @(posedge C) if (R) Q <= 1'b0; else Q <= D;
endmodule

module FDS #(parameter [0:0] INIT = 1'b1) (output reg Q, input C, input D, input S);
    initial Q = INIT;
    always @(posedge C) if (S) Q <= 1'b1; else Q <= D;
endmodule

module FDC #(parameter [0:0] INIT = 1'b0) (output reg Q, input C, input CLR, input D);
    initial Q = INIT;
    always @(posedge C or posedge CLR) if (CLR) Q <= 1'b0; else Q <= D;
endmodule

module FDP #(parameter [0:0] INIT = 1'b1) (output reg Q, input C, input D, input PRE);
    initial Q = INIT;
    always @(posedge C or posedge PRE) if (PRE) Q <= 1'b1; else Q <= D;
endmodule

// negative-edge flip-flops (the _1 variants: the clock is used inverted)
module FDRE_1 #(parameter [0:0] INIT = 1'b0) (output reg Q, input C, input CE, input D, input R);
    initial Q = INIT;
    always @(negedge C) if (R) Q <= 1'b0; else if (CE) Q <= D;
endmodule

module FDSE_1 #(parameter [0:0] INIT = 1'b1) (output reg Q, input C, input CE, input D, input S);
    initial Q = INIT;
    always @(negedge C) if (S) Q <= 1'b1; else if (CE) Q <= D;
endmodule

module FDCE_1 #(parameter [0:0] INIT = 1'b0) (output reg Q, input C, input CE, input CLR, input D);
    initial Q = INIT;
    always @(negedge C or posedge CLR) if (CLR) Q <= 1'b0; else if (CE) Q <= D;
endmodule

module FDPE_1 #(parameter [0:0] INIT = 1'b1) (output reg Q, input C, input CE, input D, input PRE);
    initial Q = INIT;
    always @(negedge C or posedge PRE) if (PRE) Q <= 1'b1; else if (CE) Q <= D;
endmodule

module FD_1 #(parameter [0:0] INIT = 1'b0) (output reg Q, input C, input D);
    initial Q = INIT;
    always @(negedge C) Q <= D;
endmodule

module FDE_1 #(parameter [0:0] INIT = 1'b0) (output reg Q, input C, input CE, input D);
    initial Q = INIT;
    always @(negedge C) if (CE) Q <= D;
endmodule

module FDR_1 #(parameter [0:0] INIT = 1'b0) (output reg Q, input C, input D, input R);
    initial Q = INIT;
    always @(negedge C) if (R) Q <= 1'b0; else Q <= D;
endmodule

module FDS_1 #(parameter [0:0] INIT = 1'b1) (output reg Q, input C, input D, input S);
    initial Q = INIT;
    always @(negedge C) if (S) Q <= 1'b1; else Q <= D;
endmodule

module FDC_1 #(parameter [0:0] INIT = 1'b0) (output reg Q, input C, input CLR, input D);
    initial Q = INIT;
    always @(negedge C or posedge CLR) if (CLR) Q <= 1'b0; else Q <= D;
endmodule

module FDP_1 #(parameter [0:0] INIT = 1'b1) (output reg Q, input C, input D, input PRE);
    initial Q = INIT;
    always @(negedge C or posedge PRE) if (PRE) Q <= 1'b1; else Q <= D;
endmodule

module FDCPE #(parameter [0:0] INIT = 1'b0) (output reg Q, input C, input CE, input CLR, input D, input PRE);
    initial Q = INIT;
    always @(posedge C or posedge CLR or posedge PRE)
        if (CLR) Q <= 1'b0;
        else if (PRE) Q <= 1'b1;
        else if (CE) Q <= D;
endmodule

// -------------------------------------------------------------------- latches
module LDCE #(parameter [0:0] INIT = 1'b0, parameter [0:0] IS_CLR_INVERTED = 1'b0,
              parameter [0:0] IS_G_INVERTED = 1'b0)
             (output reg Q, input CLR, input D, input G, input GE);
    always @*
        if (CLR ^ IS_CLR_INVERTED) Q = 1'b0;
        else if ((G ^ IS_G_INVERTED) && GE) Q = D;
endmodule

module LDPE #(parameter [0:0] INIT = 1'b1, parameter [0:0] IS_PRE_INVERTED = 1'b0,
              parameter [0:0] IS_G_INVERTED = 1'b0)
             (output reg Q, input D, input G, input GE, input PRE);
    always @*
        if (PRE ^ IS_PRE_INVERTED) Q = 1'b1;
        else if ((G ^ IS_G_INVERTED) && GE) Q = D;
endmodule

// ------------------------------------------------------- clock and I/O buffers
module BUFG (output O, input I);
    assign O = I;
endmodule

module BUFGCE #(parameter CE_TYPE = "SYNC", parameter [0:0] IS_CE_INVERTED = 1'b0,
                parameter [0:0] IS_I_INVERTED = 1'b0, parameter SIM_DEVICE = "ULTRASCALE")
               (output O, input CE, input I);
    assign O = (I ^ IS_I_INVERTED) & (CE ^ IS_CE_INVERTED);
endmodule

module BUFGCE_1 (output O, input CE, input I);
    assign O = I & CE;
endmodule

module BUFGMUX #(parameter CLK_SEL_TYPE = "SYNC") (output O, input I0, input I1, input S);
    assign O = S ? I1 : I0;
endmodule

module BUFGMUX_CTRL (output O, input I0, input I1, input S);
    assign O = S ? I1 : I0;
endmodule

module BUFGCTRL #(parameter INIT_OUT = 0, parameter PRESELECT_I0 = "FALSE", parameter PRESELECT_I1 = "FALSE")
                 (output O, input CE0, input CE1, input I0, input I1, input IGNORE0, input IGNORE1,
                  input S0, input S1);
    assign O = S1 ? (I1 & CE1) : (I0 & CE0);
endmodule

module BUFH (output O, input I);
    assign O = I;
endmodule

module BUFHCE #(parameter [0:0] INIT_OUT = 1'b0, parameter CE_TYPE = "SYNC") (output O, input CE, input I);
    assign O = I & CE;
endmodule

// BUFR divides by BUFR_DIVIDE ("BYPASS", "1" .. "8"): a derived clock whose
// period the clock analysis computes from the attribute.
module BUFR #(parameter BUFR_DIVIDE = "BYPASS", parameter SIM_DEVICE = "7SERIES")
             (output O, input CE, input CLR, input I);
    localparam integer DIV = BUFR_DIVIDE == "2" ? 2 : BUFR_DIVIDE == "3" ? 3 : BUFR_DIVIDE == "4" ? 4 :
                             BUFR_DIVIDE == "5" ? 5 : BUFR_DIVIDE == "6" ? 6 : BUFR_DIVIDE == "7" ? 7 :
                             BUFR_DIVIDE == "8" ? 8 : 1;
    generate
        if (DIV == 1) begin : g_bypass
            assign O = I;
        end else begin : g_div
            (* OPENCDC_CLOCK_PIN = "O", OPENCDC_CLOCK_RATIO = 1.0 * DIV *)
            reg O_q = 1'b0;
            always @(posedge I) O_q <= ~O_q;
            assign O = O_q;
        end
    endgenerate
endmodule

module BUFGCE_DIV #(parameter integer BUFGCE_DIVIDE = 1, parameter CE_TYPE = "SYNC",
                    parameter HARDSYNC_CLR = "FALSE", parameter [0:0] IS_CE_INVERTED = 1'b0,
                    parameter [0:0] IS_CLR_INVERTED = 1'b0, parameter [0:0] IS_I_INVERTED = 1'b0,
                    parameter SIM_DEVICE = "ULTRASCALE")
                   (output O, input CE, input CLR, input I);
    generate
        if (BUFGCE_DIVIDE <= 1) begin : g_bypass
            assign O = I ^ IS_I_INVERTED;
        end else begin : g_div
            (* OPENCDC_CLOCK_PIN = "O", OPENCDC_CLOCK_RATIO = 1.0 * BUFGCE_DIVIDE *)
            reg O_q = 1'b0;
            always @(posedge I) O_q <= ~O_q;
            assign O = O_q;
        end
    endgenerate
endmodule

module BUFIO (output O, input I);
    assign O = I;
endmodule

module BUFG_GT #(parameter SIM_DEVICE = "ULTRASCALE")
                (output O, input CE, input CEMASK, input CLR, input CLRMASK, input [2:0] DIV, input I);
    // divides by DIV + 1 (the port, usually a constant at the instance): the clock
    // analysis reads its value; DIV = 0 passes the input clock through
    (* OPENCDC_CLOCK_PIN = "O", OPENCDC_CLOCK_DIVIDE_PORT = "DIV" *)
    reg O_q = 1'b0;
    always @(posedge I) O_q <= ~O_q;
    assign O = O_q;
endmodule

module IBUF #(parameter IBUF_LOW_PWR = "TRUE", parameter IOSTANDARD = "DEFAULT") (output O, input I);
    assign O = I;
endmodule

module IBUFG #(parameter IBUF_LOW_PWR = "TRUE", parameter IOSTANDARD = "DEFAULT") (output O, input I);
    assign O = I;
endmodule

module IBUFDS #(parameter DIFF_TERM = "FALSE", parameter IBUF_LOW_PWR = "TRUE", parameter IOSTANDARD = "DEFAULT")
               (output O, input I, input IB);
    assign O = I;
endmodule

module IBUFGDS #(parameter DIFF_TERM = "FALSE", parameter IBUF_LOW_PWR = "TRUE", parameter IOSTANDARD = "DEFAULT")
                (output O, input I, input IB);
    assign O = I;
endmodule

module IBUFDS_GTE2 (output O, output ODIV2, input CEB, input I, input IB);
    // UG476: ODIV2 is O divided by 2
    assign O = I;
    (* OPENCDC_CLOCK_PIN = "ODIV2", OPENCDC_CLOCK_RATIO = 2.0 *)
    reg ODIV2_q = 1'b0;
    always @(posedge I) ODIV2_q <= ~ODIV2_q;
    assign ODIV2 = ODIV2_q;
endmodule

module OBUF #(parameter DRIVE = 12, parameter IOSTANDARD = "DEFAULT", parameter SLEW = "SLOW") (output O, input I);
    assign O = I;
endmodule

module OBUFT #(parameter DRIVE = 12, parameter IOSTANDARD = "DEFAULT", parameter SLEW = "SLOW")
              (output O, input I, input T);
    assign O = I;
endmodule

module OBUFDS #(parameter IOSTANDARD = "DEFAULT", parameter SLEW = "SLOW") (output O, output OB, input I);
    assign O = I;
    assign OB = ~I;
endmodule

module IOBUF #(parameter DRIVE = 12, parameter IOSTANDARD = "DEFAULT", parameter SLEW = "SLOW")
              (output O, inout IO, input I, input T);
    assign O = IO;
endmodule

module IOBUFDS #(parameter DIFF_TERM = "FALSE", parameter IBUF_LOW_PWR = "TRUE", parameter IOSTANDARD = "DEFAULT",
                 parameter SLEW = "SLOW")
                (output O, inout IO, inout IOB, input I, input T);
    assign O = IO;
endmodule

module OBUFTDS #(parameter IOSTANDARD = "DEFAULT", parameter SLEW = "SLOW") (output O, output OB, input I, input T);
    assign O = I;
    assign OB = ~I;
endmodule

// --------------------------------------------------------- shift-register LUTs
module SRL16E #(parameter [15:0] INIT = 16'h0000, parameter [0:0] IS_CLK_INVERTED = 1'b0)
               (output Q, input A0, input A1, input A2, input A3, input CE, input CLK, input D);
    reg [15:0] sr = INIT;
    wire clk = CLK ^ IS_CLK_INVERTED;
    always @(posedge clk) if (CE) sr <= {sr[14:0], D};
    assign Q = sr[{A3, A2, A1, A0}];
endmodule

module SRLC32E #(parameter [31:0] INIT = 32'h00000000, parameter [0:0] IS_CLK_INVERTED = 1'b0)
                (output Q, output Q31, input [4:0] A, input CE, input CLK, input D);
    reg [31:0] sr = INIT;
    wire clk = CLK ^ IS_CLK_INVERTED;
    always @(posedge clk) if (CE) sr <= {sr[30:0], D};
    assign Q = sr[A];
    assign Q31 = sr[31];
endmodule

module SRLC16E #(parameter [15:0] INIT = 16'h0000, parameter [0:0] IS_CLK_INVERTED = 1'b0)
               (output Q, output Q15, input A0, input A1, input A2, input A3, input CE, input CLK, input D);
    reg [15:0] sr = INIT;
    wire clk = CLK ^ IS_CLK_INVERTED;
    always @(posedge clk) if (CE) sr <= {sr[14:0], D};
    assign Q = sr[{A3, A2, A1, A0}];
    assign Q15 = sr[15];
endmodule

// Gates of the slice (simulation netlists of older IP, MicroBlaze)
module AND2B1L #(parameter [0:0] IS_SRI_INVERTED = 1'b0) (output O, input DI, input SRI);
    assign O = DI & ~(SRI ^ IS_SRI_INVERTED);
endmodule

module OR2L #(parameter [0:0] IS_SRI_INVERTED = 1'b0) (output O, input DI, input SRI);
    assign O = DI | (SRI ^ IS_SRI_INVERTED);
endmodule

module MUXCY (output O, input CI, input DI, input S);
    assign O = S ? CI : DI;
endmodule

module MUXCY_L (output LO, input CI, input DI, input S);
    assign LO = S ? CI : DI;
endmodule

module XORCY (output O, input CI, input LI);
    assign O = CI ^ LI;
endmodule

module MULT_AND (output LO, input I0, input I1);
    assign LO = I0 & I1;
endmodule

// ----------------------------------------------------------------------- LUTs
module LUT1 #(parameter [1:0] INIT = 2'h0) (output O, input I0);
    assign O = INIT[I0];
endmodule

module LUT2 #(parameter [3:0] INIT = 4'h0) (output O, input I0, input I1);
    assign O = INIT[{I1, I0}];
endmodule

module LUT3 #(parameter [7:0] INIT = 8'h00) (output O, input I0, input I1, input I2);
    assign O = INIT[{I2, I1, I0}];
endmodule

module LUT4 #(parameter [15:0] INIT = 16'h0000) (output O, input I0, input I1, input I2, input I3);
    assign O = INIT[{I3, I2, I1, I0}];
endmodule

module LUT5 #(parameter [31:0] INIT = 32'h00000000) (output O, input I0, input I1, input I2, input I3, input I4);
    assign O = INIT[{I4, I3, I2, I1, I0}];
endmodule

module LUT6 #(parameter [63:0] INIT = 64'h0000000000000000)
             (output O, input I0, input I1, input I2, input I3, input I4, input I5);
    assign O = INIT[{I5, I4, I3, I2, I1, I0}];
endmodule

module LUT6_2 #(parameter [63:0] INIT = 64'h0000000000000000)
               (output O5, output O6, input I0, input I1, input I2, input I3, input I4, input I5);
    assign O5 = INIT[{1'b0, I4, I3, I2, I1, I0}];
    assign O6 = INIT[{I5, I4, I3, I2, I1, I0}];
endmodule

// Carry chains (simulation netlists): combinational.
module CARRY4 (output [3:0] CO, output [3:0] O, input CI, input CYINIT, input [3:0] DI, input [3:0] S);
    wire c0 = CI | CYINIT;
    assign CO[0] = S[0] ? c0 : DI[0];
    assign CO[1] = S[1] ? CO[0] : DI[1];
    assign CO[2] = S[2] ? CO[1] : DI[2];
    assign CO[3] = S[3] ? CO[2] : DI[3];
    assign O = S ^ {CO[2:0], c0};
endmodule

module CARRY8 #(parameter CARRY_TYPE = "SINGLE_CY8")
              (output [7:0] CO, output [7:0] O, input CI, input CI_TOP, input [7:0] DI, input [7:0] S);
    wire [8:0] c;
    assign c[0] = CI;
    genvar i;
    generate
        for (i = 0; i < 8; i = i + 1) begin : g
            assign c[i + 1] = S[i] ? c[i] : DI[i];
        end
    endgenerate
    assign CO = c[8:1];
    assign O = S ^ c[7:0];
endmodule

// Distributed RAM (LUT RAM): written on WCLK, read without a clock, so data
// written in one clock and read by a register of another crosses.
module RAM16X1D #(parameter [15:0] INIT = 16'h0000, parameter [0:0] IS_WCLK_INVERTED = 1'b0)
                 (output DPO, output SPO, input A0, input A1, input A2, input A3, input D, input DPRA0, input DPRA1,
                  input DPRA2, input DPRA3, input WCLK, input WE);
    reg [15:0] mem = INIT;
    always @(posedge WCLK) if (WE) mem[{A3, A2, A1, A0}] <= D;
    assign SPO = mem[{A3, A2, A1, A0}];
    assign DPO = mem[{DPRA3, DPRA2, DPRA1, DPRA0}];
endmodule

module RAM32X1D #(parameter [31:0] INIT = 32'h00000000, parameter [0:0] IS_WCLK_INVERTED = 1'b0)
                 (output DPO, output SPO, input A0, input A1, input A2, input A3, input A4, input D, input DPRA0,
                  input DPRA1, input DPRA2, input DPRA3, input DPRA4, input WCLK, input WE);
    reg [31:0] mem = INIT;
    always @(posedge WCLK) if (WE) mem[{A4, A3, A2, A1, A0}] <= D;
    assign SPO = mem[{A4, A3, A2, A1, A0}];
    assign DPO = mem[{DPRA4, DPRA3, DPRA2, DPRA1, DPRA0}];
endmodule

module RAM64X1D #(parameter [63:0] INIT = 64'h0, parameter [0:0] IS_WCLK_INVERTED = 1'b0)
                 (output DPO, output SPO, input A0, input A1, input A2, input A3, input A4, input A5, input D,
                  input DPRA0, input DPRA1, input DPRA2, input DPRA3, input DPRA4, input DPRA5, input WCLK, input WE);
    reg [63:0] mem = INIT;
    always @(posedge WCLK) if (WE) mem[{A5, A4, A3, A2, A1, A0}] <= D;
    assign SPO = mem[{A5, A4, A3, A2, A1, A0}];
    assign DPO = mem[{DPRA5, DPRA4, DPRA3, DPRA2, DPRA1, DPRA0}];
endmodule

module RAM128X1D #(parameter [127:0] INIT = 128'h0, parameter [0:0] IS_WCLK_INVERTED = 1'b0)
                  (output DPO, output SPO, input [6:0] A, input D, input [6:0] DPRA, input WCLK, input WE);
    reg [127:0] mem = INIT;
    always @(posedge WCLK) if (WE) mem[A] <= D;
    assign SPO = mem[A];
    assign DPO = mem[DPRA];
endmodule

module RAM32X1S #(parameter [31:0] INIT = 32'h00000000, parameter [0:0] IS_WCLK_INVERTED = 1'b0)
                 (output O, input A0, input A1, input A2, input A3, input A4, input D, input WCLK, input WE);
    reg [31:0] mem = INIT;
    always @(posedge WCLK) if (WE) mem[{A4, A3, A2, A1, A0}] <= D;
    assign O = mem[{A4, A3, A2, A1, A0}];
endmodule

module RAM64X1S #(parameter [63:0] INIT = 64'h0, parameter [0:0] IS_WCLK_INVERTED = 1'b0)
                 (output O, input A0, input A1, input A2, input A3, input A4, input A5, input D, input WCLK, input WE);
    reg [63:0] mem = INIT;
    always @(posedge WCLK) if (WE) mem[{A5, A4, A3, A2, A1, A0}] <= D;
    assign O = mem[{A5, A4, A3, A2, A1, A0}];
endmodule

// Four ports A..D read at their own address, all written at ADDRD.
module RAM32M #(parameter [63:0] INIT_A = 64'h0, parameter [63:0] INIT_B = 64'h0, parameter [63:0] INIT_C = 64'h0,
                parameter [63:0] INIT_D = 64'h0, parameter [0:0] IS_WCLK_INVERTED = 1'b0)
               (output [1:0] DOA, output [1:0] DOB, output [1:0] DOC, output [1:0] DOD, input [4:0] ADDRA,
                input [4:0] ADDRB, input [4:0] ADDRC, input [4:0] ADDRD, input [1:0] DIA, input [1:0] DIB,
                input [1:0] DIC, input [1:0] DID, input WCLK, input WE);
    reg [1:0] ma [0:31], mb [0:31], mc [0:31], md [0:31];
    always @(posedge WCLK) if (WE) begin
        ma[ADDRD] <= DIA; mb[ADDRD] <= DIB; mc[ADDRD] <= DIC; md[ADDRD] <= DID;
    end
    assign DOA = ma[ADDRA];
    assign DOB = mb[ADDRB];
    assign DOC = mc[ADDRC];
    assign DOD = md[ADDRD];
endmodule

module RAM64M #(parameter [63:0] INIT_A = 64'h0, parameter [63:0] INIT_B = 64'h0, parameter [63:0] INIT_C = 64'h0,
                parameter [63:0] INIT_D = 64'h0, parameter [0:0] IS_WCLK_INVERTED = 1'b0)
               (output DOA, output DOB, output DOC, output DOD, input [5:0] ADDRA, input [5:0] ADDRB,
                input [5:0] ADDRC, input [5:0] ADDRD, input DIA, input DIB, input DIC, input DID, input WCLK, input WE);
    reg [63:0] ma = INIT_A, mb = INIT_B, mc = INIT_C, md = INIT_D;
    always @(posedge WCLK) if (WE) begin
        ma[ADDRD] <= DIA; mb[ADDRD] <= DIB; mc[ADDRD] <= DIC; md[ADDRD] <= DID;
    end
    assign DOA = ma[ADDRA];
    assign DOB = mb[ADDRB];
    assign DOC = mc[ADDRC];
    assign DOD = md[ADDRD];
endmodule

// A bidirectional pad of the processing system (MIO, DDR): no logic.
module BIBUF (inout IO, inout PAD);
endmodule

module MUXF7 (output O, input I0, input I1, input S);
    assign O = S ? I1 : I0;
endmodule

module MUXF8 (output O, input I0, input I1, input S);
    assign O = S ? I1 : I0;
endmodule

// also Microchip's VCC and GND (output Y)
module VCC ((* OPENCDC_CONSTANT_OUTPUT = 1 *) output P,
            (* OPENCDC_CONSTANT_OUTPUT = 1 *) output Y);
    assign P = 1'b1;
    assign Y = 1'b1;
endmodule

module GND ((* OPENCDC_CONSTANT_OUTPUT = 1 *) output G,
            (* OPENCDC_CONSTANT_OUTPUT = 1 *) output Y);
    assign G = 1'b0;
    assign Y = 1'b0;
endmodule

// ---------------------------------------------------------------- DDR I/O
module IDDR #(parameter DDR_CLK_EDGE = "OPPOSITE_EDGE", parameter [0:0] INIT_Q1 = 1'b0,
              parameter [0:0] INIT_Q2 = 1'b0, parameter [0:0] IS_C_INVERTED = 1'b0,
              parameter [0:0] IS_D_INVERTED = 1'b0, parameter SRTYPE = "SYNC")
             (output reg Q1, output reg Q2, input C, input CE, input D, input R, input S);
    wire c = C ^ IS_C_INVERTED;
    wire d = D ^ IS_D_INVERTED;
    reg qn; // captured on the falling edge
    always @(negedge c) if (CE) qn <= d;
    always @(posedge c)
        if (R) begin Q1 <= 1'b0; Q2 <= 1'b0; end
        else if (S) begin Q1 <= 1'b1; Q2 <= 1'b1; end
        else if (CE) begin Q1 <= d; Q2 <= qn; end
endmodule

module IDDRE1 #(parameter DDR_CLK_EDGE = "OPPOSITE_EDGE", parameter [0:0] IS_CB_INVERTED = 1'b0,
                parameter [0:0] IS_C_INVERTED = 1'b0)
               (output reg Q1, output reg Q2, input C, input CB, input D, input R);
    wire c = C ^ IS_C_INVERTED;
    reg qn;
    always @(negedge c) qn <= D;
    always @(posedge c or posedge R)
        if (R) begin Q1 <= 1'b0; Q2 <= 1'b0; end
        else begin Q1 <= D; Q2 <= qn; end
endmodule

module ODDR #(parameter DDR_CLK_EDGE = "OPPOSITE_EDGE", parameter [0:0] INIT = 1'b0,
              parameter [0:0] IS_C_INVERTED = 1'b0, parameter [0:0] IS_D1_INVERTED = 1'b0,
              parameter [0:0] IS_D2_INVERTED = 1'b0, parameter SRTYPE = "SYNC")
             (output Q, input C, input CE, input D1, input D2,
              // UNISIM supplies a pulldown on each of these control inputs.
              (* OPENCDC_INPUT_PULLDOWN *) input R, (* OPENCDC_INPUT_PULLDOWN *) input S);
    wire c = C ^ IS_C_INVERTED;
    reg q1, q2;
    always @(posedge c)
        if (R) begin q1 <= 1'b0; q2 <= 1'b0; end
        else if (S) begin q1 <= 1'b1; q2 <= 1'b1; end
        else if (CE) begin q1 <= D1 ^ IS_D1_INVERTED; q2 <= D2 ^ IS_D2_INVERTED; end
    assign Q = q1 | q2; // both halves reach the pin
endmodule

// Spartan-6 DDR registers (Vivado retargets them to ODDR/IDDR): C0 and its
// inverse C1 clock the two halves; both are modelled in C0.
module ODDR2 #(parameter DDR_ALIGNMENT = "NONE", parameter [0:0] INIT = 1'b0, parameter SRTYPE = "SYNC")
              (output Q, input C0, input C1, input CE, input D0, input D1, input R, input S);
    reg q0, q1;
    always @(posedge C0)
        if (R) begin q0 <= 1'b0; q1 <= 1'b0; end
        else if (S) begin q0 <= 1'b1; q1 <= 1'b1; end
        else if (CE) begin q0 <= D0; q1 <= D1; end
    assign Q = q0 | q1; // both halves reach the pin
endmodule

module IDDR2 #(parameter DDR_ALIGNMENT = "NONE", parameter [0:0] INIT_Q0 = 1'b0, parameter [0:0] INIT_Q1 = 1'b0,
               parameter SRTYPE = "SYNC")
              (output reg Q0, output reg Q1, input C0, input C1, input CE, input D, input R, input S);
    always @(posedge C0)
        if (R) begin Q0 <= 1'b0; Q1 <= 1'b0; end
        else if (S) begin Q0 <= 1'b1; Q1 <= 1'b1; end
        else if (CE) begin Q0 <= D; Q1 <= D; end
endmodule

module ODDRE1 #(parameter [0:0] IS_C_INVERTED = 1'b0, parameter [0:0] IS_D1_INVERTED = 1'b0,
                parameter [0:0] IS_D2_INVERTED = 1'b0, parameter SIM_DEVICE = "ULTRASCALE",
                parameter [0:0] SRVAL = 1'b0)
               (output Q, input C, input D1, input D2, input SR);
    wire c = C ^ IS_C_INVERTED;
    reg q1, q2;
    always @(posedge c or posedge SR)
        if (SR) begin q1 <= SRVAL; q2 <= SRVAL; end
        else begin q1 <= D1 ^ IS_D1_INVERTED; q2 <= D2 ^ IS_D2_INVERTED; end
    assign Q = q1 | q2;
endmodule

// ---------------------------------------------------------------- I/O delays
// The data paths are wires; the tap counters belong to the control clock.
module IDELAYE2 #(parameter CINVCTRL_SEL = "FALSE", parameter DELAY_SRC = "IDATAIN",
                  parameter HIGH_PERFORMANCE_MODE = "FALSE", parameter IDELAY_TYPE = "FIXED",
                  parameter integer IDELAY_VALUE = 0, parameter [0:0] IS_C_INVERTED = 1'b0,
                  parameter [0:0] IS_DATAIN_INVERTED = 1'b0, parameter [0:0] IS_IDATAIN_INVERTED = 1'b0,
                  parameter PIPE_SEL = "FALSE", parameter real REFCLK_FREQUENCY = 200.0,
                  parameter SIGNAL_PATTERN = "DATA")
                 (output [4:0] CNTVALUEOUT, output DATAOUT, input C, input CE, input CINVCTRL,
                  input [4:0] CNTVALUEIN, input DATAIN, input IDATAIN, input INC, input LD, input LDPIPEEN,
                  input REGRST);
    assign DATAOUT = DELAY_SRC == "DATAIN" ? DATAIN : IDATAIN;
    // FIXED: no tap counter (CE/INC/LD are ignored, the value is constant)
    generate
        if (IDELAY_TYPE == "FIXED") begin : g_fixed
            assign CNTVALUEOUT = IDELAY_VALUE[4:0];
        end else begin : g_variable
            reg [4:0] cnt;
            always @(posedge C)
                if (LD) cnt <= CNTVALUEIN;
                else if (CE) cnt <= INC ? cnt + 5'd1 : cnt - 5'd1;
            assign CNTVALUEOUT = cnt;
        end
    endgenerate
endmodule

module ODELAYE2 #(parameter CINVCTRL_SEL = "FALSE", parameter DELAY_SRC = "ODATAIN",
                  parameter HIGH_PERFORMANCE_MODE = "FALSE", parameter [0:0] IS_C_INVERTED = 1'b0,
                  parameter [0:0] IS_ODATAIN_INVERTED = 1'b0, parameter ODELAY_TYPE = "FIXED",
                  parameter integer ODELAY_VALUE = 0, parameter PIPE_SEL = "FALSE",
                  parameter real REFCLK_FREQUENCY = 200.0, parameter SIGNAL_PATTERN = "DATA")
                 (output [4:0] CNTVALUEOUT, output DATAOUT, input C, input CE, input CINVCTRL, input CLKIN,
                  input [4:0] CNTVALUEIN, input INC, input LD, input LDPIPEEN, input ODATAIN, input REGRST);
    assign DATAOUT = ODATAIN;
    // FIXED: no tap counter (CE/INC/LD are ignored, the value is constant)
    generate
        if (ODELAY_TYPE == "FIXED") begin : g_fixed
            assign CNTVALUEOUT = ODELAY_VALUE[4:0];
        end else begin : g_variable
            reg [4:0] cnt;
            always @(posedge C)
                if (LD) cnt <= CNTVALUEIN;
                else if (CE) cnt <= INC ? cnt + 5'd1 : cnt - 5'd1;
            assign CNTVALUEOUT = cnt;
        end
    endgenerate
endmodule

module IDELAYE3 #(parameter CASCADE = "NONE", parameter DELAY_FORMAT = "TIME", parameter DELAY_SRC = "IDATAIN",
                  parameter DELAY_TYPE = "FIXED", parameter integer DELAY_VALUE = 0,
                  parameter [0:0] IS_CLK_INVERTED = 1'b0, parameter [0:0] IS_RST_INVERTED = 1'b0,
                  parameter LOOPBACK = "FALSE", parameter real REFCLK_FREQUENCY = 300.0,
                  parameter SIM_DEVICE = "ULTRASCALE", parameter real SIM_VERSION = 2.0,
                  parameter UPDATE_MODE = "ASYNC")
                 (output CASC_OUT, output [8:0] CNTVALUEOUT, output DATAOUT, input CASC_IN,
                  input CASC_RETURN, input CE, input CLK, input [8:0] CNTVALUEIN, input DATAIN, input EN_VTC,
                  input IDATAIN, input INC, input LOAD, input RST);
    assign DATAOUT = DELAY_SRC == "DATAIN" ? DATAIN : IDATAIN;
    assign CASC_OUT = DATAOUT;
    // FIXED: no tap counter (CE/INC/LOAD are ignored, the value is constant)
    generate
        if (DELAY_TYPE == "FIXED") begin : g_fixed
            assign CNTVALUEOUT = 9'd0;
        end else begin : g_variable
            reg [8:0] cnt;
            always @(posedge CLK)
                if (LOAD) cnt <= CNTVALUEIN;
                else if (CE) cnt <= INC ? cnt + 9'd1 : cnt - 9'd1;
            assign CNTVALUEOUT = cnt;
        end
    endgenerate
endmodule

module ODELAYE3 #(parameter CASCADE = "NONE", parameter DELAY_FORMAT = "TIME", parameter DELAY_TYPE = "FIXED",
                  parameter integer DELAY_VALUE = 0, parameter [0:0] IS_CLK_INVERTED = 1'b0,
                  parameter [0:0] IS_RST_INVERTED = 1'b0, parameter real REFCLK_FREQUENCY = 300.0,
                  parameter SIM_DEVICE = "ULTRASCALE", parameter real SIM_VERSION = 2.0,
                  parameter UPDATE_MODE = "ASYNC")
                 (output CASC_OUT, output [8:0] CNTVALUEOUT, output DATAOUT, input CASC_IN,
                  input CASC_RETURN, input CE, input CLK, input [8:0] CNTVALUEIN, input EN_VTC, input INC,
                  input LOAD, input ODATAIN, input RST);
    assign DATAOUT = ODATAIN;
    assign CASC_OUT = ODATAIN;
    // FIXED: no tap counter (CE/INC/LOAD are ignored, the value is constant)
    generate
        if (DELAY_TYPE == "FIXED") begin : g_fixed
            assign CNTVALUEOUT = 9'd0;
        end else begin : g_variable
            reg [8:0] cnt;
            always @(posedge CLK)
                if (LOAD) cnt <= CNTVALUEIN;
                else if (CE) cnt <= INC ? cnt + 9'd1 : cnt - 9'd1;
            assign CNTVALUEOUT = cnt;
        end
    endgenerate
endmodule

// RDY rises some time after REFCLK runs and RST is released: no clock domain.
module IDELAYCTRL #(parameter SIM_DEVICE = "7SERIES") (output RDY, input REFCLK, input RST);
    opencdc_async_source u_rdy (RDY);
endmodule

// The configuration interface: CFGCLK/CFGMCLK come from the internal
// configuration oscillator (nominal 65 MHz CFGMCLK; no clock domain of the
// fabric), EOS and PREQ change asynchronously. USRCCLKO drives the
// configuration clock pin (CCLK) and USRDONEO the DONE pin: outputs of the
// device, so their inputs are only read here.
// The configuration access port: commands and data are taken on CLK, the readback data
// and status are given on CLK (UG470, UG570). The configuration logic itself is not modelled.
module ICAPE2 #(parameter [31:0] DEVICE_ID = 32'h03651093, parameter ICAP_WIDTH = "X32",
                parameter SIM_CFG_FILE_NAME = "NONE")
              (output [31:0] O, input CLK, input CSIB, input [31:0] I, input RDWRB);
    reg [33:0] cmd;
    reg [31:0] o_q;
    always @(posedge CLK) begin
        cmd <= {CSIB, RDWRB, I};
        o_q <= cmd[31:0] ^ {30'd0, cmd[33:32]};
    end
    assign O = o_q;
endmodule

module ICAPE3 #(parameter [31:0] DEVICE_ID = 32'h03628093, parameter ICAP_AUTO_SWITCH = "DISABLE",
                parameter SIM_CFG_FILE_NAME = "NONE")
              (output AVAIL, output [31:0] O, output PRDONE, output PRERROR, input CLK, input CSIB,
               input [31:0] I, input RDWRB);
    reg [33:0] cmd;
    reg [31:0] o_q;
    reg avail_q, prdone_q, prerror_q;
    always @(posedge CLK) begin
        cmd <= {CSIB, RDWRB, I};
        o_q <= cmd[31:0] ^ {30'd0, cmd[33:32]};
        avail_q <= ~cmd[33];
        prdone_q <= ^cmd;
        prerror_q <= &cmd;
    end
    assign O = o_q;
    assign AVAIL = avail_q;
    assign PRDONE = prdone_q;
    assign PRERROR = prerror_q;
endmodule

module STARTUPE2 #(parameter PROG_USR = "FALSE", parameter real SIM_CCLK_FREQ = 0.0)
                 (output CFGCLK, output CFGMCLK, output EOS, output PREQ, input CLK, input GSR, input GTS,
                  input KEYCLEARB, input PACK, input USRCCLKO, input USRCCLKTS, input USRDONEO, input USRDONETS);
    (* OPENCDC_CLOCK_PIN = "CFGMCLK" *) wire cfgmclk_src;
    opencdc_async_source u_cfgmclk (cfgmclk_src);
    assign CFGMCLK = cfgmclk_src;
    (* OPENCDC_CLOCK_PIN = "CFGCLK" *) wire cfgclk_src;
    opencdc_async_source u_cfgclk (cfgclk_src);
    assign CFGCLK = cfgclk_src;
    opencdc_async_source u_eos (EOS);
    opencdc_async_source u_preq (PREQ);
endmodule

// UltraScale: as STARTUPE2, and DI/DO/DTS/FCSBO for the configuration data pins.
module STARTUPE3 #(parameter PROG_USR = "FALSE", parameter real SIM_CCLK_FREQ = 0.0)
                 (output CFGCLK, output CFGMCLK, output [3:0] DI, output EOS, output PREQ, input [3:0] DO,
                  input [3:0] DTS, input FCSBO, input FCSBTS, input GSR, input GTS, input KEYCLEARB, input PACK,
                  input USRCCLKO, input USRCCLKTS, input USRDONEO, input USRDONETS);
    (* OPENCDC_CLOCK_PIN = "CFGMCLK" *) wire cfgmclk_src;
    opencdc_async_source u_cfgmclk (cfgmclk_src);
    assign CFGMCLK = cfgmclk_src;
    (* OPENCDC_CLOCK_PIN = "CFGCLK" *) wire cfgclk_src;
    opencdc_async_source u_cfgclk (cfgclk_src);
    assign CFGCLK = cfgclk_src;
    wire di_src;
    opencdc_async_source u_di (di_src); // the configuration data pins, read without a clock
    assign DI = {4{di_src}};
    opencdc_async_source u_eos (EOS);
    opencdc_async_source u_preq (PREQ);
endmodule

// ---------------------------------------------------------------- block RAM
// Port A reads and writes on CLKARDCLK, port B on CLKBWRCLK. Each port's
// writes go to its own array and both arrays are read, so data written by
// one port and read by the other crosses between the two clocks (in simple
// dual-port mode port A is the read port and port B the write port).
module RAMB36E1 #(parameter integer READ_WIDTH_A = 0, parameter integer READ_WIDTH_B = 0,
                  parameter integer WRITE_WIDTH_A = 0, parameter integer WRITE_WIDTH_B = 0,
                  parameter integer DOA_REG = 0, parameter integer DOB_REG = 0,
                  parameter RAM_MODE = "TDP", parameter WRITE_MODE_A = "WRITE_FIRST",
                  parameter WRITE_MODE_B = "WRITE_FIRST", parameter SIM_DEVICE = "7SERIES")
                 (output CASCADEOUTA, output CASCADEOUTB, output DBITERR, output [31:0] DOADO,
                  output [31:0] DOBDO, output [3:0] DOPADOP, output [3:0] DOPBDOP, output [7:0] ECCPARITY,
                  output [8:0] RDADDRECC, output SBITERR,
                  input [15:0] ADDRARDADDR, input [15:0] ADDRBWRADDR, input CASCADEINA, input CASCADEINB,
                  input CLKARDCLK, input CLKBWRCLK, input [31:0] DIADI, input [31:0] DIBDI, input [3:0] DIPADIP,
                  input [3:0] DIPBDIP, input ENARDEN, input ENBWREN, input INJECTDBITERR, input INJECTSBITERR,
                  input REGCEAREGCE, input REGCEB, input RSTRAMARSTRAM, input RSTRAMB, input RSTREGARSTREG,
                  input RSTREGB, input [3:0] WEA, input [7:0] WEBWE);
    reg [35:0] mem_a [0:1023];
    reg [35:0] mem_b [0:1023];
    wire [9:0] aa = ADDRARDADDR[14:5];
    wire [9:0] ab = ADDRBWRADDR[14:5];
    reg [35:0] da, db;
    always @(posedge CLKARDCLK) if (ENARDEN && |WEA) mem_a[aa] <= {DIPADIP, DIADI};
    always @(posedge CLKBWRCLK) if (ENBWREN && |WEBWE) mem_b[ab] <= {DIPBDIP, DIBDI};
    // SDP (72-bit) mode writes through both data inputs on port B
    always @(posedge CLKARDCLK)
        if (RSTRAMARSTRAM) da <= 36'd0;
        else if (ENARDEN) da <= mem_a[aa] ^ mem_b[aa];
    always @(posedge CLKBWRCLK)
        if (RSTRAMB) db <= 36'd0;
        else if (ENBWREN) db <= mem_a[ab] ^ mem_b[ab];
    assign {DOPADOP, DOADO} = da;
    assign {DOPBDOP, DOBDO} = db;
    assign CASCADEOUTA = 1'b0;
    assign CASCADEOUTB = 1'b0;
    assign DBITERR = 1'b0;
    assign SBITERR = 1'b0;
    assign ECCPARITY = 8'd0;
    assign RDADDRECC = 9'd0;
endmodule

module RAMB18E1 #(parameter integer READ_WIDTH_A = 0, parameter integer READ_WIDTH_B = 0,
                  parameter integer WRITE_WIDTH_A = 0, parameter integer WRITE_WIDTH_B = 0,
                  parameter integer DOA_REG = 0, parameter integer DOB_REG = 0,
                  parameter RAM_MODE = "TDP", parameter WRITE_MODE_A = "WRITE_FIRST",
                  parameter WRITE_MODE_B = "WRITE_FIRST", parameter SIM_DEVICE = "7SERIES")
                 (output [15:0] DOADO, output [15:0] DOBDO, output [1:0] DOPADOP, output [1:0] DOPBDOP,
                  input [13:0] ADDRARDADDR, input [13:0] ADDRBWRADDR, input CLKARDCLK, input CLKBWRCLK,
                  input [15:0] DIADI, input [15:0] DIBDI, input [1:0] DIPADIP, input [1:0] DIPBDIP,
                  input ENARDEN, input ENBWREN, input REGCEAREGCE, input REGCEB, input RSTRAMARSTRAM,
                  input RSTRAMB, input RSTREGARSTREG, input RSTREGB, input [1:0] WEA, input [3:0] WEBWE);
    reg [17:0] mem_a [0:1023];
    reg [17:0] mem_b [0:1023];
    wire [9:0] aa = ADDRARDADDR[13:4];
    wire [9:0] ab = ADDRBWRADDR[13:4];
    reg [17:0] da, db;
    always @(posedge CLKARDCLK) if (ENARDEN && |WEA) mem_a[aa] <= {DIPADIP, DIADI};
    always @(posedge CLKBWRCLK) if (ENBWREN && |WEBWE) mem_b[ab] <= {DIPBDIP, DIBDI};
    always @(posedge CLKARDCLK)
        if (RSTRAMARSTRAM) da <= 18'd0;
        else if (ENARDEN) da <= mem_a[aa] ^ mem_b[aa];
    always @(posedge CLKBWRCLK)
        if (RSTRAMB) db <= 18'd0;
        else if (ENBWREN) db <= mem_a[ab] ^ mem_b[ab];
    assign {DOPADOP, DOADO} = da;
    assign {DOPBDOP, DOBDO} = db;
endmodule

// UltraScale block RAM: the data ports (cascade, ECC and sleep pins that a
// design connects are accepted and ignored; see FE-PRIMITIVE-PORTS).
module RAMB36E2 #(parameter integer READ_WIDTH_A = 0, parameter integer READ_WIDTH_B = 0,
                  parameter integer WRITE_WIDTH_A = 0, parameter integer WRITE_WIDTH_B = 0,
                  parameter integer DOA_REG = 1, parameter integer DOB_REG = 1,
                  parameter WRITE_MODE_A = "NO_CHANGE", parameter WRITE_MODE_B = "NO_CHANGE")
                 (output [31:0] DOUTADOUT, output [31:0] DOUTBDOUT, output [3:0] DOUTPADOUTP,
                  output [3:0] DOUTPBDOUTP, output DBITERR, output SBITERR, output [7:0] ECCPARITY,
                  output [8:0] RDADDRECC,
                  input [14:0] ADDRARDADDR, input [14:0] ADDRBWRADDR, input ADDRENA, input ADDRENB,
                  input CLKARDCLK, input CLKBWRCLK, input [31:0] DINADIN, input [31:0] DINBDIN,
                  input [3:0] DINPADINP, input [3:0] DINPBDINP, input ENARDEN, input ENBWREN,
                  input REGCEAREGCE, input REGCEB, input RSTRAMARSTRAM, input RSTRAMB, input RSTREGARSTREG,
                  input RSTREGB, input SLEEP, input [3:0] WEA, input [7:0] WEBWE);
    reg [35:0] mem_a [0:1023];
    reg [35:0] mem_b [0:1023];
    wire [9:0] aa = ADDRARDADDR[14:5];
    wire [9:0] ab = ADDRBWRADDR[14:5];
    reg [35:0] da, db;
    always @(posedge CLKARDCLK) if (ENARDEN && |WEA) mem_a[aa] <= {DINPADINP, DINADIN};
    always @(posedge CLKBWRCLK) if (ENBWREN && |WEBWE) mem_b[ab] <= {DINPBDINP, DINBDIN};
    always @(posedge CLKARDCLK)
        if (RSTRAMARSTRAM) da <= 36'd0;
        else if (ENARDEN) da <= mem_a[aa] ^ mem_b[aa];
    always @(posedge CLKBWRCLK)
        if (RSTRAMB) db <= 36'd0;
        else if (ENBWREN) db <= mem_a[ab] ^ mem_b[ab];
    assign {DOUTPADOUTP, DOUTADOUT} = da;
    assign {DOUTPBDOUTP, DOUTBDOUT} = db;
    assign DBITERR = 1'b0;
    assign SBITERR = 1'b0;
    assign ECCPARITY = 8'd0;
    assign RDADDRECC = 9'd0;
endmodule

module RAMB18E2 #(parameter integer READ_WIDTH_A = 0, parameter integer READ_WIDTH_B = 0,
                  parameter integer WRITE_WIDTH_A = 0, parameter integer WRITE_WIDTH_B = 0,
                  parameter integer DOA_REG = 1, parameter integer DOB_REG = 1,
                  parameter WRITE_MODE_A = "NO_CHANGE", parameter WRITE_MODE_B = "NO_CHANGE")
                 (output [15:0] DOUTADOUT, output [15:0] DOUTBDOUT, output [1:0] DOUTPADOUTP,
                  output [1:0] DOUTPBDOUTP,
                  input [13:0] ADDRARDADDR, input [13:0] ADDRBWRADDR, input ADDRENA, input ADDRENB,
                  input CLKARDCLK, input CLKBWRCLK, input [15:0] DINADIN, input [15:0] DINBDIN,
                  input [1:0] DINPADINP, input [1:0] DINPBDINP, input ENARDEN, input ENBWREN,
                  input REGCEAREGCE, input REGCEB, input RSTRAMARSTRAM, input RSTRAMB, input RSTREGARSTREG,
                  input RSTREGB, input SLEEP, input [1:0] WEA, input [3:0] WEBWE);
    reg [17:0] mem_a [0:1023];
    reg [17:0] mem_b [0:1023];
    wire [9:0] aa = ADDRARDADDR[13:4];
    wire [9:0] ab = ADDRBWRADDR[13:4];
    reg [17:0] da, db;
    always @(posedge CLKARDCLK) if (ENARDEN && |WEA) mem_a[aa] <= {DINPADINP, DINADIN};
    always @(posedge CLKBWRCLK) if (ENBWREN && |WEBWE) mem_b[ab] <= {DINPBDINP, DINBDIN};
    always @(posedge CLKARDCLK)
        if (RSTRAMARSTRAM) da <= 18'd0;
        else if (ENARDEN) da <= mem_a[aa] ^ mem_b[aa];
    always @(posedge CLKBWRCLK)
        if (RSTRAMB) db <= 18'd0;
        else if (ENBWREN) db <= mem_a[ab] ^ mem_b[ab];
    assign {DOUTPADOUTP, DOUTADOUT} = da;
    assign {DOUTPBDOUTP, DOUTBDOUT} = db;
endmodule

// ---------------------------------------------------------------- SERDES
// CLK samples serial data. The MIG MEMORY_DDR3 configuration uses the
// PHASER_IN divided clock at CLKDIVP for the parallel word (UG953).
module ISERDESE2 #(parameter DATA_RATE = "DDR", parameter integer DATA_WIDTH = 4, parameter DYN_CLKDIV_INV_EN = "FALSE",
                   parameter DYN_CLK_INV_EN = "FALSE", parameter [0:0] INIT_Q1 = 1'b0, parameter [0:0] INIT_Q2 = 1'b0,
                   parameter [0:0] INIT_Q3 = 1'b0, parameter [0:0] INIT_Q4 = 1'b0, parameter INTERFACE_TYPE = "MEMORY",
                   parameter IOBDELAY = "NONE", parameter integer NUM_CE = 2, parameter OFB_USED = "FALSE",
                   parameter SERDES_MODE = "MASTER", parameter [0:0] SRVAL_Q1 = 1'b0, parameter [0:0] SRVAL_Q2 = 1'b0,
                   parameter [0:0] SRVAL_Q3 = 1'b0, parameter [0:0] SRVAL_Q4 = 1'b0,
                   parameter [0:0] IS_CLKDIVP_INVERTED = 1'b0)
                  (output O, output Q1, output Q2, output Q3, output Q4, output Q5, output Q6, output Q7, output Q8,
                   output SHIFTOUT1, output SHIFTOUT2, input BITSLIP, input CE1, input CE2, input CLK, input CLKB,
                   input CLKDIV, input CLKDIVP, input D, input DDLY, input DYNCLKDIVSEL, input DYNCLKSEL, input OCLK,
                   input OCLKB, input OFB, input RST, input SHIFTIN1, input SHIFTIN2);
    wire din = IOBDELAY == "NONE" ? D : DDLY;
    reg [7:0] sh, q;
    always @(posedge CLK) if (CE1) sh <= {sh[6:0], din};
    generate
        if (INTERFACE_TYPE == "MEMORY_DDR3") begin : gen_memory_ddr3
            wire parallel_clk = CLKDIVP ^ IS_CLKDIVP_INVERTED;
            always @(posedge parallel_clk) if (RST) q <= 8'd0; else q <= BITSLIP ? {sh[6:0], sh[7]} : sh;
        end else begin : gen_clkdiv
            always @(posedge CLKDIV) if (RST) q <= 8'd0; else q <= BITSLIP ? {sh[6:0], sh[7]} : sh;
        end
    endgenerate
    assign {Q8, Q7, Q6, Q5, Q4, Q3, Q2, Q1} = q;
    assign O = D;
    assign SHIFTOUT1 = sh[7];
    assign SHIFTOUT2 = sh[6];
endmodule

module OSERDESE2 #(parameter DATA_RATE_OQ = "DDR", parameter DATA_RATE_TQ = "DDR", parameter integer DATA_WIDTH = 4,
                   parameter [0:0] INIT_OQ = 1'b0, parameter [0:0] INIT_TQ = 1'b0, parameter SERDES_MODE = "MASTER",
                   parameter [0:0] SRVAL_OQ = 1'b0, parameter [0:0] SRVAL_TQ = 1'b0, parameter TBYTE_CTL = "FALSE",
                   parameter TBYTE_SRC = "FALSE", parameter integer TRISTATE_WIDTH = 4)
                  (output OFB, output OQ, output SHIFTOUT1, output SHIFTOUT2, output TBYTEOUT, output TFB, output TQ,
                   input CLK, input CLKDIV, input D1, input D2, input D3, input D4, input D5, input D6, input D7,
                   input D8, input OCE, input RST, input SHIFTIN1, input SHIFTIN2, input T1, input T2, input T3,
                   input T4, input TBYTEIN, input TCE);
    reg [7:0] word, sh;
    reg [3:0] tword;
    reg tq;
    always @(posedge CLKDIV)
        if (RST) begin word <= 8'd0; tword <= 4'd0; end
        else begin word <= {D8, D7, D6, D5, D4, D3, D2, D1}; tword <= {T4, T3, T2, T1}; end
    always @(posedge CLK)
        if (OCE) sh <= {1'b0, sh[7:1]} | word;
    always @(posedge CLK) if (TCE) tq <= |tword;
    assign OQ = sh[0];
    assign OFB = sh[0];
    assign TQ = tq;
    assign TFB = tq;
    assign SHIFTOUT1 = 1'b0;
    assign SHIFTOUT2 = 1'b0;
    assign TBYTEOUT = TBYTEIN;
endmodule

// UltraScale: with FIFO_ENABLE the parallel word crosses into FIFO_RD_CLK
// through the hard FIFO (a built-in synchronizer); the model hands it over
// in the CLKDIV domain.
module ISERDESE3 #(parameter integer DATA_WIDTH = 8, parameter DDR_CLK_EDGE = "OPPOSITE_EDGE",
                   parameter FIFO_ENABLE = "FALSE", parameter FIFO_SYNC_MODE = "FALSE", parameter IDDR_MODE = "FALSE",
                   parameter [0:0] IS_CLK_B_INVERTED = 1'b0, parameter [0:0] IS_CLK_INVERTED = 1'b0,
                   parameter [0:0] IS_RST_INVERTED = 1'b0, parameter SIM_DEVICE = "ULTRASCALE",
                   parameter real SIM_VERSION = 2.0)
                  (output FIFO_EMPTY, output INTERNAL_DIVCLK, output [7:0] Q, input CLK, input CLKDIV, input CLK_B,
                   input D, input FIFO_RD_CLK, input FIFO_RD_EN, input RST);
    reg [7:0] sh, q;
    always @(posedge CLK) sh <= {sh[6:0], D};
    always @(posedge CLKDIV or posedge RST) if (RST) q <= 8'd0; else q <= sh;
    assign Q = q;
    assign FIFO_EMPTY = 1'b0;
    assign INTERNAL_DIVCLK = CLKDIV;
endmodule

module OSERDESE3 #(parameter integer DATA_WIDTH = 8, parameter [0:0] INIT = 1'b0, parameter [0:0] IS_CLKDIV_INVERTED = 1'b0,
                   parameter [0:0] IS_CLK_INVERTED = 1'b0, parameter [0:0] IS_RST_INVERTED = 1'b0,
                   parameter ODDR_MODE = "FALSE", parameter OSERDES_D_BYPASS = "FALSE",
                   parameter OSERDES_T_BYPASS = "FALSE", parameter SIM_DEVICE = "ULTRASCALE",
                   parameter real SIM_VERSION = 2.0)
                  (output OQ, output T_OUT, input CLK, input CLKDIV, input [7:0] D, input RST, input T);
    reg [7:0] word, sh;
    always @(posedge CLKDIV or posedge RST) if (RST) word <= 8'd0; else word <= D;
    always @(posedge CLK) sh <= {1'b0, sh[7:1]} | word;
    assign OQ = sh[0];
    assign T_OUT = T;
endmodule

// ---------------------------------------------------------------- DSP slices
// The output P (and the cascade outputs) depend on every data and control
// input. With any pipeline register enabled the outputs are registered on
// CLK (CEP enables, RSTP resets); with all registers off they are
// combinational. The individual pipeline stages are not modelled.
module DSP48E1 #(parameter integer ACASCREG = 1, parameter integer ADREG = 1, parameter integer ALUMODEREG = 1,
                 parameter integer AREG = 1, parameter integer BCASCREG = 1, parameter integer BREG = 1,
                 parameter integer CARRYINREG = 1, parameter integer CARRYINSELREG = 1, parameter integer CREG = 1,
                 parameter integer DREG = 1, parameter integer INMODEREG = 1, parameter integer MREG = 1,
                 parameter integer OPMODEREG = 1, parameter integer PREG = 1, parameter A_INPUT = "DIRECT",
                 parameter B_INPUT = "DIRECT", parameter USE_DPORT = "FALSE", parameter USE_MULT = "MULTIPLY",
                 parameter USE_SIMD = "ONE48")
                (output [29:0] ACOUT, output [17:0] BCOUT, output CARRYCASCOUT, output [3:0] CARRYOUT,
                 output MULTSIGNOUT, output OVERFLOW, output [47:0] P, output PATTERNBDETECT, output PATTERNDETECT,
                 output [47:0] PCOUT, output UNDERFLOW,
                 input [29:0] A, input [29:0] ACIN, input [3:0] ALUMODE, input [17:0] B, input [17:0] BCIN,
                 input [47:0] C, input CARRYCASCIN, input CARRYIN, input [2:0] CARRYINSEL, input CEA1, input CEA2,
                 input CEAD, input CEALUMODE, input CEB1, input CEB2, input CEC, input CECARRYIN, input CECTRL,
                 input CED, input CEINMODE, input CEM, input CEP, input CLK, input [24:0] D, input [4:0] INMODE,
                 input MULTSIGNIN, input [6:0] OPMODE, input [47:0] PCIN, input RSTA, input RSTALLCARRYIN,
                 input RSTALUMODE, input RSTB, input RSTC, input RSTCTRL, input RSTD, input RSTINMODE, input RSTM,
                 input RSTP);
    wire [47:0] f = (A[24:0] ^ ACIN[24:0] ^ D) * (B ^ BCIN) + C + PCIN +
                    {OPMODE, ALUMODE, INMODE, CARRYINSEL, CARRYIN, CARRYCASCIN, MULTSIGNIN};
    wire [47:0] p;
    generate
        if (PREG != 0 || MREG != 0 || AREG != 0 || BREG != 0 || CREG != 0 || DREG != 0 || ADREG != 0) begin : g_reg
            reg [47:0] r = 48'd0;
            always @(posedge CLK) if (RSTP) r <= 48'd0; else if (CEP) r <= f;
            assign p = r;
        end else begin : g_comb
            assign p = f;
        end
    endgenerate
    assign P = p;
    assign PCOUT = p;
    assign ACOUT = A;
    assign BCOUT = B;
    assign CARRYOUT = p[47:44];
    assign CARRYCASCOUT = p[47];
    assign MULTSIGNOUT = p[47];
    assign OVERFLOW = p[46];
    assign UNDERFLOW = p[45];
    assign PATTERNDETECT = &p;
    assign PATTERNBDETECT = ~|p;
endmodule

module DSP48E2 #(parameter integer ACASCREG = 1, parameter integer ADREG = 1, parameter integer ALUMODEREG = 1,
                 parameter integer AREG = 1, parameter integer BCASCREG = 1, parameter integer BREG = 1,
                 parameter integer CARRYINREG = 1, parameter integer CARRYINSELREG = 1, parameter integer CREG = 1,
                 parameter integer DREG = 1, parameter integer INMODEREG = 1, parameter integer MREG = 1,
                 parameter integer OPMODEREG = 1, parameter integer PREG = 1, parameter A_INPUT = "DIRECT",
                 parameter B_INPUT = "DIRECT", parameter AMULTSEL = "A", parameter BMULTSEL = "B",
                 parameter PREADDINSEL = "A", parameter USE_MULT = "MULTIPLY", parameter USE_SIMD = "ONE48")
                (output [29:0] ACOUT, output [17:0] BCOUT, output CARRYCASCOUT, output [3:0] CARRYOUT,
                 output MULTSIGNOUT, output OVERFLOW, output [47:0] P, output PATTERNBDETECT, output PATTERNDETECT,
                 output [47:0] PCOUT, output UNDERFLOW, output [7:0] XOROUT,
                 input [29:0] A, input [29:0] ACIN, input [3:0] ALUMODE, input [17:0] B, input [17:0] BCIN,
                 input [47:0] C, input CARRYCASCIN, input CARRYIN, input [2:0] CARRYINSEL, input CEA1, input CEA2,
                 input CEAD, input CEALUMODE, input CEB1, input CEB2, input CEC, input CECARRYIN, input CECTRL,
                 input CED, input CEINMODE, input CEM, input CEP, input CLK, input [26:0] D, input [4:0] INMODE,
                 input MULTSIGNIN, input [8:0] OPMODE, input [47:0] PCIN, input RSTA, input RSTALLCARRYIN,
                 input RSTALUMODE, input RSTB, input RSTC, input RSTCTRL, input RSTD, input RSTINMODE, input RSTM,
                 input RSTP);
    wire [47:0] f = (A[26:0] ^ ACIN[26:0] ^ D) * (B ^ BCIN) + C + PCIN +
                    {OPMODE, ALUMODE, INMODE, CARRYINSEL, CARRYIN, CARRYCASCIN, MULTSIGNIN};
    wire [47:0] p;
    generate
        if (PREG != 0 || MREG != 0 || AREG != 0 || BREG != 0 || CREG != 0 || DREG != 0 || ADREG != 0) begin : g_reg
            reg [47:0] r = 48'd0;
            always @(posedge CLK) if (RSTP) r <= 48'd0; else if (CEP) r <= f;
            assign p = r;
        end else begin : g_comb
            assign p = f;
        end
    endgenerate
    assign P = p;
    assign PCOUT = p;
    assign ACOUT = A;
    assign BCOUT = B;
    assign CARRYOUT = p[47:44];
    assign CARRYCASCOUT = p[47];
    assign MULTSIGNOUT = p[47];
    assign OVERFLOW = p[46];
    assign UNDERFLOW = p[45];
    assign PATTERNDETECT = &p;
    assign PATTERNBDETECT = ~|p;
    assign XOROUT = p[7:0];
endmodule

// ---------------------------------------------------------------- JTAG
// The JTAG clock TCK is a clock source of its own (CDC-010 until it is
// constrained); DRCK is TCK gated. The TAP state outputs change in the TCK
// domain.
module BSCANE2 #(parameter DISABLE_JTAG = "FALSE", parameter integer JTAG_CHAIN = 1)
               (output CAPTURE, output DRCK, output RESET, output RUNTEST, output SEL, output SHIFT, output TCK,
                output TDI, output TMS, output UPDATE, input TDO);
    // every BSCANE2 (one per JTAG_CHAIN) gives the TCK of the device's one JTAG port
    (* OPENCDC_CLOCK_PIN = "TCK", OPENCDC_CLOCK_SHARED = "xilinx_jtag_tck" *) wire tck_src;
    opencdc_async_source u_tck (tck_src);
    assign TCK = tck_src;
    assign DRCK = tck_src;
    reg [7:0] tap = 8'd0;
    always @(posedge TCK) tap <= tap + 8'd1; // through the pin: a create_clock on bscan/TCK covers it
    assign CAPTURE = tap[0];
    assign RESET = tap[1];
    assign RUNTEST = tap[2];
    assign SEL = tap[3];
    assign SHIFT = tap[4];
    assign TDI = tap[5];
    assign TMS = tap[6];
    assign UPDATE = tap[7];
endmodule

// ---------------------------------------------------------------- Spartan-3/6 DCM
// Digital clock managers: every output is a clock derived from CLKIN (CLKIN_PERIOD, halved
// first with CLKIN_DIVIDE_BY_2): CLK0/90/180/270 at its period, CLK2X/CLK2X180 at half of it,
// CLKDV at CLKDV_DIVIDE times it, CLKFX/CLKFX180 at CLKFX_DIVIDE / CLKFX_MULTIPLY times it.
// LOCKED has no clock domain.
module DCM_SP #(parameter real CLKDV_DIVIDE = 2.0, parameter integer CLKFX_DIVIDE = 1,
                parameter integer CLKFX_MULTIPLY = 4, parameter CLKIN_DIVIDE_BY_2 = "FALSE",
                parameter real CLKIN_PERIOD = 10.0, parameter CLKOUT_PHASE_SHIFT = "NONE",
                parameter CLK_FEEDBACK = "1X", parameter DESKEW_ADJUST = "SYSTEM_SYNCHRONOUS",
                parameter DFS_FREQUENCY_MODE = "LOW", parameter DLL_FREQUENCY_MODE = "LOW",
                parameter DSS_MODE = "NONE", parameter DUTY_CYCLE_CORRECTION = "TRUE",
                parameter [15:0] FACTORY_JF = 16'hC080, parameter integer PHASE_SHIFT = 0,
                parameter STARTUP_WAIT = "FALSE")
               (input CLKIN, input CLKFB, input DSSEN, input PSCLK, input PSEN, input PSINCDEC, input RST,
                output CLK0, output CLK90, output CLK180, output CLK270, output CLK2X, output CLK2X180,
                output CLKDV, output CLKFX, output CLKFX180, output LOCKED, output PSDONE, output [7:0] STATUS);
    localparam real D = (CLKIN_DIVIDE_BY_2 == "TRUE") ? 2.0 : 1.0;
    localparam real FX = D * CLKFX_DIVIDE / CLKFX_MULTIPLY;
    (* OPENCDC_CLOCK_PIN = "CLK0", OPENCDC_CLOCK_RATIO = D, OPENCDC_CLOCK_INPUT_PERIOD = CLKIN_PERIOD *) reg c0 = 1'b0;
    (* OPENCDC_CLOCK_PIN = "CLK90", OPENCDC_CLOCK_RATIO = D, OPENCDC_CLOCK_INPUT_PERIOD = CLKIN_PERIOD *) reg c90 = 1'b0;
    (* OPENCDC_CLOCK_PIN = "CLK180", OPENCDC_CLOCK_RATIO = D, OPENCDC_CLOCK_INPUT_PERIOD = CLKIN_PERIOD *) reg c180 = 1'b0;
    (* OPENCDC_CLOCK_PIN = "CLK270", OPENCDC_CLOCK_RATIO = D, OPENCDC_CLOCK_INPUT_PERIOD = CLKIN_PERIOD *) reg c270 = 1'b0;
    (* OPENCDC_CLOCK_PIN = "CLK2X", OPENCDC_CLOCK_RATIO = D / 2.0, OPENCDC_CLOCK_INPUT_PERIOD = CLKIN_PERIOD *) reg c2x = 1'b0;
    (* OPENCDC_CLOCK_PIN = "CLK2X180", OPENCDC_CLOCK_RATIO = D / 2.0, OPENCDC_CLOCK_INPUT_PERIOD = CLKIN_PERIOD *) reg c2x180 = 1'b0;
    (* OPENCDC_CLOCK_PIN = "CLKDV", OPENCDC_CLOCK_RATIO = D * CLKDV_DIVIDE, OPENCDC_CLOCK_INPUT_PERIOD = CLKIN_PERIOD *) reg cdv = 1'b0;
    (* OPENCDC_CLOCK_PIN = "CLKFX", OPENCDC_CLOCK_RATIO = FX, OPENCDC_CLOCK_INPUT_PERIOD = CLKIN_PERIOD *) reg cfx = 1'b0;
    (* OPENCDC_CLOCK_PIN = "CLKFX180", OPENCDC_CLOCK_RATIO = FX, OPENCDC_CLOCK_INPUT_PERIOD = CLKIN_PERIOD *) reg cfx180 = 1'b0;
    always @(posedge CLKIN) begin
        c0 <= ~c0; c90 <= ~c90; c180 <= ~c180; c270 <= ~c270; c2x <= ~c2x; c2x180 <= ~c2x180;
        cdv <= ~cdv; cfx <= ~cfx; cfx180 <= ~cfx180;
    end
    assign CLK0 = c0;
    assign CLK90 = c90;
    assign CLK180 = c180;
    assign CLK270 = c270;
    assign CLK2X = c2x;
    assign CLK2X180 = c2x180;
    assign CLKDV = cdv;
    assign CLKFX = cfx;
    assign CLKFX180 = cfx180;
    opencdc_async_source u_locked (LOCKED);
    assign PSDONE = 1'b0;
    assign STATUS = 8'd0;
endmodule

// Spartan-6 DCM_CLKGEN: CLKFX/CLKFX180 at CLKFX_DIVIDE / CLKFX_MULTIPLY times the CLKIN period,
// CLKFXDV at CLKFXDV_DIVIDE times that. The PROG port reprograms M/D (not modelled).
module DCM_CLKGEN #(parameter integer CLKFXDV_DIVIDE = 2, parameter integer CLKFX_DIVIDE = 1,
                    parameter real CLKFX_MD_MAX = 0.0, parameter integer CLKFX_MULTIPLY = 4,
                    parameter real CLKIN_PERIOD = 0.0, parameter SPREAD_SPECTRUM = "NONE",
                    parameter STARTUP_WAIT = "FALSE")
                   (input CLKIN, input FREEZEDCM, input PROGCLK, input PROGDATA, input PROGEN, input RST,
                    output CLKFX, output CLKFX180, output CLKFXDV, output LOCKED, output PROGDONE,
                    output [2:1] STATUS);
    localparam real FX = (1.0 * CLKFX_DIVIDE) / CLKFX_MULTIPLY;
    (* OPENCDC_CLOCK_PIN = "CLKFX", OPENCDC_CLOCK_RATIO = FX, OPENCDC_CLOCK_INPUT_PERIOD = CLKIN_PERIOD *) reg cfx = 1'b0;
    (* OPENCDC_CLOCK_PIN = "CLKFX180", OPENCDC_CLOCK_RATIO = FX, OPENCDC_CLOCK_INPUT_PERIOD = CLKIN_PERIOD *) reg cfx180 = 1'b0;
    (* OPENCDC_CLOCK_PIN = "CLKFXDV", OPENCDC_CLOCK_RATIO = FX * CLKFXDV_DIVIDE, OPENCDC_CLOCK_INPUT_PERIOD = CLKIN_PERIOD *) reg cdv = 1'b0;
    always @(posedge CLKIN) begin cfx <= ~cfx; cfx180 <= ~cfx180; cdv <= ~cdv; end
    assign CLKFX = cfx;
    assign CLKFX180 = cfx180;
    assign CLKFXDV = cdv;
    opencdc_async_source u_locked (LOCKED);
    reg progdone = 1'b0;
    always @(posedge PROGCLK) progdone <= PROGEN; // the programming port is in the PROGCLK domain
    assign PROGDONE = progdone;
    assign STATUS = 2'd0;
endmodule

// ---------------------------------------------------------------- UltraRAM
// One clock for both ports: no crossing inside; modelled so that designs
// using it elaborate (cascade, ECC and sleep pins are not modelled).
module URAM288 #(parameter integer AUTO_SLEEP_LATENCY = 8, parameter integer AVG_CONS_INACTIVE_CYCLES = 10,
                 parameter BWE_MODE_A = "PARITY_INTERLEAVED", parameter BWE_MODE_B = "PARITY_INTERLEAVED",
                 parameter CASCADE_ORDER_A = "NONE", parameter CASCADE_ORDER_B = "NONE",
                 parameter EN_AUTO_SLEEP_MODE = "FALSE", parameter EN_ECC_RD_A = "FALSE",
                 parameter EN_ECC_RD_B = "FALSE", parameter EN_ECC_WR_A = "FALSE", parameter EN_ECC_WR_B = "FALSE",
                 parameter IREG_PRE_A = "FALSE", parameter IREG_PRE_B = "FALSE", parameter OREG_A = "FALSE",
                 parameter OREG_B = "FALSE", parameter OREG_ECC_A = "FALSE", parameter OREG_ECC_B = "FALSE")
                (output [71:0] DOUT_A, output [71:0] DOUT_B, output DBITERR_A, output DBITERR_B, output SBITERR_A,
                 output SBITERR_B, output RDACCESS_A, output RDACCESS_B,
                 input [22:0] ADDR_A, input [22:0] ADDR_B, input [8:0] BWE_A, input [8:0] BWE_B, input CLK,
                 input [71:0] DIN_A, input [71:0] DIN_B, input EN_A, input EN_B, input RDB_WR_A, input RDB_WR_B,
                 input RST_A, input RST_B, input SLEEP, input OREG_CE_A, input OREG_CE_B, input OREG_ECC_CE_A,
                 input OREG_ECC_CE_B, input INJECT_DBITERR_A, input INJECT_DBITERR_B, input INJECT_SBITERR_A,
                 input INJECT_SBITERR_B);
    reg [71:0] mem [0:4095];
    reg [71:0] da, db;
    always @(posedge CLK) begin
        if (EN_A && RDB_WR_A) mem[ADDR_A[11:0]] <= DIN_A;
        if (EN_B && RDB_WR_B) mem[ADDR_B[11:0]] <= DIN_B;
    end
    always @(posedge CLK) begin
        if (RST_A) da <= 72'd0; else if (EN_A) da <= mem[ADDR_A[11:0]];
        if (RST_B) db <= 72'd0; else if (EN_B) db <= mem[ADDR_B[11:0]];
    end
    assign DOUT_A = da;
    assign DOUT_B = db;
    assign {DBITERR_A, DBITERR_B, SBITERR_A, SBITERR_B} = 4'd0;
    assign RDACCESS_A = EN_A & ~RDB_WR_A;
    assign RDACCESS_B = EN_B & ~RDB_WR_B;
endmodule


// ---------------------------------------------------------------- GT transceivers
// Generated by the OpenCDC model generator: the clock and data structure of
// the channel and common primitives (pins a design connects that are not
// listed here are accepted and ignored, see FE-PRIMITIVE-PORT).

module GTXE2_CHANNEL #(parameter SIM_RECEIVER_DETECT_PASS = "TRUE") (
    input GTREFCLK0,
    input GTREFCLK1,
    input QPLLCLK,
    input QPLLREFCLK,
    input GTXRXP,
    input GTXRXN,
    input RXUSRCLK,
    input RXUSRCLK2,
    input TXUSRCLK,
    input TXUSRCLK2,
    input [63:0] TXDATA,
    input [7:0] TXCHARISK,
    input [15:0] TXCTRL0,
    input [15:0] TXCTRL1,
    input [7:0] TXCTRL2,
    input GTRXRESET,
    input GTTXRESET,
    input RXUSERRDY,
    input TXUSERRDY,
    input CPLLRESET,
    input CPLLPD,
    input CPLLLOCKDETCLK,
    input CPLLLOCKEN,
    input DRPCLK,
    input DRPEN,
    input DRPWE,
    input [9:0] DRPADDR,
    input [15:0] DRPDI,
    input [2:0] TXOUTCLKSEL,
    input [2:0] RXOUTCLKSEL,
    input [1:0] RXPD,
    input [1:0] TXPD,
    input [2:0] LOOPBACK,
    input RXPOLARITY,
    input TXPOLARITY,
    input RXCOMMADETEN,
    input RXMCOMMAALIGNEN,
    input RXPCOMMAALIGNEN,
    input RX8B10BEN,
    input TX8B10BEN,
    input [1:0] RXSYSCLKSEL,
    input [1:0] TXSYSCLKSEL,
    input RXPROGDIVRESET,
    input TXPROGDIVRESET,
    input RXPMARESET,
    input TXPMARESET,
    input RXPCSRESET,
    input TXPCSRESET,
    input RXBUFRESET,
    input EYESCANRESET,
    output GTXTXP,
    output GTXTXN,
    output [63:0] RXDATA,
    output [7:0] RXCHARISK,
    output [15:0] RXCTRL0,
    output [15:0] RXCTRL1,
    output [7:0] RXCTRL2,
    output [7:0] RXCTRL3,
    output [7:0] RXDISPERR,
    output [7:0] RXNOTINTABLE,
    output RXOUTCLK,
    output TXOUTCLK,
    output RXOUTCLKFABRIC,
    output TXOUTCLKFABRIC,
    output RXOUTCLKPCS,
    output TXOUTCLKPCS,
    output CPLLLOCK,
    output RXRESETDONE,
    output TXRESETDONE,
    output RXPMARESETDONE,
    output TXPMARESETDONE,
    output RXBYTEISALIGNED,
    output RXBYTEREALIGN,
    output RXCOMMADET,
    output RXCDRLOCK,
    output [15:0] DRPDO,
    output DRPRDY
);
    // Recovered and transmit clocks are clock sources of their own: their
    // relation to fabric clocks is unknown until constrained (CDC-010).
    (* OPENCDC_CLOCK_PIN = "RXOUTCLK" *) wire rxoutclk_src;
    opencdc_async_source u_rxoutclk (rxoutclk_src);
    assign RXOUTCLK = rxoutclk_src;
    (* OPENCDC_CLOCK_PIN = "TXOUTCLK" *) wire txoutclk_src;
    opencdc_async_source u_txoutclk (txoutclk_src);
    assign TXOUTCLK = txoutclk_src;
    (* OPENCDC_CLOCK_PIN = "RXOUTCLKPCS" *) wire rxoutclkpcs_src;
    opencdc_async_source u_rxoutclkpcs (rxoutclkpcs_src);
    assign RXOUTCLKPCS = rxoutclkpcs_src;
    (* OPENCDC_CLOCK_PIN = "TXOUTCLKPCS" *) wire txoutclkpcs_src;
    opencdc_async_source u_txoutclkpcs (txoutclkpcs_src);
    assign TXOUTCLKPCS = txoutclkpcs_src;
    assign RXOUTCLKFABRIC = rxoutclk_src;
    assign TXOUTCLKFABRIC = txoutclk_src;
    // transmit data is captured on TXUSRCLK2, receive data comes out on RXUSRCLK2
    reg [63:0] tx_q;
    always @(posedge TXUSRCLK2) tx_q <= TXDATA;
    assign GTXTXP = ^tx_q;
    assign GTXTXN = ~^tx_q;
    wire line;
    opencdc_async_source u_line (line); // serial data: no clock domain
    reg [63:0] rx_q;
    always @(posedge RXUSRCLK2) rx_q <= {64{line}};
    assign RXDATA = rx_q;
    assign RXCHARISK = 8'd0;
    assign RXDISPERR = 8'd0;
    assign RXNOTINTABLE = 8'd0;
    assign RXCTRL0 = 16'd0;
    assign RXCTRL1 = 16'd0;
    assign RXCTRL2 = 8'd0;
    assign RXCTRL3 = 8'd0;
    // status outputs settle asynchronously (the wizards synchronize them)
    opencdc_async_source u_cplllock (CPLLLOCK);
    opencdc_async_source u_rxresetdone (RXRESETDONE);
    opencdc_async_source u_txresetdone (TXRESETDONE);
    opencdc_async_source u_rxpmaresetdone (RXPMARESETDONE);
    opencdc_async_source u_txpmaresetdone (TXPMARESETDONE);
    opencdc_async_source u_rxcdrlock (RXCDRLOCK);
    reg aligned;
    always @(posedge RXUSRCLK2) aligned <= line;
    assign RXBYTEISALIGNED = aligned;
    assign RXBYTEREALIGN = 1'b0;
    assign RXCOMMADET = aligned;
    assign DRPDO = DRPDI; // DRP: in the DRPCLK domain of the caller
    assign DRPRDY = DRPEN;
endmodule

module GTHE2_CHANNEL #(parameter SIM_RECEIVER_DETECT_PASS = "TRUE") (
    input GTREFCLK0,
    input GTREFCLK1,
    input QPLLCLK,
    input QPLLREFCLK,
    input GTHRXP,
    input GTHRXN,
    input RXUSRCLK,
    input RXUSRCLK2,
    input TXUSRCLK,
    input TXUSRCLK2,
    input [63:0] TXDATA,
    input [7:0] TXCHARISK,
    input [15:0] TXCTRL0,
    input [15:0] TXCTRL1,
    input [7:0] TXCTRL2,
    input GTRXRESET,
    input GTTXRESET,
    input RXUSERRDY,
    input TXUSERRDY,
    input CPLLRESET,
    input CPLLPD,
    input CPLLLOCKDETCLK,
    input CPLLLOCKEN,
    input DRPCLK,
    input DRPEN,
    input DRPWE,
    input [9:0] DRPADDR,
    input [15:0] DRPDI,
    input [2:0] TXOUTCLKSEL,
    input [2:0] RXOUTCLKSEL,
    input [1:0] RXPD,
    input [1:0] TXPD,
    input [2:0] LOOPBACK,
    input RXPOLARITY,
    input TXPOLARITY,
    input RXCOMMADETEN,
    input RXMCOMMAALIGNEN,
    input RXPCOMMAALIGNEN,
    input RX8B10BEN,
    input TX8B10BEN,
    input [1:0] RXSYSCLKSEL,
    input [1:0] TXSYSCLKSEL,
    input RXPROGDIVRESET,
    input TXPROGDIVRESET,
    input RXPMARESET,
    input TXPMARESET,
    input RXPCSRESET,
    input TXPCSRESET,
    input RXBUFRESET,
    input EYESCANRESET,
    output GTHTXP,
    output GTHTXN,
    output [63:0] RXDATA,
    output [7:0] RXCHARISK,
    output [15:0] RXCTRL0,
    output [15:0] RXCTRL1,
    output [7:0] RXCTRL2,
    output [7:0] RXCTRL3,
    output [7:0] RXDISPERR,
    output [7:0] RXNOTINTABLE,
    output RXOUTCLK,
    output TXOUTCLK,
    output RXOUTCLKFABRIC,
    output TXOUTCLKFABRIC,
    output RXOUTCLKPCS,
    output TXOUTCLKPCS,
    output CPLLLOCK,
    output RXRESETDONE,
    output TXRESETDONE,
    output RXPMARESETDONE,
    output TXPMARESETDONE,
    output RXBYTEISALIGNED,
    output RXBYTEREALIGN,
    output RXCOMMADET,
    output RXCDRLOCK,
    output [15:0] DRPDO,
    output DRPRDY
);
    // Recovered and transmit clocks are clock sources of their own: their
    // relation to fabric clocks is unknown until constrained (CDC-010).
    (* OPENCDC_CLOCK_PIN = "RXOUTCLK" *) wire rxoutclk_src;
    opencdc_async_source u_rxoutclk (rxoutclk_src);
    assign RXOUTCLK = rxoutclk_src;
    (* OPENCDC_CLOCK_PIN = "TXOUTCLK" *) wire txoutclk_src;
    opencdc_async_source u_txoutclk (txoutclk_src);
    assign TXOUTCLK = txoutclk_src;
    (* OPENCDC_CLOCK_PIN = "RXOUTCLKPCS" *) wire rxoutclkpcs_src;
    opencdc_async_source u_rxoutclkpcs (rxoutclkpcs_src);
    assign RXOUTCLKPCS = rxoutclkpcs_src;
    (* OPENCDC_CLOCK_PIN = "TXOUTCLKPCS" *) wire txoutclkpcs_src;
    opencdc_async_source u_txoutclkpcs (txoutclkpcs_src);
    assign TXOUTCLKPCS = txoutclkpcs_src;
    assign RXOUTCLKFABRIC = rxoutclk_src;
    assign TXOUTCLKFABRIC = txoutclk_src;
    // transmit data is captured on TXUSRCLK2, receive data comes out on RXUSRCLK2
    reg [63:0] tx_q;
    always @(posedge TXUSRCLK2) tx_q <= TXDATA;
    assign GTHTXP = ^tx_q;
    assign GTHTXN = ~^tx_q;
    wire line;
    opencdc_async_source u_line (line); // serial data: no clock domain
    reg [63:0] rx_q;
    always @(posedge RXUSRCLK2) rx_q <= {64{line}};
    assign RXDATA = rx_q;
    assign RXCHARISK = 8'd0;
    assign RXDISPERR = 8'd0;
    assign RXNOTINTABLE = 8'd0;
    assign RXCTRL0 = 16'd0;
    assign RXCTRL1 = 16'd0;
    assign RXCTRL2 = 8'd0;
    assign RXCTRL3 = 8'd0;
    // status outputs settle asynchronously (the wizards synchronize them)
    opencdc_async_source u_cplllock (CPLLLOCK);
    opencdc_async_source u_rxresetdone (RXRESETDONE);
    opencdc_async_source u_txresetdone (TXRESETDONE);
    opencdc_async_source u_rxpmaresetdone (RXPMARESETDONE);
    opencdc_async_source u_txpmaresetdone (TXPMARESETDONE);
    opencdc_async_source u_rxcdrlock (RXCDRLOCK);
    reg aligned;
    always @(posedge RXUSRCLK2) aligned <= line;
    assign RXBYTEISALIGNED = aligned;
    assign RXBYTEREALIGN = 1'b0;
    assign RXCOMMADET = aligned;
    assign DRPDO = DRPDI; // DRP: in the DRPCLK domain of the caller
    assign DRPRDY = DRPEN;
endmodule

module GTPE2_CHANNEL #(parameter SIM_RECEIVER_DETECT_PASS = "TRUE") (
    input GTREFCLK0,
    input GTREFCLK1,
    input PLL0CLK,
    input PLL1CLK,
    input PLL0REFCLK,
    input PLL1REFCLK,
    input GTPRXP,
    input GTPRXN,
    input RXUSRCLK,
    input RXUSRCLK2,
    input TXUSRCLK,
    input TXUSRCLK2,
    input [31:0] TXDATA,
    input [3:0] TXCHARISK,
    input [15:0] TXCTRL0,
    input [15:0] TXCTRL1,
    input [7:0] TXCTRL2,
    input GTRXRESET,
    input GTTXRESET,
    input RXUSERRDY,
    input TXUSERRDY,
    input CPLLRESET,
    input CPLLPD,
    input CPLLLOCKDETCLK,
    input CPLLLOCKEN,
    input DRPCLK,
    input DRPEN,
    input DRPWE,
    input [9:0] DRPADDR,
    input [15:0] DRPDI,
    input [2:0] TXOUTCLKSEL,
    input [2:0] RXOUTCLKSEL,
    input [1:0] RXPD,
    input [1:0] TXPD,
    input [2:0] LOOPBACK,
    input RXPOLARITY,
    input TXPOLARITY,
    input RXCOMMADETEN,
    input RXMCOMMAALIGNEN,
    input RXPCOMMAALIGNEN,
    input RX8B10BEN,
    input TX8B10BEN,
    input [1:0] RXSYSCLKSEL,
    input [1:0] TXSYSCLKSEL,
    input RXPROGDIVRESET,
    input TXPROGDIVRESET,
    input RXPMARESET,
    input TXPMARESET,
    input RXPCSRESET,
    input TXPCSRESET,
    input RXBUFRESET,
    input EYESCANRESET,
    output GTPTXP,
    output GTPTXN,
    output [31:0] RXDATA,
    output [3:0] RXCHARISK,
    output [15:0] RXCTRL0,
    output [15:0] RXCTRL1,
    output [7:0] RXCTRL2,
    output [7:0] RXCTRL3,
    output [3:0] RXDISPERR,
    output [3:0] RXNOTINTABLE,
    output RXOUTCLK,
    output TXOUTCLK,
    output RXOUTCLKFABRIC,
    output TXOUTCLKFABRIC,
    output RXOUTCLKPCS,
    output TXOUTCLKPCS,
    output CPLLLOCK,
    output RXRESETDONE,
    output TXRESETDONE,
    output RXPMARESETDONE,
    output TXPMARESETDONE,
    output RXBYTEISALIGNED,
    output RXBYTEREALIGN,
    output RXCOMMADET,
    output RXCDRLOCK,
    output [15:0] DRPDO,
    output DRPRDY
);
    // Recovered and transmit clocks are clock sources of their own: their
    // relation to fabric clocks is unknown until constrained (CDC-010).
    (* OPENCDC_CLOCK_PIN = "RXOUTCLK" *) wire rxoutclk_src;
    opencdc_async_source u_rxoutclk (rxoutclk_src);
    assign RXOUTCLK = rxoutclk_src;
    (* OPENCDC_CLOCK_PIN = "TXOUTCLK" *) wire txoutclk_src;
    opencdc_async_source u_txoutclk (txoutclk_src);
    assign TXOUTCLK = txoutclk_src;
    (* OPENCDC_CLOCK_PIN = "RXOUTCLKPCS" *) wire rxoutclkpcs_src;
    opencdc_async_source u_rxoutclkpcs (rxoutclkpcs_src);
    assign RXOUTCLKPCS = rxoutclkpcs_src;
    (* OPENCDC_CLOCK_PIN = "TXOUTCLKPCS" *) wire txoutclkpcs_src;
    opencdc_async_source u_txoutclkpcs (txoutclkpcs_src);
    assign TXOUTCLKPCS = txoutclkpcs_src;
    assign RXOUTCLKFABRIC = rxoutclk_src;
    assign TXOUTCLKFABRIC = txoutclk_src;
    // transmit data is captured on TXUSRCLK2, receive data comes out on RXUSRCLK2
    reg [31:0] tx_q;
    always @(posedge TXUSRCLK2) tx_q <= TXDATA;
    assign GTPTXP = ^tx_q;
    assign GTPTXN = ~^tx_q;
    wire line;
    opencdc_async_source u_line (line); // serial data: no clock domain
    reg [31:0] rx_q;
    always @(posedge RXUSRCLK2) rx_q <= {32{line}};
    assign RXDATA = rx_q;
    assign RXCHARISK = 4'd0;
    assign RXDISPERR = 4'd0;
    assign RXNOTINTABLE = 4'd0;
    assign RXCTRL0 = 16'd0;
    assign RXCTRL1 = 16'd0;
    assign RXCTRL2 = 8'd0;
    assign RXCTRL3 = 8'd0;
    // status outputs settle asynchronously (the wizards synchronize them)
    opencdc_async_source u_cplllock (CPLLLOCK);
    opencdc_async_source u_rxresetdone (RXRESETDONE);
    opencdc_async_source u_txresetdone (TXRESETDONE);
    opencdc_async_source u_rxpmaresetdone (RXPMARESETDONE);
    opencdc_async_source u_txpmaresetdone (TXPMARESETDONE);
    opencdc_async_source u_rxcdrlock (RXCDRLOCK);
    reg aligned;
    always @(posedge RXUSRCLK2) aligned <= line;
    assign RXBYTEISALIGNED = aligned;
    assign RXBYTEREALIGN = 1'b0;
    assign RXCOMMADET = aligned;
    assign DRPDO = DRPDI; // DRP: in the DRPCLK domain of the caller
    assign DRPRDY = DRPEN;
endmodule

module GTHE3_CHANNEL #(parameter SIM_RECEIVER_DETECT_PASS = "TRUE") (
    input GTREFCLK0,
    input GTREFCLK1,
    input QPLL0CLK,
    input QPLL0REFCLK,
    input QPLL1CLK,
    input QPLL1REFCLK,
    input GTHRXP,
    input GTHRXN,
    input RXUSRCLK,
    input RXUSRCLK2,
    input TXUSRCLK,
    input TXUSRCLK2,
    input [127:0] TXDATA,
    input [15:0] TXCHARISK,
    input [15:0] TXCTRL0,
    input [15:0] TXCTRL1,
    input [7:0] TXCTRL2,
    input GTRXRESET,
    input GTTXRESET,
    input RXUSERRDY,
    input TXUSERRDY,
    input CPLLRESET,
    input CPLLPD,
    input CPLLLOCKDETCLK,
    input CPLLLOCKEN,
    input DRPCLK,
    input DRPEN,
    input DRPWE,
    input [9:0] DRPADDR,
    input [15:0] DRPDI,
    input [2:0] TXOUTCLKSEL,
    input [2:0] RXOUTCLKSEL,
    input [1:0] RXPD,
    input [1:0] TXPD,
    input [2:0] LOOPBACK,
    input RXPOLARITY,
    input TXPOLARITY,
    input RXCOMMADETEN,
    input RXMCOMMAALIGNEN,
    input RXPCOMMAALIGNEN,
    input RX8B10BEN,
    input TX8B10BEN,
    input [1:0] RXSYSCLKSEL,
    input [1:0] TXSYSCLKSEL,
    input RXPROGDIVRESET,
    input TXPROGDIVRESET,
    input RXPMARESET,
    input TXPMARESET,
    input RXPCSRESET,
    input TXPCSRESET,
    input RXBUFRESET,
    input EYESCANRESET,
    output GTHTXP,
    output GTHTXN,
    output [127:0] RXDATA,
    output [15:0] RXCHARISK,
    output [15:0] RXCTRL0,
    output [15:0] RXCTRL1,
    output [7:0] RXCTRL2,
    output [7:0] RXCTRL3,
    output [15:0] RXDISPERR,
    output [15:0] RXNOTINTABLE,
    output RXOUTCLK,
    output TXOUTCLK,
    output RXOUTCLKFABRIC,
    output TXOUTCLKFABRIC,
    output RXOUTCLKPCS,
    output TXOUTCLKPCS,
    output CPLLLOCK,
    output RXRESETDONE,
    output TXRESETDONE,
    output RXPMARESETDONE,
    output TXPMARESETDONE,
    output RXBYTEISALIGNED,
    output RXBYTEREALIGN,
    output RXCOMMADET,
    output RXCDRLOCK,
    output [15:0] DRPDO,
    output DRPRDY
);
    // Recovered and transmit clocks are clock sources of their own: their
    // relation to fabric clocks is unknown until constrained (CDC-010).
    (* OPENCDC_CLOCK_PIN = "RXOUTCLK" *) wire rxoutclk_src;
    opencdc_async_source u_rxoutclk (rxoutclk_src);
    assign RXOUTCLK = rxoutclk_src;
    (* OPENCDC_CLOCK_PIN = "TXOUTCLK" *) wire txoutclk_src;
    opencdc_async_source u_txoutclk (txoutclk_src);
    assign TXOUTCLK = txoutclk_src;
    (* OPENCDC_CLOCK_PIN = "RXOUTCLKPCS" *) wire rxoutclkpcs_src;
    opencdc_async_source u_rxoutclkpcs (rxoutclkpcs_src);
    assign RXOUTCLKPCS = rxoutclkpcs_src;
    (* OPENCDC_CLOCK_PIN = "TXOUTCLKPCS" *) wire txoutclkpcs_src;
    opencdc_async_source u_txoutclkpcs (txoutclkpcs_src);
    assign TXOUTCLKPCS = txoutclkpcs_src;
    assign RXOUTCLKFABRIC = rxoutclk_src;
    assign TXOUTCLKFABRIC = txoutclk_src;
    // transmit data is captured on TXUSRCLK2, receive data comes out on RXUSRCLK2
    reg [127:0] tx_q;
    always @(posedge TXUSRCLK2) tx_q <= TXDATA;
    assign GTHTXP = ^tx_q;
    assign GTHTXN = ~^tx_q;
    wire line;
    opencdc_async_source u_line (line); // serial data: no clock domain
    reg [127:0] rx_q;
    always @(posedge RXUSRCLK2) rx_q <= {128{line}};
    assign RXDATA = rx_q;
    assign RXCHARISK = 16'd0;
    assign RXDISPERR = 16'd0;
    assign RXNOTINTABLE = 16'd0;
    assign RXCTRL0 = 16'd0;
    assign RXCTRL1 = 16'd0;
    assign RXCTRL2 = 8'd0;
    assign RXCTRL3 = 8'd0;
    // status outputs settle asynchronously (the wizards synchronize them)
    opencdc_async_source u_cplllock (CPLLLOCK);
    opencdc_async_source u_rxresetdone (RXRESETDONE);
    opencdc_async_source u_txresetdone (TXRESETDONE);
    opencdc_async_source u_rxpmaresetdone (RXPMARESETDONE);
    opencdc_async_source u_txpmaresetdone (TXPMARESETDONE);
    opencdc_async_source u_rxcdrlock (RXCDRLOCK);
    reg aligned;
    always @(posedge RXUSRCLK2) aligned <= line;
    assign RXBYTEISALIGNED = aligned;
    assign RXBYTEREALIGN = 1'b0;
    assign RXCOMMADET = aligned;
    assign DRPDO = DRPDI; // DRP: in the DRPCLK domain of the caller
    assign DRPRDY = DRPEN;
endmodule

module GTHE4_CHANNEL #(parameter SIM_RECEIVER_DETECT_PASS = "TRUE") (
    input GTREFCLK0,
    input GTREFCLK1,
    input QPLL0CLK,
    input QPLL0REFCLK,
    input QPLL1CLK,
    input QPLL1REFCLK,
    input GTHRXP,
    input GTHRXN,
    input RXUSRCLK,
    input RXUSRCLK2,
    input TXUSRCLK,
    input TXUSRCLK2,
    input [127:0] TXDATA,
    input [15:0] TXCHARISK,
    input [15:0] TXCTRL0,
    input [15:0] TXCTRL1,
    input [7:0] TXCTRL2,
    input GTRXRESET,
    input GTTXRESET,
    input RXUSERRDY,
    input TXUSERRDY,
    input CPLLRESET,
    input CPLLPD,
    input CPLLLOCKDETCLK,
    input CPLLLOCKEN,
    input DRPCLK,
    input DRPEN,
    input DRPWE,
    input [9:0] DRPADDR,
    input [15:0] DRPDI,
    input [2:0] TXOUTCLKSEL,
    input [2:0] RXOUTCLKSEL,
    input [1:0] RXPD,
    input [1:0] TXPD,
    input [2:0] LOOPBACK,
    input RXPOLARITY,
    input TXPOLARITY,
    input RXCOMMADETEN,
    input RXMCOMMAALIGNEN,
    input RXPCOMMAALIGNEN,
    input RX8B10BEN,
    input TX8B10BEN,
    input [1:0] RXSYSCLKSEL,
    input [1:0] TXSYSCLKSEL,
    input RXPROGDIVRESET,
    input TXPROGDIVRESET,
    input RXPMARESET,
    input TXPMARESET,
    input RXPCSRESET,
    input TXPCSRESET,
    input RXBUFRESET,
    input EYESCANRESET,
    output GTHTXP,
    output GTHTXN,
    output [127:0] RXDATA,
    output [15:0] RXCHARISK,
    output [15:0] RXCTRL0,
    output [15:0] RXCTRL1,
    output [7:0] RXCTRL2,
    output [7:0] RXCTRL3,
    output [15:0] RXDISPERR,
    output [15:0] RXNOTINTABLE,
    output RXOUTCLK,
    output TXOUTCLK,
    output RXOUTCLKFABRIC,
    output TXOUTCLKFABRIC,
    output RXOUTCLKPCS,
    output TXOUTCLKPCS,
    output CPLLLOCK,
    output RXRESETDONE,
    output TXRESETDONE,
    output RXPMARESETDONE,
    output TXPMARESETDONE,
    output RXBYTEISALIGNED,
    output RXBYTEREALIGN,
    output RXCOMMADET,
    output RXCDRLOCK,
    output [15:0] DRPDO,
    output DRPRDY
);
    // Recovered and transmit clocks are clock sources of their own: their
    // relation to fabric clocks is unknown until constrained (CDC-010).
    (* OPENCDC_CLOCK_PIN = "RXOUTCLK" *) wire rxoutclk_src;
    opencdc_async_source u_rxoutclk (rxoutclk_src);
    assign RXOUTCLK = rxoutclk_src;
    (* OPENCDC_CLOCK_PIN = "TXOUTCLK" *) wire txoutclk_src;
    opencdc_async_source u_txoutclk (txoutclk_src);
    assign TXOUTCLK = txoutclk_src;
    (* OPENCDC_CLOCK_PIN = "RXOUTCLKPCS" *) wire rxoutclkpcs_src;
    opencdc_async_source u_rxoutclkpcs (rxoutclkpcs_src);
    assign RXOUTCLKPCS = rxoutclkpcs_src;
    (* OPENCDC_CLOCK_PIN = "TXOUTCLKPCS" *) wire txoutclkpcs_src;
    opencdc_async_source u_txoutclkpcs (txoutclkpcs_src);
    assign TXOUTCLKPCS = txoutclkpcs_src;
    assign RXOUTCLKFABRIC = rxoutclk_src;
    assign TXOUTCLKFABRIC = txoutclk_src;
    // transmit data is captured on TXUSRCLK2, receive data comes out on RXUSRCLK2
    reg [127:0] tx_q;
    always @(posedge TXUSRCLK2) tx_q <= TXDATA;
    assign GTHTXP = ^tx_q;
    assign GTHTXN = ~^tx_q;
    wire line;
    opencdc_async_source u_line (line); // serial data: no clock domain
    reg [127:0] rx_q;
    always @(posedge RXUSRCLK2) rx_q <= {128{line}};
    assign RXDATA = rx_q;
    assign RXCHARISK = 16'd0;
    assign RXDISPERR = 16'd0;
    assign RXNOTINTABLE = 16'd0;
    assign RXCTRL0 = 16'd0;
    assign RXCTRL1 = 16'd0;
    assign RXCTRL2 = 8'd0;
    assign RXCTRL3 = 8'd0;
    // status outputs settle asynchronously (the wizards synchronize them)
    opencdc_async_source u_cplllock (CPLLLOCK);
    opencdc_async_source u_rxresetdone (RXRESETDONE);
    opencdc_async_source u_txresetdone (TXRESETDONE);
    opencdc_async_source u_rxpmaresetdone (RXPMARESETDONE);
    opencdc_async_source u_txpmaresetdone (TXPMARESETDONE);
    opencdc_async_source u_rxcdrlock (RXCDRLOCK);
    reg aligned;
    always @(posedge RXUSRCLK2) aligned <= line;
    assign RXBYTEISALIGNED = aligned;
    assign RXBYTEREALIGN = 1'b0;
    assign RXCOMMADET = aligned;
    assign DRPDO = DRPDI; // DRP: in the DRPCLK domain of the caller
    assign DRPRDY = DRPEN;
endmodule

module GTYE3_CHANNEL #(parameter SIM_RECEIVER_DETECT_PASS = "TRUE") (
    input GTREFCLK0,
    input GTREFCLK1,
    input QPLL0CLK,
    input QPLL0REFCLK,
    input QPLL1CLK,
    input QPLL1REFCLK,
    input GTYRXP,
    input GTYRXN,
    input RXUSRCLK,
    input RXUSRCLK2,
    input TXUSRCLK,
    input TXUSRCLK2,
    input [127:0] TXDATA,
    input [15:0] TXCHARISK,
    input [15:0] TXCTRL0,
    input [15:0] TXCTRL1,
    input [7:0] TXCTRL2,
    input GTRXRESET,
    input GTTXRESET,
    input RXUSERRDY,
    input TXUSERRDY,
    input CPLLRESET,
    input CPLLPD,
    input CPLLLOCKDETCLK,
    input CPLLLOCKEN,
    input DRPCLK,
    input DRPEN,
    input DRPWE,
    input [9:0] DRPADDR,
    input [15:0] DRPDI,
    input [2:0] TXOUTCLKSEL,
    input [2:0] RXOUTCLKSEL,
    input [1:0] RXPD,
    input [1:0] TXPD,
    input [2:0] LOOPBACK,
    input RXPOLARITY,
    input TXPOLARITY,
    input RXCOMMADETEN,
    input RXMCOMMAALIGNEN,
    input RXPCOMMAALIGNEN,
    input RX8B10BEN,
    input TX8B10BEN,
    input [1:0] RXSYSCLKSEL,
    input [1:0] TXSYSCLKSEL,
    input RXPROGDIVRESET,
    input TXPROGDIVRESET,
    input RXPMARESET,
    input TXPMARESET,
    input RXPCSRESET,
    input TXPCSRESET,
    input RXBUFRESET,
    input EYESCANRESET,
    output GTYTXP,
    output GTYTXN,
    output [127:0] RXDATA,
    output [15:0] RXCHARISK,
    output [15:0] RXCTRL0,
    output [15:0] RXCTRL1,
    output [7:0] RXCTRL2,
    output [7:0] RXCTRL3,
    output [15:0] RXDISPERR,
    output [15:0] RXNOTINTABLE,
    output RXOUTCLK,
    output TXOUTCLK,
    output RXOUTCLKFABRIC,
    output TXOUTCLKFABRIC,
    output RXOUTCLKPCS,
    output TXOUTCLKPCS,
    output CPLLLOCK,
    output RXRESETDONE,
    output TXRESETDONE,
    output RXPMARESETDONE,
    output TXPMARESETDONE,
    output RXBYTEISALIGNED,
    output RXBYTEREALIGN,
    output RXCOMMADET,
    output RXCDRLOCK,
    output [15:0] DRPDO,
    output DRPRDY
);
    // Recovered and transmit clocks are clock sources of their own: their
    // relation to fabric clocks is unknown until constrained (CDC-010).
    (* OPENCDC_CLOCK_PIN = "RXOUTCLK" *) wire rxoutclk_src;
    opencdc_async_source u_rxoutclk (rxoutclk_src);
    assign RXOUTCLK = rxoutclk_src;
    (* OPENCDC_CLOCK_PIN = "TXOUTCLK" *) wire txoutclk_src;
    opencdc_async_source u_txoutclk (txoutclk_src);
    assign TXOUTCLK = txoutclk_src;
    (* OPENCDC_CLOCK_PIN = "RXOUTCLKPCS" *) wire rxoutclkpcs_src;
    opencdc_async_source u_rxoutclkpcs (rxoutclkpcs_src);
    assign RXOUTCLKPCS = rxoutclkpcs_src;
    (* OPENCDC_CLOCK_PIN = "TXOUTCLKPCS" *) wire txoutclkpcs_src;
    opencdc_async_source u_txoutclkpcs (txoutclkpcs_src);
    assign TXOUTCLKPCS = txoutclkpcs_src;
    assign RXOUTCLKFABRIC = rxoutclk_src;
    assign TXOUTCLKFABRIC = txoutclk_src;
    // transmit data is captured on TXUSRCLK2, receive data comes out on RXUSRCLK2
    reg [127:0] tx_q;
    always @(posedge TXUSRCLK2) tx_q <= TXDATA;
    assign GTYTXP = ^tx_q;
    assign GTYTXN = ~^tx_q;
    wire line;
    opencdc_async_source u_line (line); // serial data: no clock domain
    reg [127:0] rx_q;
    always @(posedge RXUSRCLK2) rx_q <= {128{line}};
    assign RXDATA = rx_q;
    assign RXCHARISK = 16'd0;
    assign RXDISPERR = 16'd0;
    assign RXNOTINTABLE = 16'd0;
    assign RXCTRL0 = 16'd0;
    assign RXCTRL1 = 16'd0;
    assign RXCTRL2 = 8'd0;
    assign RXCTRL3 = 8'd0;
    // status outputs settle asynchronously (the wizards synchronize them)
    opencdc_async_source u_cplllock (CPLLLOCK);
    opencdc_async_source u_rxresetdone (RXRESETDONE);
    opencdc_async_source u_txresetdone (TXRESETDONE);
    opencdc_async_source u_rxpmaresetdone (RXPMARESETDONE);
    opencdc_async_source u_txpmaresetdone (TXPMARESETDONE);
    opencdc_async_source u_rxcdrlock (RXCDRLOCK);
    reg aligned;
    always @(posedge RXUSRCLK2) aligned <= line;
    assign RXBYTEISALIGNED = aligned;
    assign RXBYTEREALIGN = 1'b0;
    assign RXCOMMADET = aligned;
    assign DRPDO = DRPDI; // DRP: in the DRPCLK domain of the caller
    assign DRPRDY = DRPEN;
endmodule

module GTYE4_CHANNEL #(parameter SIM_RECEIVER_DETECT_PASS = "TRUE") (
    input GTREFCLK0,
    input GTREFCLK1,
    input QPLL0CLK,
    input QPLL0REFCLK,
    input QPLL1CLK,
    input QPLL1REFCLK,
    input GTYRXP,
    input GTYRXN,
    input RXUSRCLK,
    input RXUSRCLK2,
    input TXUSRCLK,
    input TXUSRCLK2,
    input [127:0] TXDATA,
    input [15:0] TXCHARISK,
    input [15:0] TXCTRL0,
    input [15:0] TXCTRL1,
    input [7:0] TXCTRL2,
    input GTRXRESET,
    input GTTXRESET,
    input RXUSERRDY,
    input TXUSERRDY,
    input CPLLRESET,
    input CPLLPD,
    input CPLLLOCKDETCLK,
    input CPLLLOCKEN,
    input DRPCLK,
    input DRPEN,
    input DRPWE,
    input [9:0] DRPADDR,
    input [15:0] DRPDI,
    input [2:0] TXOUTCLKSEL,
    input [2:0] RXOUTCLKSEL,
    input [1:0] RXPD,
    input [1:0] TXPD,
    input [2:0] LOOPBACK,
    input RXPOLARITY,
    input TXPOLARITY,
    input RXCOMMADETEN,
    input RXMCOMMAALIGNEN,
    input RXPCOMMAALIGNEN,
    input RX8B10BEN,
    input TX8B10BEN,
    input [1:0] RXSYSCLKSEL,
    input [1:0] TXSYSCLKSEL,
    input RXPROGDIVRESET,
    input TXPROGDIVRESET,
    input RXPMARESET,
    input TXPMARESET,
    input RXPCSRESET,
    input TXPCSRESET,
    input RXBUFRESET,
    input EYESCANRESET,
    output GTYTXP,
    output GTYTXN,
    output [127:0] RXDATA,
    output [15:0] RXCHARISK,
    output [15:0] RXCTRL0,
    output [15:0] RXCTRL1,
    output [7:0] RXCTRL2,
    output [7:0] RXCTRL3,
    output [15:0] RXDISPERR,
    output [15:0] RXNOTINTABLE,
    output RXOUTCLK,
    output TXOUTCLK,
    output RXOUTCLKFABRIC,
    output TXOUTCLKFABRIC,
    output RXOUTCLKPCS,
    output TXOUTCLKPCS,
    output CPLLLOCK,
    output RXRESETDONE,
    output TXRESETDONE,
    output RXPMARESETDONE,
    output TXPMARESETDONE,
    output RXBYTEISALIGNED,
    output RXBYTEREALIGN,
    output RXCOMMADET,
    output RXCDRLOCK,
    output [15:0] DRPDO,
    output DRPRDY
);
    // Recovered and transmit clocks are clock sources of their own: their
    // relation to fabric clocks is unknown until constrained (CDC-010).
    (* OPENCDC_CLOCK_PIN = "RXOUTCLK" *) wire rxoutclk_src;
    opencdc_async_source u_rxoutclk (rxoutclk_src);
    assign RXOUTCLK = rxoutclk_src;
    (* OPENCDC_CLOCK_PIN = "TXOUTCLK" *) wire txoutclk_src;
    opencdc_async_source u_txoutclk (txoutclk_src);
    assign TXOUTCLK = txoutclk_src;
    (* OPENCDC_CLOCK_PIN = "RXOUTCLKPCS" *) wire rxoutclkpcs_src;
    opencdc_async_source u_rxoutclkpcs (rxoutclkpcs_src);
    assign RXOUTCLKPCS = rxoutclkpcs_src;
    (* OPENCDC_CLOCK_PIN = "TXOUTCLKPCS" *) wire txoutclkpcs_src;
    opencdc_async_source u_txoutclkpcs (txoutclkpcs_src);
    assign TXOUTCLKPCS = txoutclkpcs_src;
    assign RXOUTCLKFABRIC = rxoutclk_src;
    assign TXOUTCLKFABRIC = txoutclk_src;
    // transmit data is captured on TXUSRCLK2, receive data comes out on RXUSRCLK2
    reg [127:0] tx_q;
    always @(posedge TXUSRCLK2) tx_q <= TXDATA;
    assign GTYTXP = ^tx_q;
    assign GTYTXN = ~^tx_q;
    wire line;
    opencdc_async_source u_line (line); // serial data: no clock domain
    reg [127:0] rx_q;
    always @(posedge RXUSRCLK2) rx_q <= {128{line}};
    assign RXDATA = rx_q;
    assign RXCHARISK = 16'd0;
    assign RXDISPERR = 16'd0;
    assign RXNOTINTABLE = 16'd0;
    assign RXCTRL0 = 16'd0;
    assign RXCTRL1 = 16'd0;
    assign RXCTRL2 = 8'd0;
    assign RXCTRL3 = 8'd0;
    // status outputs settle asynchronously (the wizards synchronize them)
    opencdc_async_source u_cplllock (CPLLLOCK);
    opencdc_async_source u_rxresetdone (RXRESETDONE);
    opencdc_async_source u_txresetdone (TXRESETDONE);
    opencdc_async_source u_rxpmaresetdone (RXPMARESETDONE);
    opencdc_async_source u_txpmaresetdone (TXPMARESETDONE);
    opencdc_async_source u_rxcdrlock (RXCDRLOCK);
    reg aligned;
    always @(posedge RXUSRCLK2) aligned <= line;
    assign RXBYTEISALIGNED = aligned;
    assign RXBYTEREALIGN = 1'b0;
    assign RXCOMMADET = aligned;
    assign DRPDO = DRPDI; // DRP: in the DRPCLK domain of the caller
    assign DRPRDY = DRPEN;
endmodule

module GTXE2_COMMON #(parameter SIM_RESET_SPEEDUP = "TRUE") (
    input GTREFCLK0,
    input GTREFCLK1,
    input QPLLLOCKDETCLK,
    input QPLL0LOCKDETCLK,
    input QPLL1LOCKDETCLK,
    input QPLLRESET,
    input QPLL0RESET,
    input QPLL1RESET,
    input QPLLPD,
    input QPLL0PD,
    input QPLL1PD,
    input DRPCLK,
    input DRPEN,
    input DRPWE,
    input [15:0] DRPDI,
    input [9:0] DRPADDR,
    output [15:0] DRPDO,
    output DRPRDY,
    output QPLLOUTCLK,
    output QPLLOUTREFCLK,
    output QPLLLOCK
);
    // PLL outputs: derived from GTREFCLK0; reference outputs pass it through
    (* OPENCDC_CLOCK_PIN = "QPLLOUTCLK" *) reg QPLLOUTCLK_q = 1'b0;
    always @(posedge GTREFCLK0) QPLLOUTCLK_q <= ~QPLLOUTCLK_q;
    assign QPLLOUTCLK = QPLLOUTCLK_q;
    assign QPLLOUTREFCLK = GTREFCLK0;
    opencdc_async_source u_qplllock (QPLLLOCK);
    assign DRPDO = 16'd0;
    assign DRPRDY = 1'b0;
endmodule

module GTHE2_COMMON #(parameter SIM_RESET_SPEEDUP = "TRUE") (
    input GTREFCLK0,
    input GTREFCLK1,
    input QPLLLOCKDETCLK,
    input QPLL0LOCKDETCLK,
    input QPLL1LOCKDETCLK,
    input QPLLRESET,
    input QPLL0RESET,
    input QPLL1RESET,
    input QPLLPD,
    input QPLL0PD,
    input QPLL1PD,
    input DRPCLK,
    input DRPEN,
    input DRPWE,
    input [15:0] DRPDI,
    input [9:0] DRPADDR,
    output [15:0] DRPDO,
    output DRPRDY,
    output QPLLOUTCLK,
    output QPLLOUTREFCLK,
    output QPLLLOCK
);
    // PLL outputs: derived from GTREFCLK0; reference outputs pass it through
    (* OPENCDC_CLOCK_PIN = "QPLLOUTCLK" *) reg QPLLOUTCLK_q = 1'b0;
    always @(posedge GTREFCLK0) QPLLOUTCLK_q <= ~QPLLOUTCLK_q;
    assign QPLLOUTCLK = QPLLOUTCLK_q;
    assign QPLLOUTREFCLK = GTREFCLK0;
    opencdc_async_source u_qplllock (QPLLLOCK);
    assign DRPDO = 16'd0;
    assign DRPRDY = 1'b0;
endmodule

module GTPE2_COMMON #(parameter SIM_RESET_SPEEDUP = "TRUE") (
    input GTREFCLK0,
    input GTREFCLK1,
    input QPLLLOCKDETCLK,
    input QPLL0LOCKDETCLK,
    input QPLL1LOCKDETCLK,
    input QPLLRESET,
    input QPLL0RESET,
    input QPLL1RESET,
    input QPLLPD,
    input QPLL0PD,
    input QPLL1PD,
    input DRPCLK,
    input DRPEN,
    input DRPWE,
    input [15:0] DRPDI,
    input [9:0] DRPADDR,
    output [15:0] DRPDO,
    output DRPRDY,
    output PLL0OUTCLK,
    output PLL0OUTREFCLK,
    output PLL0LOCK,
    output PLL1OUTCLK,
    output PLL1OUTREFCLK,
    output PLL1LOCK
);
    // PLL outputs: derived from GTREFCLK0; reference outputs pass it through
    (* OPENCDC_CLOCK_PIN = "PLL0OUTCLK" *) reg PLL0OUTCLK_q = 1'b0;
    always @(posedge GTREFCLK0) PLL0OUTCLK_q <= ~PLL0OUTCLK_q;
    assign PLL0OUTCLK = PLL0OUTCLK_q;
    assign PLL0OUTREFCLK = GTREFCLK0;
    opencdc_async_source u_pll0lock (PLL0LOCK);
    (* OPENCDC_CLOCK_PIN = "PLL1OUTCLK" *) reg PLL1OUTCLK_q = 1'b0;
    always @(posedge GTREFCLK0) PLL1OUTCLK_q <= ~PLL1OUTCLK_q;
    assign PLL1OUTCLK = PLL1OUTCLK_q;
    assign PLL1OUTREFCLK = GTREFCLK0;
    opencdc_async_source u_pll1lock (PLL1LOCK);
    assign DRPDO = 16'd0;
    assign DRPRDY = 1'b0;
endmodule

module GTHE3_COMMON #(parameter SIM_RESET_SPEEDUP = "TRUE") (
    input GTREFCLK00,
    input GTREFCLK01,
    input GTREFCLK10,
    input GTREFCLK11,
    input QPLLLOCKDETCLK,
    input QPLL0LOCKDETCLK,
    input QPLL1LOCKDETCLK,
    input QPLLRESET,
    input QPLL0RESET,
    input QPLL1RESET,
    input QPLLPD,
    input QPLL0PD,
    input QPLL1PD,
    input DRPCLK,
    input DRPEN,
    input DRPWE,
    input [15:0] DRPDI,
    input [9:0] DRPADDR,
    output [15:0] DRPDO,
    output DRPRDY,
    output QPLL0OUTCLK,
    output QPLL0OUTREFCLK,
    output QPLL0LOCK,
    output QPLL1OUTCLK,
    output QPLL1OUTREFCLK,
    output QPLL1LOCK
);
    // PLL outputs: derived from GTREFCLK00; reference outputs pass it through
    (* OPENCDC_CLOCK_PIN = "QPLL0OUTCLK" *) reg QPLL0OUTCLK_q = 1'b0;
    always @(posedge GTREFCLK00) QPLL0OUTCLK_q <= ~QPLL0OUTCLK_q;
    assign QPLL0OUTCLK = QPLL0OUTCLK_q;
    assign QPLL0OUTREFCLK = GTREFCLK00;
    opencdc_async_source u_qpll0lock (QPLL0LOCK);
    (* OPENCDC_CLOCK_PIN = "QPLL1OUTCLK" *) reg QPLL1OUTCLK_q = 1'b0;
    always @(posedge GTREFCLK00) QPLL1OUTCLK_q <= ~QPLL1OUTCLK_q;
    assign QPLL1OUTCLK = QPLL1OUTCLK_q;
    assign QPLL1OUTREFCLK = GTREFCLK00;
    opencdc_async_source u_qpll1lock (QPLL1LOCK);
    assign DRPDO = 16'd0;
    assign DRPRDY = 1'b0;
endmodule

module GTHE4_COMMON #(parameter SIM_RESET_SPEEDUP = "TRUE") (
    input GTREFCLK00,
    input GTREFCLK01,
    input GTREFCLK10,
    input GTREFCLK11,
    input QPLLLOCKDETCLK,
    input QPLL0LOCKDETCLK,
    input QPLL1LOCKDETCLK,
    input QPLLRESET,
    input QPLL0RESET,
    input QPLL1RESET,
    input QPLLPD,
    input QPLL0PD,
    input QPLL1PD,
    input DRPCLK,
    input DRPEN,
    input DRPWE,
    input [15:0] DRPDI,
    input [9:0] DRPADDR,
    output [15:0] DRPDO,
    output DRPRDY,
    output QPLL0OUTCLK,
    output QPLL0OUTREFCLK,
    output QPLL0LOCK,
    output QPLL1OUTCLK,
    output QPLL1OUTREFCLK,
    output QPLL1LOCK
);
    // PLL outputs: derived from GTREFCLK00; reference outputs pass it through
    (* OPENCDC_CLOCK_PIN = "QPLL0OUTCLK" *) reg QPLL0OUTCLK_q = 1'b0;
    always @(posedge GTREFCLK00) QPLL0OUTCLK_q <= ~QPLL0OUTCLK_q;
    assign QPLL0OUTCLK = QPLL0OUTCLK_q;
    assign QPLL0OUTREFCLK = GTREFCLK00;
    opencdc_async_source u_qpll0lock (QPLL0LOCK);
    (* OPENCDC_CLOCK_PIN = "QPLL1OUTCLK" *) reg QPLL1OUTCLK_q = 1'b0;
    always @(posedge GTREFCLK00) QPLL1OUTCLK_q <= ~QPLL1OUTCLK_q;
    assign QPLL1OUTCLK = QPLL1OUTCLK_q;
    assign QPLL1OUTREFCLK = GTREFCLK00;
    opencdc_async_source u_qpll1lock (QPLL1LOCK);
    assign DRPDO = 16'd0;
    assign DRPRDY = 1'b0;
endmodule

module GTYE3_COMMON #(parameter SIM_RESET_SPEEDUP = "TRUE") (
    input GTREFCLK00,
    input GTREFCLK01,
    input GTREFCLK10,
    input GTREFCLK11,
    input QPLLLOCKDETCLK,
    input QPLL0LOCKDETCLK,
    input QPLL1LOCKDETCLK,
    input QPLLRESET,
    input QPLL0RESET,
    input QPLL1RESET,
    input QPLLPD,
    input QPLL0PD,
    input QPLL1PD,
    input DRPCLK,
    input DRPEN,
    input DRPWE,
    input [15:0] DRPDI,
    input [9:0] DRPADDR,
    output [15:0] DRPDO,
    output DRPRDY,
    output QPLL0OUTCLK,
    output QPLL0OUTREFCLK,
    output QPLL0LOCK,
    output QPLL1OUTCLK,
    output QPLL1OUTREFCLK,
    output QPLL1LOCK
);
    // PLL outputs: derived from GTREFCLK00; reference outputs pass it through
    (* OPENCDC_CLOCK_PIN = "QPLL0OUTCLK" *) reg QPLL0OUTCLK_q = 1'b0;
    always @(posedge GTREFCLK00) QPLL0OUTCLK_q <= ~QPLL0OUTCLK_q;
    assign QPLL0OUTCLK = QPLL0OUTCLK_q;
    assign QPLL0OUTREFCLK = GTREFCLK00;
    opencdc_async_source u_qpll0lock (QPLL0LOCK);
    (* OPENCDC_CLOCK_PIN = "QPLL1OUTCLK" *) reg QPLL1OUTCLK_q = 1'b0;
    always @(posedge GTREFCLK00) QPLL1OUTCLK_q <= ~QPLL1OUTCLK_q;
    assign QPLL1OUTCLK = QPLL1OUTCLK_q;
    assign QPLL1OUTREFCLK = GTREFCLK00;
    opencdc_async_source u_qpll1lock (QPLL1LOCK);
    assign DRPDO = 16'd0;
    assign DRPRDY = 1'b0;
endmodule

module GTYE4_COMMON #(parameter SIM_RESET_SPEEDUP = "TRUE") (
    input GTREFCLK00,
    input GTREFCLK01,
    input GTREFCLK10,
    input GTREFCLK11,
    input QPLLLOCKDETCLK,
    input QPLL0LOCKDETCLK,
    input QPLL1LOCKDETCLK,
    input QPLLRESET,
    input QPLL0RESET,
    input QPLL1RESET,
    input QPLLPD,
    input QPLL0PD,
    input QPLL1PD,
    input DRPCLK,
    input DRPEN,
    input DRPWE,
    input [15:0] DRPDI,
    input [9:0] DRPADDR,
    output [15:0] DRPDO,
    output DRPRDY,
    output QPLL0OUTCLK,
    output QPLL0OUTREFCLK,
    output QPLL0LOCK,
    output QPLL1OUTCLK,
    output QPLL1OUTREFCLK,
    output QPLL1LOCK
);
    // PLL outputs: derived from GTREFCLK00; reference outputs pass it through
    (* OPENCDC_CLOCK_PIN = "QPLL0OUTCLK" *) reg QPLL0OUTCLK_q = 1'b0;
    always @(posedge GTREFCLK00) QPLL0OUTCLK_q <= ~QPLL0OUTCLK_q;
    assign QPLL0OUTCLK = QPLL0OUTCLK_q;
    assign QPLL0OUTREFCLK = GTREFCLK00;
    opencdc_async_source u_qpll0lock (QPLL0LOCK);
    (* OPENCDC_CLOCK_PIN = "QPLL1OUTCLK" *) reg QPLL1OUTCLK_q = 1'b0;
    always @(posedge GTREFCLK00) QPLL1OUTCLK_q <= ~QPLL1OUTCLK_q;
    assign QPLL1OUTCLK = QPLL1OUTCLK_q;
    assign QPLL1OUTREFCLK = GTREFCLK00;
    opencdc_async_source u_qpll1lock (QPLL1LOCK);
    assign DRPDO = 16'd0;
    assign DRPRDY = 1'b0;
endmodule

module IBUFDS_GTE3 #(parameter REFCLK_EN_TX_PATH = 1'b0, parameter [1:0] REFCLK_HROW_CK_SEL = 2'b00,
                parameter [1:0] REFCLK_ICNTL_RX = 2'b00)
               (output O, (* OPENCDC_CONSTANT_OUTPUT = (REFCLK_HROW_CK_SEL == 2'b10) ? 1 : 0 *)
                output ODIV2, input CEB, input I, input IB);
    // UG576/UG578: REFCLK_HROW_CK_SEL 00: ODIV2 = O; 01: O divided by 2; 10: low
    assign O = I;
    generate
        if (REFCLK_HROW_CK_SEL == 2'b01) begin : g_div2
            (* OPENCDC_CLOCK_PIN = "ODIV2", OPENCDC_CLOCK_RATIO = 2.0 *)
            reg ODIV2_q = 1'b0;
            always @(posedge I) ODIV2_q <= ~ODIV2_q;
            assign ODIV2 = ODIV2_q;
        end else if (REFCLK_HROW_CK_SEL == 2'b10) begin : g_low
            assign ODIV2 = 1'b0;
        end else if (REFCLK_HROW_CK_SEL == 2'b00) begin : g_o
            assign ODIV2 = I;
        end else begin : g_reserved
            assign ODIV2 = 1'bx;
        end
    endgenerate
endmodule

module IBUFDS_GTE4 #(parameter REFCLK_EN_TX_PATH = 1'b0, parameter [1:0] REFCLK_HROW_CK_SEL = 2'b00,
                parameter [1:0] REFCLK_ICNTL_RX = 2'b00)
               (output O, (* OPENCDC_CONSTANT_OUTPUT = (REFCLK_HROW_CK_SEL == 2'b10) ? 1 : 0 *)
                output ODIV2, input CEB, input I, input IB);
    // UG576/UG578: REFCLK_HROW_CK_SEL 00: ODIV2 = O; 01: O divided by 2; 10: low
    assign O = I;
    generate
        if (REFCLK_HROW_CK_SEL == 2'b01) begin : g_div2
            (* OPENCDC_CLOCK_PIN = "ODIV2", OPENCDC_CLOCK_RATIO = 2.0 *)
            reg ODIV2_q = 1'b0;
            always @(posedge I) ODIV2_q <= ~ODIV2_q;
            assign ODIV2 = ODIV2_q;
        end else if (REFCLK_HROW_CK_SEL == 2'b10) begin : g_low
            assign ODIV2 = 1'b0;
        end else if (REFCLK_HROW_CK_SEL == 2'b00) begin : g_o
            assign ODIV2 = I;
        end else begin : g_reserved
            assign ODIV2 = 1'bx;
        end
    endgenerate
endmodule

// ---------------------------------------------------------------- system monitor
// XADC / SYSMON: the DRP (DO, DRDY) and the status outputs are synchronous to
// DCLK; the JTAG status outputs have no clock domain. Conversion results are
// not modelled (DO depends on the DRP request).
module XADC (output [7:0] ALM, output BUSY, output [4:0] CHANNEL, output [15:0] DO, output DRDY, output EOC,
             output EOS, output JTAGBUSY, output JTAGLOCKED, output JTAGMODIFIED, output [4:0] MUXADDR, output OT,
             input CONVST, input CONVSTCLK, input [6:0] DADDR, input DCLK, input DEN, input [15:0] DI, input DWE,
             input RESET, input [15:0] VAUXN, input [15:0] VAUXP, input VN, input VP);
    reg [15:0] do_q = 16'd0;
    reg drdy_q = 1'b0, eoc_q = 1'b0;
    always @(posedge DCLK) begin
        drdy_q <= DEN;
        if (DEN) do_q <= {DADDR, DI[8:0]};
        eoc_q <= ~eoc_q;
    end
    assign DO = do_q;
    assign DRDY = drdy_q;
    assign EOC = eoc_q;
    assign EOS = eoc_q;
    assign BUSY = eoc_q;
    assign CHANNEL = {5{eoc_q}};
    assign MUXADDR = {5{eoc_q}};
    assign ALM = {8{eoc_q}};
    assign OT = eoc_q;
    opencdc_async_source u_jbusy (JTAGBUSY);
    opencdc_async_source u_jlocked (JTAGLOCKED);
    opencdc_async_source u_jmod (JTAGMODIFIED);
endmodule

module SYSMONE1 (output [15:0] ALM, output BUSY, output [5:0] CHANNEL, output [15:0] DO, output DRDY, output EOC,
                 output EOS, output JTAGBUSY, output JTAGLOCKED, output JTAGMODIFIED, output [4:0] MUXADDR, output OT,
                 input CONVST, input CONVSTCLK, input [7:0] DADDR, input DCLK, input DEN, input [15:0] DI, input DWE,
                 input RESET, input [15:0] VAUXN, input [15:0] VAUXP, input VN, input VP);
    reg [15:0] do_q = 16'd0;
    reg drdy_q = 1'b0, eoc_q = 1'b0;
    always @(posedge DCLK) begin
        drdy_q <= DEN;
        if (DEN) do_q <= {DADDR, DI[7:0]};
        eoc_q <= ~eoc_q;
    end
    assign DO = do_q;
    assign DRDY = drdy_q;
    assign EOC = eoc_q;
    assign EOS = eoc_q;
    assign BUSY = eoc_q;
    assign CHANNEL = {6{eoc_q}};
    assign MUXADDR = {5{eoc_q}};
    assign ALM = {16{eoc_q}};
    assign OT = eoc_q;
    opencdc_async_source u_jbusy (JTAGBUSY);
    opencdc_async_source u_jlocked (JTAGLOCKED);
    opencdc_async_source u_jmod (JTAGMODIFIED);
endmodule

module SYSMONE4 (output [15:0] ALM, output BUSY, output [5:0] CHANNEL, output [15:0] DO, output DRDY, output EOC,
                 output EOS, output JTAGBUSY, output JTAGLOCKED, output JTAGMODIFIED, output [4:0] MUXADDR, output OT,
                 input CONVST, input CONVSTCLK, input [7:0] DADDR, input DCLK, input DEN, input [15:0] DI, input DWE,
                 input RESET, input [15:0] VAUXN, input [15:0] VAUXP, input VN, input VP);
    reg [15:0] do_q = 16'd0;
    reg drdy_q = 1'b0, eoc_q = 1'b0;
    always @(posedge DCLK) begin
        drdy_q <= DEN;
        if (DEN) do_q <= {DADDR, DI[7:0]};
        eoc_q <= ~eoc_q;
    end
    assign DO = do_q;
    assign DRDY = drdy_q;
    assign EOC = eoc_q;
    assign EOS = eoc_q;
    assign BUSY = eoc_q;
    assign CHANNEL = {6{eoc_q}};
    assign MUXADDR = {5{eoc_q}};
    assign ALM = {16{eoc_q}};
    assign OT = eoc_q;
    opencdc_async_source u_jbusy (JTAGBUSY);
    opencdc_async_source u_jlocked (JTAGLOCKED);
    opencdc_async_source u_jmod (JTAGMODIFIED);
endmodule
