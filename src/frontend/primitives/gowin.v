// OpenCDC: models of Gowin cells whose names are generic (CLKDIV, OSER10, ...).
// They are used only in Gowin projects (a .gprj, or the project option
// "gowinPrimitives"): elsewhere a module of such a name that the design does
// not define stays unknown, as a missing user module must.
// The register structure follows the Gowin primitive user guide (UG289).

// Gowin CFU gates use F as the LUT output. O preserves the existing
// generic LUT binding when a Gowin project connects it explicitly.
module LUT1 #(parameter [1:0] INIT = 0) (output F, input I0, output O);
    assign F = INIT[I0];
    assign O = F;
endmodule

module LUT2 #(parameter [3:0] INIT = 0) (output F, input I0, input I1, output O);
    assign F = INIT[{I1, I0}];
    assign O = F;
endmodule

module LUT3 #(parameter [7:0] INIT = 0) (output F, input I0, input I1, input I2, output O);
    assign F = INIT[{I2, I1, I0}];
    assign O = F;
endmodule

module LUT4 #(parameter [15:0] INIT = 0) (output F, input I0, input I1, input I2, input I3, output O);
    assign F = INIT[{I3, I2, I1, I0}];
    assign O = F;
endmodule

module VCC ((* OPENCDC_CONSTANT_OUTPUT = 1 *) output V,
            (* OPENCDC_CONSTANT_OUTPUT = 1 *) output P,
            (* OPENCDC_CONSTANT_OUTPUT = 1 *) output Y);
    assign {V, P, Y} = 3'b111;
endmodule

module INV (output O, input I);
    assign O = ~I;
endmodule

module MUX2_LUT5 (output O, input I0, I1, S0);
    assign O = S0 ? I1 : I0;
endmodule

module MUX2_LUT6 (output O, input I0, I1, S0);
    assign O = S0 ? I1 : I0;
endmodule

module TBUF (output O, input I, OEN);
    assign O = OEN ? 1'bz : I;
endmodule

module IOBUF #(parameter DRIVE = 12, parameter IOSTANDARD = "DEFAULT", parameter SLEW = "SLOW")
              (output O, (* OPENCDC_EXTERNAL_PAD_READ *) inout IO, input I, input OEN, T);
    // Accept the older generic T spelling when OEN is disconnected.
    wire input_mode = (OEN === 1'bz) ? T : OEN;
    assign IO = input_mode ? 1'bz : I;
    assign O = IO;
endmodule

module ELVDS_IOBUF (output O, (* OPENCDC_EXTERNAL_PAD_READ *) inout IO, IOB, input I, OEN);
    assign IO = OEN ? 1'bz : I;
    assign IOB = OEN ? 1'bz : ~I;
    assign O = IO;
endmodule

// The device-wide reset network is outside the local netlist model.
// Report a connected GSRI through the ignored primitive port diagnostic.
module GSR ();
endmodule

module DFFCE #(parameter INIT = 1'b0) (output reg Q = INIT, input D, CLK, CLEAR, CE);
    always @(posedge CLK or posedge CLEAR)
        if (CLEAR) Q <= 1'b0;
        else if (CE) Q <= D;
endmodule

module DFFPE #(parameter INIT = 1'b1) (output reg Q = INIT, input D, CLK, PRESET, CE);
    always @(posedge CLK or posedge PRESET)
        if (PRESET) Q <= 1'b1;
        else if (CE) Q <= D;
endmodule

module DFFRE #(parameter INIT = 1'b0) (output reg Q = INIT, input D, CLK, RESET, CE);
    always @(posedge CLK)
        if (RESET) Q <= 1'b0;
        else if (CE) Q <= D;
endmodule

module DFFSE #(parameter INIT = 1'b1) (output reg Q = INIT, input D, CLK, SET, CE);
    always @(posedge CLK)
        if (SET) Q <= 1'b1;
        else if (CE) Q <= D;
endmodule

// CFU arithmetic and carry operations (UG288).
module ALU #(parameter integer ALU_MODE = 0) (output SUM, COUT, input I0, I1, I3, CIN);
    reg propagate, carry;
    always @* begin
        case (ALU_MODE)
            0: {propagate, carry} = {I0 ^ I1, I0};
            1: {propagate, carry} = {I0 ^ ~I1, I0};
            2: {propagate, carry} = {I0 ^ (I3 ? I1 : ~I1), I0};
            3: {propagate, carry} = {I0 ^ ~I1, 1'b1};
            4: {propagate, carry} = {I0 ^ ~I1, I0};
            5: {propagate, carry} = {~I0 ^ I1, I1};
            6: {propagate, carry} = {I0, 1'b0};
            7: {propagate, carry} = {~I0, 1'b1};
            8: {propagate, carry} = {I3 ? I0 : ~I0, I0};
            9: {propagate, carry} = {(I0 & I1) ^ I3, I0 & I1};
            default: {propagate, carry} = 2'bxx;
        endcase
    end
    assign SUM = propagate ^ CIN;
    assign COUT = propagate ? CIN : carry;
    generate if (ALU_MODE < 0 || ALU_MODE > 9) begin : unsupported_mode
        opencdc_unsupported_gowin_alu_mode configuration();
    end endgenerate
endmodule

// Semi dual-port 16K B-SRAM. The wide address selects a row.
// Lower address bits select the narrow word and, for wide writes,
// the enabled bytes. Each bank is at most a byte.
module SDPB #(parameter READ_MODE = 1'b0, parameter integer BIT_WIDTH_0 = 32,
              parameter integer BIT_WIDTH_1 = 32, parameter BLK_SEL_0 = 3'b000,
              parameter BLK_SEL_1 = 3'b000, parameter RESET_MODE = "SYNC")
             (output [31:0] DO, input [31:0] DI, input [2:0] BLKSELA, BLKSELB,
              input [13:0] ADA, ADB, input CLKA, CLKB, CEA, CEB, OCE, RESET);
    localparam WRITE_VALID = BIT_WIDTH_0 == 1 || BIT_WIDTH_0 == 2 || BIT_WIDTH_0 == 4 ||
                             BIT_WIDTH_0 == 8 || BIT_WIDTH_0 == 16 || BIT_WIDTH_0 == 32;
    localparam READ_VALID = BIT_WIDTH_1 == 1 || BIT_WIDTH_1 == 2 || BIT_WIDTH_1 == 4 ||
                            BIT_WIDTH_1 == 8 || BIT_WIDTH_1 == 16 || BIT_WIDTH_1 == 32;
    generate if (WRITE_VALID && READ_VALID && (RESET_MODE == "ASYNC" || RESET_MODE == "SYNC")) begin : storage
        localparam integer WIDE = BIT_WIDTH_0 > BIT_WIDTH_1 ? BIT_WIDTH_0 : BIT_WIDTH_1;
        localparam integer NARROW = BIT_WIDTH_0 < BIT_WIDTH_1 ? BIT_WIDTH_0 : BIT_WIDTH_1;
        localparam integer BANK_WIDTH = NARROW < 8 ? NARROW : 8;
        localparam integer BANKS = WIDE / BANK_WIDTH;
        localparam integer WRITE_BANKS = BIT_WIDTH_0 / BANK_WIDTH;
        localparam integer WRITE_WORDS = WIDE / BIT_WIDTH_0;
        localparam integer READ_WORDS = WIDE / BIT_WIDTH_1;
        localparam integer WIDE_SHIFT = $clog2(WIDE);
        localparam integer WRITE_SHIFT = $clog2(BIT_WIDTH_0);
        localparam integer READ_SHIFT = $clog2(BIT_WIDTH_1);
        localparam integer WRITE_WORD_BITS = WRITE_WORDS > 1 ? $clog2(WRITE_WORDS) : 1;
        localparam integer READ_WORD_BITS = READ_WORDS > 1 ? $clog2(READ_WORDS) : 1;
        wire [WRITE_WORD_BITS-1:0] write_word = (ADA >> WRITE_SHIFT) & (WRITE_WORDS - 1);
        wire [READ_WORD_BITS-1:0] read_word = (ADB >> READ_SHIFT) & (READ_WORDS - 1);
        wire write_selected = CEA && (BLKSELA == BLK_SEL_0);
        wire read_selected = CEB && (BLKSELB == BLK_SEL_1);
        wire [WIDE-1:0] bank_data;

        for (genvar lane = 0; lane < BANKS; lane = lane + 1) begin : bank
            localparam integer FIRST_BIT = (lane % WRITE_BANKS) * BANK_WIDTH;
            wire byte_enabled = BIT_WIDTH_0 < 16 || ADA[FIRST_BIT / 8];
            reg [BANK_WIDTH-1:0] mem [0:(16384 / WIDE)-1];
            reg [BANK_WIDTH-1:0] q;
            always @(posedge CLKA)
                if (write_selected && byte_enabled && write_word == lane / WRITE_BANKS)
                    mem[ADA[13:WIDE_SHIFT]] <= DI[FIRST_BIT +: BANK_WIDTH];
            if (RESET_MODE == "ASYNC") begin
                always @(posedge CLKB or posedge RESET)
                    if (RESET) q <= 0;
                    else if (read_selected) q <= mem[ADB[13:WIDE_SHIFT]];
            end else begin
                always @(posedge CLKB)
                    if (RESET) q <= 0;
                    else if (read_selected) q <= mem[ADB[13:WIDE_SHIFT]];
            end
            assign bank_data[lane * BANK_WIDTH +: BANK_WIDTH] = q;
        end

        wire [BIT_WIDTH_1-1:0] read_data;
        if (BIT_WIDTH_1 == WIDE) begin
            assign read_data = bank_data;
        end else begin : narrow_read
            reg [READ_WORD_BITS-1:0] selected_word;
            if (RESET_MODE == "ASYNC") begin
                always @(posedge CLKB or posedge RESET)
                    if (RESET) selected_word <= 0;
                    else if (read_selected) selected_word <= read_word;
            end else begin
                always @(posedge CLKB)
                    if (RESET) selected_word <= 0;
                    else if (read_selected) selected_word <= read_word;
            end
            assign read_data = bank_data[selected_word * BIT_WIDTH_1 +: BIT_WIDTH_1];
        end

        if (READ_MODE) begin : registered_read
            reg [BIT_WIDTH_1-1:0] pipe_q;
            if (RESET_MODE == "ASYNC") begin
                always @(posedge CLKB or posedge RESET)
                    if (RESET) pipe_q <= 0;
                    else if (OCE) pipe_q <= read_data;
            end else begin
                always @(posedge CLKB)
                    if (RESET) pipe_q <= 0;
                    else if (OCE) pipe_q <= read_data;
            end
            assign DO = pipe_q;
        end else begin
            assign DO = read_data;
        end
    end else begin : unsupported_configuration
        opencdc_unsupported_gowin_sdpb_configuration configuration();
    end endgenerate
endmodule

// Semi dual-port 18K B-SRAM. Address granularity is expressed in
// physical eight-bit columns, each with an additional parity bit.
module SDPX9B #(parameter READ_MODE = 1'b0, parameter integer BIT_WIDTH_0 = 36,
                parameter integer BIT_WIDTH_1 = 36, parameter BLK_SEL_0 = 3'b000,
                parameter BLK_SEL_1 = 3'b000, parameter RESET_MODE = "SYNC")
               (output [35:0] DO, input [35:0] DI, input [2:0] BLKSELA, BLKSELB,
                input [13:0] ADA, ADB, input CLKA, CLKB, CEA, CEB, OCE, RESET);
    localparam WRITE_VALID = BIT_WIDTH_0 == 9 || BIT_WIDTH_0 == 18 || BIT_WIDTH_0 == 36;
    localparam READ_VALID = BIT_WIDTH_1 == 9 || BIT_WIDTH_1 == 18 || BIT_WIDTH_1 == 36;
    generate if (WRITE_VALID && READ_VALID && (RESET_MODE == "ASYNC" || RESET_MODE == "SYNC")) begin : storage
        localparam integer ROW_BANKS = BIT_WIDTH_0 > BIT_WIDTH_1 ? BIT_WIDTH_0 / 9 : BIT_WIDTH_1 / 9;
        localparam integer WRITE_BANKS = BIT_WIDTH_0 / 9;
        localparam integer READ_BANKS = BIT_WIDTH_1 / 9;
        localparam integer ROW_SHIFT = 3 + $clog2(ROW_BANKS);
        localparam integer WRITE_SHIFT = 3 + $clog2(WRITE_BANKS);
        localparam integer READ_SHIFT = 3 + $clog2(READ_BANKS);
        localparam integer WRITE_WORDS = ROW_BANKS / WRITE_BANKS;
        localparam integer READ_WORDS = ROW_BANKS / READ_BANKS;
        localparam integer READ_WORD_BITS = READ_WORDS > 1 ? $clog2(READ_WORDS) : 1;
        wire [1:0] write_word = (ADA >> WRITE_SHIFT) & (WRITE_WORDS - 1);
        wire [READ_WORD_BITS-1:0] read_word = (ADB >> READ_SHIFT) & (READ_WORDS - 1);
        wire write_selected = CEA && (BLKSELA == BLK_SEL_0);
        wire read_selected = CEB && (BLKSELB == BLK_SEL_1);
        wire [9*ROW_BANKS-1:0] bank_data;

        for (genvar lane = 0; lane < ROW_BANKS; lane = lane + 1) begin : bank
            localparam integer WRITE_BANK = lane % WRITE_BANKS;
            reg [8:0] mem [0:(2048 / ROW_BANKS)-1];
            reg [8:0] q;
            always @(posedge CLKA)
                if (write_selected && (WRITE_BANKS == 1 || ADA[WRITE_BANK]) && write_word == lane / WRITE_BANKS)
                    mem[ADA[13:ROW_SHIFT]] <= DI[WRITE_BANK * 9 +: 9];
            if (RESET_MODE == "ASYNC") begin
                always @(posedge CLKB or posedge RESET)
                    if (RESET) q <= 0;
                    else if (read_selected) q <= mem[ADB[13:ROW_SHIFT]];
            end else begin
                always @(posedge CLKB)
                    if (RESET) q <= 0;
                    else if (read_selected) q <= mem[ADB[13:ROW_SHIFT]];
            end
            assign bank_data[lane * 9 +: 9] = q;
        end

        wire [BIT_WIDTH_1-1:0] read_data;
        if (READ_WORDS == 1) begin
            assign read_data = bank_data;
        end else begin : narrow_read
            reg [READ_WORD_BITS-1:0] selected_word;
            if (RESET_MODE == "ASYNC") begin
                always @(posedge CLKB or posedge RESET)
                    if (RESET) selected_word <= 0;
                    else if (read_selected) selected_word <= read_word;
            end else begin
                always @(posedge CLKB)
                    if (RESET) selected_word <= 0;
                    else if (read_selected) selected_word <= read_word;
            end
            assign read_data = bank_data[selected_word * BIT_WIDTH_1 +: BIT_WIDTH_1];
        end
        if (READ_MODE) begin : registered_read
            reg [BIT_WIDTH_1-1:0] pipe_q;
            if (RESET_MODE == "ASYNC") begin
                always @(posedge CLKB or posedge RESET)
                    if (RESET) pipe_q <= 0;
                    else if (OCE) pipe_q <= read_data;
            end else begin
                always @(posedge CLKB)
                    if (RESET) pipe_q <= 0;
                    else if (OCE) pipe_q <= read_data;
            end
            assign DO = pipe_q;
        end else begin
            assign DO = read_data;
        end
    end else begin : unsupported_configuration
        opencdc_unsupported_gowin_sdpx9b_configuration configuration();
    end endgenerate
endmodule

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

// DDR PHY structural dependencies (UG304 and UG306). Calibration, delay
// values, and the exact fast-clock word alignment require PHY timing evidence.
module DDRDLL #(parameter DIV_SEL = 1'b0, parameter CODESCAL = "111",
                parameter SCAL_EN = "FALSE", parameter DLL_FORCE = "FALSE")
               (output [7:0] STEP, output LOCK, input CLKIN, STOP, RESET, UPDNCNTL);
    opencdc_async_source calibration({STEP, LOCK});
endmodule

module IODELAY #(parameter integer C_STATIC_DLY = 0, parameter DYN_DLY_EN = "FALSE",
                 parameter ADAPT_EN = "FALSE")
                (output DO, DF, input DI, SDTAP, VALUE, input [7:0] DLYSTEP);
    generate if (DYN_DLY_EN == "FALSE" && ADAPT_EN == "FALSE" && C_STATIC_DLY >= 0 &&
                 C_STATIC_DLY <= 255) begin : static_delay
        assign DO = DI;
        opencdc_async_source status(DF);
    end else begin : unsupported_configuration
        opencdc_unsupported_gowin_iodelay_configuration configuration();
    end endgenerate
endmodule

module DQS #(parameter FIFO_MODE_SEL = 1'b0, parameter [2:0] RD_PNTR = 3'b000,
             parameter DQS_MODE = "X1", parameter HWL = "false")
            (output DQSR90, DQSW0, DQSW270, RVALID, RBURST, RFLAG, WFLAG,
             output [2:0] RPOINT, WPOINT, input DQSIN, PCLK, FCLK, RESET,
             input RLOADN, RMOVE, RDIR, WLOADN, WMOVE, WDIR, HOLD,
             input [3:0] READ, input [2:0] RCLKSEL, input [7:0] DLLSTEP, WSTEP);
    generate if (DQS_MODE == "X4" && FIFO_MODE_SEL == 1'b0) begin : memory_mode
        (* OPENCDC_CLOCK_PIN = "DQSR90", OPENCDC_CLOCK_RATIO = 1.0 *) reg read_strobe = 0;
        (* OPENCDC_CLOCK_PIN = "DQSW270", OPENCDC_CLOCK_RATIO = 1.0 *) reg write_strobe = 0;
        always @(posedge DQSIN) read_strobe <= ~read_strobe;
        always @(posedge FCLK) write_strobe <= ~write_strobe;
        assign DQSR90 = read_strobe;
        assign DQSW0 = FCLK;
        assign DQSW270 = write_strobe;
        // Hardware calibration controls the address and status outputs.
        opencdc_async_source calibrated({RPOINT, WPOINT, RVALID, RBURST, RFLAG, WFLAG});
    end else begin : unsupported_configuration
        opencdc_unsupported_gowin_dqs_configuration configuration();
    end endgenerate
endmodule

module IDES8_MEM (output Q0, Q1, Q2, Q3, Q4, Q5, Q6, Q7,
                  input D, ICLK, PCLK, FCLK, RESET, CALIB,
                  input [2:0] WADDR, RADDR);
    reg [3:0] rise, fall;
    reg [3:0] even_samples [0:7], odd_samples [0:7];
    reg [7:0] parallel;
    always @(posedge ICLK or posedge RESET)
        if (RESET) rise <= 0;
        else rise <= {rise[2:0], D};
    always @(negedge ICLK or posedge RESET)
        if (RESET) fall <= 0;
        else fall <= {fall[2:0], D};
    always @(posedge ICLK)
        even_samples[WADDR] <= {rise[2:0], D};
    always @(negedge ICLK)
        odd_samples[WADDR] <= {fall[2:0], D};
    wire [3:0] even_word = even_samples[RADDR];
    wire [3:0] odd_word = odd_samples[RADDR];
    wire [7:0] word = {odd_word[3], even_word[3], odd_word[2], even_word[2],
                       odd_word[1], even_word[1], odd_word[0], even_word[0]};
    always @(posedge PCLK or posedge RESET)
        if (RESET) parallel <= 0;
        else parallel <= CALIB ? {word[0], word[7:1]} : word;
    assign {Q7, Q6, Q5, Q4, Q3, Q2, Q1, Q0} = parallel;
endmodule

module OSER8_MEM #(parameter HWL = "false", parameter TXCLK_POL = 1'b0, parameter TCLK_SOURCE = "DQSW")
                  (output Q0, Q1, input D0, D1, D2, D3, D4, D5, D6, D7,
                   input TX0, TX1, TX2, TX3, PCLK, FCLK, TCLK, RESET);
    // Retain the producers of both serial edges and the separate pad enable
    // without implying which bit occupies a particular calibrated edge.
    reg [7:0] parallel;
    reg [3:0] enables;
    reg rise, fall;
    reg tristate;
    always @(posedge PCLK or posedge RESET)
        if (RESET) begin parallel <= 0; enables <= 4'b1111; end
        else begin parallel <= {D7, D6, D5, D4, D3, D2, D1, D0}; enables <= {TX3, TX2, TX1, TX0}; end
    always @(posedge TCLK or posedge RESET)
        if (RESET) rise <= 0;
        else rise <= ^{parallel[6], parallel[4], parallel[2], parallel[0]};
    always @(negedge TCLK or posedge RESET)
        if (RESET) fall <= 0;
        else fall <= ^{parallel[7], parallel[5], parallel[3], parallel[1]};
    wire enable_clock = TCLK ^ TXCLK_POL;
    always @(posedge enable_clock or posedge RESET)
        if (RESET) tristate <= 1'b1;
        else tristate <= ^enables;
    assign Q0 = TCLK ? rise : fall;
    assign Q1 = tristate;
    generate if (TCLK_SOURCE != "DQSW" && TCLK_SOURCE != "DQSW270") begin : unsupported_configuration
        opencdc_unsupported_gowin_oser8_mem_configuration configuration();
    end endgenerate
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
// The route selectors use the same integer type as the ratio functions. Gowin
// emits one- and two-bit defparam values whose widths otherwise vary by instance.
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
    parameter integer CLK0_IN_SEL = 0,
    parameter integer CLK0_OUT_SEL = 0,
    parameter integer ODIV1_SEL = 8,
    parameter CLKOUT1_EN = "FALSE",
    parameter integer CLK1_IN_SEL = 0,
    parameter integer CLK1_OUT_SEL = 0,
    parameter integer ODIV2_SEL = 8,
    parameter CLKOUT2_EN = "FALSE",
    parameter integer CLK2_IN_SEL = 0,
    parameter integer CLK2_OUT_SEL = 0,
    parameter integer ODIV3_SEL = 8,
    parameter CLKOUT3_EN = "FALSE",
    parameter integer CLK3_IN_SEL = 0,
    parameter integer CLK3_OUT_SEL = 0,
    parameter integer ODIV4_SEL = 8,
    parameter CLKOUT4_EN = "FALSE",
    parameter integer CLK4_IN_SEL = 0,
    parameter integer CLK4_OUT_SEL = 0,
    parameter integer ODIV5_SEL = 8,
    parameter CLKOUT5_EN = "FALSE",
    parameter integer CLK5_IN_SEL = 0,
    parameter integer CLK5_OUT_SEL = 0,
    parameter integer ODIV6_SEL = 8,
    parameter CLKOUT6_EN = "FALSE",
    parameter integer CLK6_IN_SEL = 0,
    parameter integer CLK6_OUT_SEL = 0,
    parameter integer ODIV0_FRAC_SEL = 0,
    parameter SSC_EN = "FALSE")
    (input CLKIN, input CLKFB, input RESET, input PLLPWD, input RESET_I, input RESET_O,
     output LOCK, output CLKFBOUT, output CLKOUT0, output CLKOUT1, output CLKOUT2, output CLKOUT3,
     output CLKOUT4, output CLKOUT5, output CLKOUT6);
    localparam UNVERIFIED_CLOCK = "Gowin PLL clock routing or frequency is not statically verified";
    localparam real MULT = FBDIV_SEL * (MDIV_SEL + MDIV_FRAC_SEL / 8.0);
    localparam STATIC_VCO = CLKFB_SEL == "INTERNAL" && SSC_EN == "FALSE" &&
                            DYN_IDIV_SEL == "FALSE" && DYN_FBDIV_SEL == "FALSE" && DYN_MDIV_SEL == "FALSE" &&
                            IDIV_SEL >= 1 && IDIV_SEL <= 64 && FBDIV_SEL >= 1 && FBDIV_SEL <= 64 &&
                            MDIV_SEL >= 2 && MDIV_SEL <= 128 && MDIV_FRAC_SEL >= 0 && MDIV_FRAC_SEL <= 7 &&
                            (MDIV_SEL != 128 || MDIV_FRAC_SEL == 0);
    localparam real VCO_RATIO = STATIC_VCO ? 1.0 * IDIV_SEL / MULT : 0.0;

    // Ratios are output period / CLKIN period. Zero leaves the rate and root
    // unverified. An output bypass skips its divider, as well as the VCO.
    function automatic real output_ratio;
        input integer out_select;
        input real input_ratio;
        input integer divisor;
        input integer fraction;
        input static_division;
        begin
            if (out_select == 1)
                output_ratio = 1.0;
            else if (out_select == 0 && static_division && divisor >= 1 && divisor <= 128 &&
                     fraction >= 0 && fraction <= 7 && (fraction == 0 || (divisor >= 2 && divisor <= 127)))
                output_ratio = input_ratio * (divisor + fraction / 8.0);
            else
                output_ratio = 0.0;
        end
    endfunction

    function automatic real direct_input_ratio;
        input integer select;
        input integer bypass_select;
        begin
            if (select == 0)
                direct_input_ratio = VCO_RATIO;
            else if (select == bypass_select)
                direct_input_ratio = 1.0;
            else
                direct_input_ratio = 0.0;
        end
    endfunction

    // Channel 4 can use the ODIV6 output before the channel 6 output mux.
    localparam real ODIV6_INPUT = direct_input_ratio(CLK6_IN_SEL, 1);
    localparam real CASCADE6 = output_ratio(0, ODIV6_INPUT, ODIV6_SEL, 0, DYN_ODIV6_SEL == "FALSE");
    localparam real ODIV4_INPUT = CLK4_IN_SEL == 1 ? CASCADE6 : direct_input_ratio(CLK4_IN_SEL, 2);
    localparam real OUT0_RATIO = output_ratio(CLK0_OUT_SEL, direct_input_ratio(CLK0_IN_SEL, 1),
                                             ODIV0_SEL, ODIV0_FRAC_SEL, DYN_ODIV0_SEL == "FALSE");
    generate if (CLKOUT0_EN != "TRUE") begin
        assign CLKOUT0 = 1'b0;
    end else if (OUT0_RATIO > 0.0) begin
        (* OPENCDC_CLOCK_PIN = "CLKOUT0", OPENCDC_CLOCK_RATIO = OUT0_RATIO,
           OPENCDC_CLOCK_FREQ_IN = FCLKIN *) reg q = 1'b0;
        always @(posedge CLKIN) q <= ~q;
        assign CLKOUT0 = q;
    end else begin
        (* OPENCDC_CLOCK_UNVERIFIED = UNVERIFIED_CLOCK *) opencdc_async_source u_dynamic(CLKOUT0);
    end endgenerate
    localparam real OUT1_RATIO = output_ratio(CLK1_OUT_SEL, direct_input_ratio(CLK1_IN_SEL, 1),
                                             ODIV1_SEL, 0, DYN_ODIV1_SEL == "FALSE");
    generate if (CLKOUT1_EN != "TRUE") begin
        assign CLKOUT1 = 1'b0;
    end else if (OUT1_RATIO > 0.0) begin
        (* OPENCDC_CLOCK_PIN = "CLKOUT1", OPENCDC_CLOCK_RATIO = OUT1_RATIO,
           OPENCDC_CLOCK_FREQ_IN = FCLKIN *) reg q = 1'b0;
        always @(posedge CLKIN) q <= ~q;
        assign CLKOUT1 = q;
    end else begin
        (* OPENCDC_CLOCK_UNVERIFIED = UNVERIFIED_CLOCK *) opencdc_async_source u_dynamic(CLKOUT1);
    end endgenerate
    localparam real OUT2_RATIO = output_ratio(CLK2_OUT_SEL, direct_input_ratio(CLK2_IN_SEL, 1),
                                             ODIV2_SEL, 0, DYN_ODIV2_SEL == "FALSE");
    generate if (CLKOUT2_EN != "TRUE") begin
        assign CLKOUT2 = 1'b0;
    end else if (OUT2_RATIO > 0.0) begin
        (* OPENCDC_CLOCK_PIN = "CLKOUT2", OPENCDC_CLOCK_RATIO = OUT2_RATIO,
           OPENCDC_CLOCK_FREQ_IN = FCLKIN *) reg q = 1'b0;
        always @(posedge CLKIN) q <= ~q;
        assign CLKOUT2 = q;
    end else begin
        (* OPENCDC_CLOCK_UNVERIFIED = UNVERIFIED_CLOCK *) opencdc_async_source u_dynamic(CLKOUT2);
    end endgenerate
    localparam real OUT3_RATIO = output_ratio(CLK3_OUT_SEL, direct_input_ratio(CLK3_IN_SEL, 1),
                                             ODIV3_SEL, 0, DYN_ODIV3_SEL == "FALSE");
    generate if (CLKOUT3_EN != "TRUE") begin
        assign CLKOUT3 = 1'b0;
    end else if (OUT3_RATIO > 0.0) begin
        (* OPENCDC_CLOCK_PIN = "CLKOUT3", OPENCDC_CLOCK_RATIO = OUT3_RATIO,
           OPENCDC_CLOCK_FREQ_IN = FCLKIN *) reg q = 1'b0;
        always @(posedge CLKIN) q <= ~q;
        assign CLKOUT3 = q;
    end else begin
        (* OPENCDC_CLOCK_UNVERIFIED = UNVERIFIED_CLOCK *) opencdc_async_source u_dynamic(CLKOUT3);
    end endgenerate
    localparam real OUT4_RATIO = output_ratio(CLK4_OUT_SEL, ODIV4_INPUT,
                                             ODIV4_SEL, 0, DYN_ODIV4_SEL == "FALSE");
    generate if (CLKOUT4_EN != "TRUE") begin
        assign CLKOUT4 = 1'b0;
    end else if (OUT4_RATIO > 0.0) begin
        (* OPENCDC_CLOCK_PIN = "CLKOUT4", OPENCDC_CLOCK_RATIO = OUT4_RATIO,
           OPENCDC_CLOCK_FREQ_IN = FCLKIN *) reg q = 1'b0;
        always @(posedge CLKIN) q <= ~q;
        assign CLKOUT4 = q;
    end else begin
        (* OPENCDC_CLOCK_UNVERIFIED = UNVERIFIED_CLOCK *) opencdc_async_source u_dynamic(CLKOUT4);
    end endgenerate
    localparam real OUT5_RATIO = output_ratio(CLK5_OUT_SEL, direct_input_ratio(CLK5_IN_SEL, 1),
                                             ODIV5_SEL, 0, DYN_ODIV5_SEL == "FALSE");
    generate if (CLKOUT5_EN != "TRUE") begin
        assign CLKOUT5 = 1'b0;
    end else if (OUT5_RATIO > 0.0) begin
        (* OPENCDC_CLOCK_PIN = "CLKOUT5", OPENCDC_CLOCK_RATIO = OUT5_RATIO,
           OPENCDC_CLOCK_FREQ_IN = FCLKIN *) reg q = 1'b0;
        always @(posedge CLKIN) q <= ~q;
        assign CLKOUT5 = q;
    end else begin
        (* OPENCDC_CLOCK_UNVERIFIED = UNVERIFIED_CLOCK *) opencdc_async_source u_dynamic(CLKOUT5);
    end endgenerate
    localparam real OUT6_RATIO = output_ratio(CLK6_OUT_SEL, ODIV6_INPUT,
                                             ODIV6_SEL, 0, DYN_ODIV6_SEL == "FALSE");
    generate if (CLKOUT6_EN != "TRUE") begin
        assign CLKOUT6 = 1'b0;
    end else if (OUT6_RATIO > 0.0) begin
        (* OPENCDC_CLOCK_PIN = "CLKOUT6", OPENCDC_CLOCK_RATIO = OUT6_RATIO,
           OPENCDC_CLOCK_FREQ_IN = FCLKIN *) reg q = 1'b0;
        always @(posedge CLKIN) q <= ~q;
        assign CLKOUT6 = q;
    end else begin
        (* OPENCDC_CLOCK_UNVERIFIED = UNVERIFIED_CLOCK *) opencdc_async_source u_dynamic(CLKOUT6);
    end endgenerate
    opencdc_async_source u_lock(LOCK);
    opencdc_async_source u_feedback(CLKFBOUT);
endmodule
