// Physical signal interfaces of the 7-series MIG PHY, checked against
// Xilinx UNISIM. Calibration and electrical timing require review.

module PHASER_IN_PHY #(
    parameter BURST_MODE = "FALSE", parameter integer CLKOUT_DIV = 4,
    parameter [0:0] DQS_AUTO_RECAL = 1'b1, parameter DQS_BIAS_MODE = "FALSE",
    parameter [2:0] DQS_FIND_PATTERN = 3'b001, parameter integer FINE_DELAY = 0,
    parameter FREQ_REF_DIV = "NONE", parameter [0:0] IS_RST_INVERTED = 1'b0,
    parameter real MEMREFCLK_PERIOD = 0.0, parameter OUTPUT_CLK_SRC = "PHASE_REF",
    parameter real PHASEREFCLK_PERIOD = 0.0, parameter real REFCLK_PERIOD = 0.0,
    parameter integer SEL_CLK_OFFSET = 5, parameter SYNC_IN_DIV_RST = "FALSE", parameter WR_CYCLES = "FALSE"
) (
    output [5:0] COUNTERREADVAL,
    output DQSFOUND, DQSOUTOFRANGE, FINEOVERFLOW, ICLK, ICLKDIV, ISERDESRST, PHASELOCKED, RCLK, WRENABLE,
    input BURSTPENDINGPHY, COUNTERLOADEN,
    input [5:0] COUNTERLOADVAL,
    input COUNTERREADEN,
    input [1:0] ENCALIBPHY,
    input FINEENABLE, FINEINC, FREQREFCLK, MEMREFCLK, PHASEREFCLK,
    input [1:0] RANKSELPHY,
    input RST, RSTDQSFIND, SYNCIN, SYSCLK
);
    (* OPENCDC_CLOCK_UNVERIFIED = "PHASER_IN_PHY output timing depends on MIG PHY calibration" *)
    opencdc_async_source u_counter (COUNTERREADVAL), u_found (DQSFOUND), u_range (DQSOUTOFRANGE),
                         u_overflow (FINEOVERFLOW), u_clk (ICLK), u_div (ICLKDIV), u_reset (ISERDESRST),
                         u_lock (PHASELOCKED), u_rclk (RCLK), u_write (WRENABLE);
endmodule

// Digital paths through the 7-series DQ pad. Board termination is outside the model.
module IOBUF_DCIEN #(
    parameter integer DRIVE = 12, parameter IBUF_LOW_PWR = "TRUE", parameter IOSTANDARD = "DEFAULT",
    parameter SIM_DEVICE = "7SERIES", parameter SLEW = "SLOW", parameter USE_IBUFDISABLE = "TRUE"
) (
    output O, (* OPENCDC_EXTERNAL_PAD_READ *) inout IO, input DCITERMDISABLE, I, IBUFDISABLE, T
);
    assign IO = T ? 1'bz : I;
    generate
        if (SIM_DEVICE == "7SERIES" && USE_IBUFDISABLE == "TRUE") begin : gen_disable
            assign O = (IBUFDISABLE | ~T) ? 1'b1 : IO;
        end else if (SIM_DEVICE == "7SERIES" && USE_IBUFDISABLE == "FALSE") begin : gen_receive
            assign O = IO;
        end else begin : gen_unverified
            (* OPENCDC_CLOCK_UNVERIFIED = "IOBUF_DCIEN device or input disable mode requires verification" *)
            opencdc_async_source u_receive(O);
        end
    endgenerate
endmodule

module IOBUFDS_DIFF_OUT_DCIEN #(
    parameter DIFF_TERM = "FALSE", parameter DQS_BIAS = "FALSE", parameter IBUF_LOW_PWR = "TRUE",
    parameter IOSTANDARD = "DEFAULT", parameter SIM_DEVICE = "7SERIES", parameter USE_IBUFDISABLE = "TRUE"
) (
    output O, OB,
    (* OPENCDC_EXTERNAL_PAD_READ *) inout IO,
    (* OPENCDC_EXTERNAL_PAD_READ *) inout IOB,
    input DCITERMDISABLE, I, IBUFDISABLE, TM, TS
);
    assign IO = TM ? 1'bz : I;
    assign IOB = TS ? 1'bz : ~I;

    // The graph treats each pad read as an external input. Include the local
    // drive when a leg is enabled so the calibration loopback retains its source.
    wire [1:0] pair = {TM ? IO : I, TS ? IOB : ~I};
    wire positive = pair === 2'b10;
    wire negative = pair === 2'b01;
    wire biased_low = DQS_BIAS == "TRUE" && (pair === 2'bzz || pair === 2'bz1 || pair === 2'b0z);
    wire sensed = positive ? 1'b1 : (negative || biased_low ? 1'b0 : 1'bx);

    generate
        if (SIM_DEVICE == "7SERIES" && USE_IBUFDISABLE == "TRUE") begin : gen_disable
            assign O = (IBUFDISABLE | ~TM) ? 1'b1 : sensed;
            assign OB = (IBUFDISABLE | ~TS) ? 1'b1 : ~sensed;
        end else if (SIM_DEVICE == "7SERIES" && USE_IBUFDISABLE == "FALSE") begin : gen_receive
            assign O = sensed;
            assign OB = ~sensed;
        end else begin : gen_unverified
            (* OPENCDC_CLOCK_UNVERIFIED = "IOBUFDS_DIFF_OUT_DCIEN device or input disable mode requires verification" *)
            opencdc_async_source u_receive(O), u_receive_n(OB);
        end
    endgenerate
endmodule

// Preserve the selected data source through the MIG delay element. The fine
// taps and dynamic counter are part of calibration, outside this connectivity model.
module IDELAYE2_FINEDELAY #(
    parameter CINVCTRL_SEL = "FALSE", parameter DELAY_SRC = "IDATAIN", parameter FINEDELAY = "BYPASS",
    parameter HIGH_PERFORMANCE_MODE = "FALSE", parameter IDELAY_TYPE = "FIXED", parameter integer IDELAY_VALUE = 0,
    parameter [0:0] IS_C_INVERTED = 1'b0, parameter [0:0] IS_DATAIN_INVERTED = 1'b0,
    parameter [0:0] IS_IDATAIN_INVERTED = 1'b0, parameter PIPE_SEL = "FALSE",
    parameter real REFCLK_FREQUENCY = 200.0, parameter SIGNAL_PATTERN = "DATA"
) (
    output [4:0] CNTVALUEOUT, output DATAOUT, input C, CE, CINVCTRL, input [4:0] CNTVALUEIN,
    input DATAIN, IDATAIN, input [2:0] IFDLY, input INC, LD, LDPIPEEN, REGRST
);
    generate
        if (DELAY_SRC == "IDATAIN") begin : gen_pad
            assign DATAOUT = IDATAIN ^ IS_IDATAIN_INVERTED;
        end else if (DELAY_SRC == "DATAIN") begin : gen_fabric
            assign DATAOUT = DATAIN ^ IS_DATAIN_INVERTED;
        end else begin : gen_unverified_source
            (* OPENCDC_CLOCK_UNVERIFIED = "IDELAYE2_FINEDELAY input selection requires verification" *)
            opencdc_async_source u_data(DATAOUT);
        end
        if (IDELAY_TYPE == "FIXED") begin : gen_fixed
            assign CNTVALUEOUT = IDELAY_VALUE[4:0];
        end else begin : gen_dynamic
            (* OPENCDC_CLOCK_UNVERIFIED = "IDELAYE2_FINEDELAY dynamic tap output requires verification" *)
            opencdc_async_source u_taps(CNTVALUEOUT);
        end
    endgenerate
endmodule

// IO_FIFO models terminate fabric paths at the documented port registers.
// The buffer consumes requests and data, but supplies unknown output values
// to the port registers. Its reset and internal crossing stay opaque.
module IN_FIFO #(
    parameter integer ALMOST_EMPTY_VALUE = 1, parameter integer ALMOST_FULL_VALUE = 1,
    parameter ARRAY_MODE = "ARRAY_MODE_4_X_8", parameter SYNCHRONOUS_MODE = "FALSE"
) (
    output ALMOSTEMPTY, ALMOSTFULL, EMPTY, FULL,
    output [7:0] Q0, Q1, Q2, Q3, Q4, Q5, Q6, Q7, Q8, Q9,
    input [3:0] D0, D1, D2, D3, D4, input [7:0] D5, D6, input [3:0] D7, D8, D9,
    input RDCLK, RDEN, RESET, WRCLK, WREN
);
    localparam EXPAND = ARRAY_MODE == "ARRAY_MODE_4_X_8";
    generate
        if ((EXPAND || ARRAY_MODE == "ARRAY_MODE_4_X_4") && SYNCHRONOUS_MODE == "FALSE" &&
            ALMOST_EMPTY_VALUE >= 1 && ALMOST_EMPTY_VALUE <= 2 && ALMOST_FULL_VALUE >= 1 && ALMOST_FULL_VALUE <= 2) begin : gen_ports
            localparam integer WRITE_WIDTH = EXPAND ? 40 : 48;
            localparam integer READ_WIDTH = EXPAND ? 80 : 48;
            wire [WRITE_WIDTH-1:0] write_data;
            reg [WRITE_WIDTH-1:0] write_q;
            reg [READ_WIDTH-1:0] read_q;
            reg read_enable_q, empty_q, almost_empty_q, full_q, almost_full_q;

            if (EXPAND) begin : gen_expand
                assign write_data = {D9, D8, D7, D6[3:0], D5[3:0], D4, D3, D2, D1, D0};
                assign {Q9, Q8, Q7, Q6, Q5, Q4, Q3, Q2, Q1, Q0} = read_q;
            end else begin : gen_direct
                assign write_data = {D9, D8, D7, D6, D5, D4, D3, D2, D1, D0};
                assign {Q9[3:0], Q8[3:0], Q7[3:0], Q6, Q5, Q4[3:0], Q3[3:0], Q2[3:0], Q1[3:0], Q0[3:0]} = read_q;
                assign {Q9[7:4], Q8[7:4], Q7[7:4], Q4[7:4], Q3[7:4], Q2[7:4], Q1[7:4], Q0[7:4]} = 32'bx;
            end

            always @(posedge WRCLK) begin
                if (WREN) write_q <= write_data;
                full_q <= 1'bx;
                almost_full_q <= 1'bx;
            end
            always @(posedge RDCLK) begin
                read_q <= {READ_WIDTH{1'bx}};
                read_enable_q <= RDEN;
                empty_q <= 1'bx;
                almost_empty_q <= 1'bx;
            end
            opencdc_async_source u_fifo(.I({write_q, read_enable_q, RESET}));
            assign {EMPTY, ALMOSTEMPTY, FULL, ALMOSTFULL} = {empty_q, almost_empty_q, full_q, almost_full_q};
        end else begin : gen_unverified
            (* OPENCDC_CLOCK_UNVERIFIED = "IN_FIFO configuration requires verification" *)
            opencdc_async_source u_outputs({ALMOSTEMPTY, ALMOSTFULL, EMPTY, FULL, Q9, Q8, Q7, Q6, Q5, Q4, Q3, Q2, Q1, Q0});
        end
    endgenerate
endmodule

module OUT_FIFO #(
    parameter integer ALMOST_EMPTY_VALUE = 1, parameter integer ALMOST_FULL_VALUE = 1,
    parameter ARRAY_MODE = "ARRAY_MODE_8_X_4", parameter OUTPUT_DISABLE = "FALSE", parameter SYNCHRONOUS_MODE = "FALSE"
) (
    output ALMOSTEMPTY, ALMOSTFULL, EMPTY, FULL,
    output [3:0] Q0, Q1, Q2, Q3, Q4, output [7:0] Q5, Q6, output [3:0] Q7, Q8, Q9,
    input [7:0] D0, D1, D2, D3, D4, D5, D6, D7, D8, D9,
    input RDCLK, RDEN, RESET, WRCLK, WREN
);
    localparam CONTRACT = ARRAY_MODE == "ARRAY_MODE_8_X_4";
    generate
        if ((CONTRACT || ARRAY_MODE == "ARRAY_MODE_4_X_4") && SYNCHRONOUS_MODE == "FALSE" && OUTPUT_DISABLE == "FALSE" &&
            ALMOST_EMPTY_VALUE >= 1 && ALMOST_EMPTY_VALUE <= 2 && ALMOST_FULL_VALUE >= 1 && ALMOST_FULL_VALUE <= 2) begin : gen_ports
            localparam integer WRITE_WIDTH = CONTRACT ? 80 : 48;
            localparam integer READ_WIDTH = CONTRACT ? 40 : 48;
            wire [WRITE_WIDTH-1:0] write_data;
            reg [WRITE_WIDTH-1:0] write_q;
            reg [READ_WIDTH-1:0] read_q;
            reg read_enable_q, empty_q, almost_empty_q, full_q, almost_full_q;

            if (CONTRACT) begin : gen_contract
                assign write_data = {D9, D8, D7, D6, D5, D4, D3, D2, D1, D0};
                assign {Q9, Q8, Q7, Q6[3:0], Q5[3:0], Q4, Q3, Q2, Q1, Q0} = read_q;
                assign {Q6[7:4], Q5[7:4]} = 8'bx;
            end else begin : gen_direct
                assign write_data = {D9[3:0], D8[3:0], D7[3:0], D6, D5, D4[3:0], D3[3:0], D2[3:0], D1[3:0], D0[3:0]};
                assign {Q9, Q8, Q7, Q6, Q5, Q4, Q3, Q2, Q1, Q0} = read_q;
            end

            always @(posedge WRCLK) begin
                if (WREN) write_q <= write_data;
                full_q <= 1'bx;
                almost_full_q <= 1'bx;
            end
            always @(posedge RDCLK) begin
                read_q <= {READ_WIDTH{1'bx}};
                read_enable_q <= RDEN;
                empty_q <= 1'bx;
                almost_empty_q <= 1'bx;
            end
            opencdc_async_source u_fifo(.I({write_q, read_enable_q, RESET}));
            assign {EMPTY, ALMOSTEMPTY, FULL, ALMOSTFULL} = {empty_q, almost_empty_q, full_q, almost_full_q};
        end else begin : gen_unverified
            (* OPENCDC_CLOCK_UNVERIFIED = "OUT_FIFO configuration requires verification" *)
            opencdc_async_source u_outputs({ALMOSTEMPTY, ALMOSTFULL, EMPTY, FULL, Q9, Q8, Q7, Q6, Q5, Q4, Q3, Q2, Q1, Q0});
        end
    endgenerate
endmodule

module PHASER_OUT_PHY #(
    parameter integer CLKOUT_DIV = 4, parameter COARSE_BYPASS = "FALSE",
    parameter integer COARSE_DELAY = 0, parameter DATA_CTL_N = "FALSE", parameter DATA_RD_CYCLES = "FALSE",
    parameter integer FINE_DELAY = 0, parameter [0:0] IS_RST_INVERTED = 1'b0,
    parameter real MEMREFCLK_PERIOD = 0.0, parameter OCLKDELAY_INV = "FALSE", parameter integer OCLK_DELAY = 0,
    parameter OUTPUT_CLK_SRC = "PHASE_REF", parameter real PHASEREFCLK_PERIOD = 0.0,
    parameter [2:0] PO = 3'b000, parameter real REFCLK_PERIOD = 0.0, parameter SYNC_IN_DIV_RST = "FALSE"
) (
    output COARSEOVERFLOW,
    output [8:0] COUNTERREADVAL,
    output [1:0] CTSBUS, DQSBUS, DTSBUS,
    output FINEOVERFLOW, OCLK, OCLKDELAYED, OCLKDIV, OSERDESRST, RDENABLE,
    input BURSTPENDINGPHY, COARSEENABLE, COARSEINC, COUNTERLOADEN,
    input [8:0] COUNTERLOADVAL,
    input COUNTERREADEN,
    input [1:0] ENCALIBPHY,
    input FINEENABLE, FINEINC, FREQREFCLK, MEMREFCLK, PHASEREFCLK, RST, SELFINEOCLKDELAY, SYNCIN, SYSCLK
);
    (* OPENCDC_CLOCK_UNVERIFIED = "PHASER_OUT_PHY output timing depends on MIG PHY calibration" *)
    opencdc_async_source u_coarse (COARSEOVERFLOW), u_counter (COUNTERREADVAL),
                         u_cts (CTSBUS), u_dqs (DQSBUS), u_dts (DTSBUS), u_fine (FINEOVERFLOW),
                         u_clk (OCLK), u_delay (OCLKDELAYED), u_div (OCLKDIV),
                         u_reset (OSERDESRST), u_read (RDENABLE);
endmodule

// The reference DLL reports lock to the PHY and the reset logic. Its
// status has no proven launch edge or fixed relationship to CLKIN.
module PHASER_REF #(
    parameter [0:0] IS_PWRDWN_INVERTED = 1'b0, parameter [0:0] IS_RST_INVERTED = 1'b0
) (
    output LOCKED, input CLKIN, PWRDWN, RST
);
    (* OPENCDC_CLOCK_UNVERIFIED = "PHASER_REF LOCKED is a lock status with unverified timing" *)
    opencdc_async_source u_lock(.O(LOCKED), .I({CLKIN, PWRDWN, RST}));
endmodule

// Typed interface of the MIG PHY control block. Internal timing and control
// dependencies require implementation evidence.
module PHY_CONTROL #(
    parameter integer AO_TOGGLE = 0, parameter [3:0] AO_WRLVL_EN = 4'b0000,
    parameter BURST_MODE = "FALSE", parameter integer CLK_RATIO = 1,
    parameter integer CMD_OFFSET = 0, parameter integer CO_DURATION = 0,
    parameter DATA_CTL_A_N = "FALSE", parameter DATA_CTL_B_N = "FALSE",
    parameter DATA_CTL_C_N = "FALSE", parameter DATA_CTL_D_N = "FALSE",
    parameter DISABLE_SEQ_MATCH = "TRUE",
    parameter integer DI_DURATION = 0, parameter integer DO_DURATION = 0,
    parameter integer EVENTS_DELAY = 63, parameter integer FOUR_WINDOW_CLOCKS = 63,
    parameter MULTI_REGION = "FALSE", parameter PHY_COUNT_ENABLE = "FALSE",
    parameter integer RD_CMD_OFFSET_0 = 0, parameter integer RD_CMD_OFFSET_1 = 0,
    parameter integer RD_CMD_OFFSET_2 = 0, parameter integer RD_CMD_OFFSET_3 = 0,
    parameter integer RD_DURATION_0 = 0, parameter integer RD_DURATION_1 = 0,
    parameter integer RD_DURATION_2 = 0, parameter integer RD_DURATION_3 = 0,
    parameter SYNC_MODE = "FALSE",
    parameter integer WR_CMD_OFFSET_0 = 0, parameter integer WR_CMD_OFFSET_1 = 0,
    parameter integer WR_CMD_OFFSET_2 = 0, parameter integer WR_CMD_OFFSET_3 = 0,
    parameter integer WR_DURATION_0 = 0, parameter integer WR_DURATION_1 = 0,
    parameter integer WR_DURATION_2 = 0, parameter integer WR_DURATION_3 = 0
) (
    output [3:0] AUXOUTPUT, INBURSTPENDING,
    output [1:0] INRANKA, INRANKB, INRANKC, INRANKD,
    output [3:0] OUTBURSTPENDING,
    output [1:0] PCENABLECALIB,
    output PHYCTLALMOSTFULL, PHYCTLEMPTY, PHYCTLFULL, PHYCTLREADY,
    input MEMREFCLK, PHYCLK, PHYCTLMSTREMPTY,
    input [31:0] PHYCTLWD,
    input PHYCTLWRENABLE, PLLLOCK, READCALIBENABLE, REFDLLLOCK, RESET, SYNCIN, WRITECALIBENABLE
);
    (* OPENCDC_CLOCK_UNVERIFIED = "PHY_CONTROL output dependencies and timing require PHY verification" *)
    opencdc_async_source u_aux (AUXOUTPUT), u_in_burst (INBURSTPENDING),
                         u_rank_a (INRANKA), u_rank_b (INRANKB), u_rank_c (INRANKC), u_rank_d (INRANKD),
                         u_out_burst (OUTBURSTPENDING), u_calibration (PCENABLECALIB),
                         u_almost_full (PHYCTLALMOSTFULL), u_empty (PHYCTLEMPTY),
                         u_full (PHYCTLFULL), u_ready (PHYCTLREADY);
endmodule
