`timescale 1ns/1ps

module netlist_cells_tb;
    reg clka = 0, clkb = 0, reset = 0;
    reg narrow_write = 0, narrow_read = 0;
    reg wide_write = 0, wide_read = 0, wide_oce = 0;
    reg [2:0] narrow_select = 3'd3, wide_read_select = 3'd2;
    reg [13:0] narrow_ada = 0, narrow_adb = 0, wide_ada = 0, wide_adb = 0;
    reg [31:0] narrow_di = 0, wide_di = 0;
    wire [31:0] narrow_do, wide_do;

    SDPB #(.BIT_WIDTH_0(2), .BIT_WIDTH_1(32), .BLK_SEL_0(3'd3), .RESET_MODE("ASYNC"))
        narrow_to_wide(.DO(narrow_do), .DI(narrow_di), .BLKSELA(narrow_select), .BLKSELB(3'd0),
                       .ADA(narrow_ada), .ADB(narrow_adb), .CLKA(clka), .CLKB(clkb),
                       .CEA(narrow_write), .CEB(narrow_read), .OCE(1'b0), .RESET(reset));
    SDPB #(.BIT_WIDTH_0(32), .BIT_WIDTH_1(2), .BLK_SEL_1(3'd2), .READ_MODE(1'b1), .RESET_MODE("ASYNC"))
        wide_to_narrow(.DO(wide_do), .DI(wide_di), .BLKSELA(3'd0), .BLKSELB(wide_read_select),
                       .ADA(wide_ada), .ADB(wide_adb), .CLKA(clka), .CLKB(clkb),
                       .CEA(wide_write), .CEB(wide_read), .OCE(wide_oce), .RESET(reset));

    reg d = 1, ce = 0, control = 0;
    wire cleared, preset, sync_clear, sync_set;
    DFFCE async_zero(.D(d), .CLK(clka), .CLEAR(control), .CE(ce), .Q(cleared));
    DFFPE async_one(.D(d), .CLK(clka), .PRESET(control), .CE(ce), .Q(preset));
    DFFRE sync_zero(.D(d), .CLK(clka), .RESET(control), .CE(ce), .Q(sync_clear));
    DFFSE sync_one(.D(d), .CLK(clka), .SET(control), .CE(ce), .Q(sync_set));

    reg lhs = 0, rhs = 1, cin = 1;
    wire lut_out, subtract_out, subtract_carry, neq_carry;
    LUT2 #(.INIT(4'h6)) xor_gate(.I0(lhs), .I1(rhs), .F(lut_out));
    ALU #(.ALU_MODE(1)) subtract_digit(.I0(lhs), .I1(rhs), .I3(1'b0), .CIN(cin),
                                     .SUM(subtract_out), .COUT(subtract_carry));
    ALU #(.ALU_MODE(3)) compare_digit(.I0(lhs), .I1(rhs), .I3(1'b0), .CIN(1'b0), .COUT(neq_carry));

    task tick_write;
        begin #2 clka = 1; #2 clka = 0; #1; end
    endtask
    task tick_read;
        begin #2 clkb = 1; #2 clkb = 0; #1; end
    endtask

    integer lane;
    localparam [31:0] INTERLEAVED = 32'he4e4e4e4;
    localparam [31:0] MIXED_BYTES = 32'ha1abc3ef;
    initial begin
        #1;
        if ({lut_out, subtract_out, subtract_carry, neq_carry} !== 4'b1101)
            $fatal(1, "LUT, subtract or not-equal carry mismatch");
        rhs = 0;
        #1;
        if ({lut_out, subtract_out, subtract_carry, neq_carry} !== 4'b0010)
            $fatal(1, "LUT or carry circuit missed an input update");

        ce = 1;
        tick_write;
        d = 0;
        tick_write;
        ce = 0;
        d = 1;
        tick_write;
        if ({cleared, preset, sync_clear, sync_set} !== 4'b0000)
            $fatal(1, "flip-flops did not hold when disabled");
        control = 1;
        #1;
        if ({cleared, preset, sync_clear, sync_set} !== 4'b0100)
            $fatal(1, "only asynchronous preset should take effect before the clock edge");
        tick_write;
        if ({cleared, preset, sync_clear, sync_set} !== 4'b0101)
            $fatal(1, "synchronous set should override the clock enable");
        control = 0;
        ce = 1;
        tick_write;
        ce = 0;
        control = 1;
        #1;
        if ({cleared, preset, sync_clear, sync_set} !== 4'b0111)
            $fatal(1, "asynchronous clear should take effect before the clock edge");
        tick_write;
        if ({cleared, preset, sync_clear, sync_set} !== 4'b0101)
            $fatal(1, "synchronous reset should override the clock enable");

        reset = 1;
        #1;
        if ({narrow_do, wide_do} !== 64'd0)
            $fatal(1, "asynchronous memory output reset");
        reset = 0;
        narrow_write = 1;
        for (lane = 0; lane < 16; lane = lane + 1) begin
            narrow_ada = 64 + 2 * lane;
            narrow_di = lane % 4;
            tick_write;
        end
        narrow_ada = 66;
        narrow_di = 0;
        narrow_select = 3'd4;
        tick_write;
        narrow_write = 0;
        narrow_read = 1;
        narrow_adb = 64;
        tick_read;
        if (narrow_do !== INTERLEAVED)
            $fatal(1, "packed narrow writes or block-select gating mismatch: %h", narrow_do);
        narrow_read = 0;
        narrow_adb = 96;
        tick_read;
        if (narrow_do !== INTERLEAVED)
            $fatal(1, "bypass output did not hold with CEB low");

        wide_write = 1;
        wide_ada = 64 + 15;
        wide_di = 32'ha1b2c3d4;
        tick_write;
        wide_ada = 64 + 5;
        wide_di = 32'h89abcdef;
        tick_write;
        wide_write = 0;
        wide_adb = 94;
        wide_read = 1;
        tick_read;
        if (wide_do !== 0)
            $fatal(1, "registered output changed while OCE was low");
        wide_read = 0;
        wide_oce = 1;
        tick_read;
        if (wide_do !== {30'd0, MIXED_BYTES[31:30]})
            $fatal(1, "registered output did not release the held read");
        for (lane = 0; lane < 16; lane = lane + 1) begin
            wide_adb = 64 + 2 * lane;
            wide_read = 1;
            wide_oce = 0;
            tick_read;
            wide_read = 0;
            wide_oce = 1;
            tick_read;
            if (wide_do !== {30'd0, MIXED_BYTES[2 * lane +: 2]})
                $fatal(1, "wide write or byte-enable mismatch in narrow lane %0d", lane);
        end
        wide_adb = 64;
        wide_read = 1;
        wide_read_select = 3'd4;
        tick_read;
        tick_read;
        if (wide_do !== {30'd0, MIXED_BYTES[31:30]})
            $fatal(1, "read block mismatch updated the pipeline");

        reset = 1;
        #1;
        if ({narrow_do, wide_do} !== 64'd0)
            $fatal(1, "reset failed to clear the read outputs");
        reset = 0;
        narrow_adb = 64;
        narrow_read = 1;
        tick_read;
        if (narrow_do !== INTERLEAVED)
            $fatal(1, "read reset erased stored data");
        $display("Gowin netlist primitive checks passed");
        $finish;
    end
endmodule
