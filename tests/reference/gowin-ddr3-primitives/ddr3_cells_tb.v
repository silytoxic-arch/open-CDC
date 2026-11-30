`timescale 1ns/1ps

module ddr3_cells_tb;
    reg a = 0, b = 0, rst = 0;
    reg pack_write = 0, pack_read = 0, unpack_write = 0, unpack_read = 0, oce = 0;
    reg [13:0] pack_ada = 0, unpack_ada = 0, unpack_adb = 0;
    reg [35:0] pack_di = 0, unpack_di = 0;
    wire [35:0] packed_data, unpacked_data;
    localparam [35:0] PACKED = {9'h1fe, 9'h045, 9'h1cd, 9'h10a};
    localparam [35:0] ORIGINAL = {9'h123, 9'h123, 9'h123, 9'h123};
    localparam [35:0] UPDATE = {9'h0b2, 9'h0b2, 9'h0b2, 9'h0b2};
    localparam [35:0] MASKED = {9'h123, 9'h0b2, 9'h123, 9'h0b2};

    SDPX9B #(.BIT_WIDTH_0(9), .BIT_WIDTH_1(36), .RESET_MODE("SYNC"))
        pack_ram(.DO(packed_data), .DI(pack_di), .BLKSELA(3'd0), .BLKSELB(3'd0),
                 .ADA(pack_ada), .ADB(14'd128), .CLKA(a), .CLKB(b), .CEA(pack_write), .CEB(pack_read),
                 .OCE(1'b0), .RESET(rst));
    SDPX9B #(.BIT_WIDTH_0(36), .BIT_WIDTH_1(9), .READ_MODE(1'b1), .RESET_MODE("ASYNC"))
        unpack_ram(.DO(unpacked_data), .DI(unpack_di), .BLKSELA(3'd0), .BLKSELB(3'd0),
                   .ADA(unpack_ada), .ADB(unpack_adb), .CLKA(a), .CLKB(b), .CEA(unpack_write), .CEB(unpack_read),
                   .OCE(oce), .RESET(rst));

    reg chip_read = 1, chip_data = 1, external_data = 0;
    wire pad, pad_n, rx, tristate, mux5, mux6;
    assign pad = chip_read ? external_data : 1'bz;
    assign pad_n = chip_read ? ~external_data : 1'bz;
    ELVDS_IOBUF strobe(.I(chip_data), .OEN(chip_read), .IO(pad), .IOB(pad_n), .O(rx));
    TBUF enable(.I(chip_data), .OEN(chip_read), .O(tristate));
    MUX2_LUT5 select5(.I0(external_data), .I1(chip_data), .S0(chip_read), .O(mux5));
    MUX2_LUT6 select6(.I0(chip_data), .I1(external_data), .S0(chip_read), .O(mux6));

    task write_edge;
        begin #1 a = 1; #1 a = 0; end
    endtask
    task read_edge;
        begin #1 b = 1; #1 b = 0; end
    endtask

    integer lane;
    initial begin
        #1;
        if ({pad, pad_n, rx, tristate, mux5, mux6} !== 6'b010z10)
            $fatal(1, "input direction or mux select");
        chip_read = 0;
        #1;
        if ({pad, pad_n, tristate, mux5, mux6} !== 5'b10101)
            $fatal(1, "driven polarity or mux select");
        chip_read = 1;
        external_data = 1;
        #1;
        if ({pad, pad_n, rx, tristate} !== 4'b101z)
            $fatal(1, "pad failed to release for external input");

        rst = 1;
        read_edge;
        if (packed_data !== 0 || unpacked_data !== 0) $fatal(1, "output reset");
        rst = 0;
        pack_write = 1;
        for (lane = 0; lane < 4; lane = lane + 1) begin
            pack_ada = 128 + 8 * lane;
            pack_di = {27'd0, PACKED[9*lane +: 9]};
            write_edge;
        end
        pack_write = 0;
        pack_read = 1;
        read_edge;
        if (packed_data !== PACKED) $fatal(1, "9-to-36 address alignment or parity");

        unpack_write = 1;
        unpack_ada = 128 + 15;
        unpack_di = ORIGINAL;
        write_edge;
        unpack_ada = 128 + 5;
        unpack_di = UPDATE;
        write_edge;
        unpack_write = 0;
        for (lane = 0; lane < 4; lane = lane + 1) begin
            unpack_adb = 128 + 8 * lane;
            unpack_read = 1;
            oce = 0;
            read_edge;
            unpack_read = 0;
            oce = 1;
            read_edge;
            if (unpacked_data !== {27'd0, MASKED[9*lane +: 9]})
                $fatal(1, "36-to-9 pipeline or byte mask at lane %d", lane);
        end
        rst = 1;
        #1;
        if (unpacked_data !== 0 || packed_data !== PACKED)
            $fatal(1, "asynchronous and synchronous reset distinction");
        read_edge;
        if (packed_data !== 0) $fatal(1, "synchronous reset");
        $display("Gowin DDR3 B-SRAM, mux and external pad checks passed");
        $finish;
    end
endmodule
