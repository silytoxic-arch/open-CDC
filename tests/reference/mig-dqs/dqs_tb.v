`timescale 1ns/1ps

module dqs_tb;
    reg [1:0] board = 2'bzz;
    reg tx = 0, tm = 1, ts = 1, rx_disable = 0;
    wire io_a, iob_a, io_b, iob_b;
    wire o_a, ob_a, o_b, ob_b;
    assign {io_a, iob_a} = board;
    assign {io_b, iob_b} = board;

    IOBUFDS_DIFF_OUT_DCIEN #(.DQS_BIAS("TRUE"), .USE_IBUFDISABLE("FALSE")) biased (
        .O(o_a), .OB(ob_a), .IO(io_a), .IOB(iob_a), .I(tx), .TM(tm), .TS(ts),
        .IBUFDISABLE(rx_disable), .DCITERMDISABLE(1'b0));
    IOBUFDS_DIFF_OUT_DCIEN #(.DQS_BIAS("FALSE"), .USE_IBUFDISABLE("TRUE")) gated (
        .O(o_b), .OB(ob_b), .IO(io_b), .IOB(iob_b), .I(tx), .TM(tm), .TS(ts),
        .IBUFDISABLE(rx_disable), .DCITERMDISABLE(1'b0));

    task check;
        input [1:0] pins;
        input [1:0] biased_result;
        input [1:0] gated_result;
        begin
            #1;
            if ({io_a, iob_a} !== pins || {io_b, iob_b} !== pins ||
                {o_a, ob_a} !== biased_result || {o_b, ob_b} !== gated_result)
                $fatal(1, "DQS state mismatch: TM=%b TS=%b board=%b tx=%b disable=%b pins=%b outputs=%b/%b",
                       tm, ts, board, tx, rx_disable, {io_a, iob_a}, {o_a, ob_a}, {o_b, ob_b});
        end
    endtask

    initial begin
        check(2'bzz, 2'b01, 2'bxx);
        board = 2'b0z;
        check(2'b0z, 2'b01, 2'bxx);
        board = 2'bz1;
        check(2'bz1, 2'b01, 2'bxx);
        board = 2'b10;
        check(2'b10, 2'b10, 2'b10);
        board = 2'b01;
        check(2'b01, 2'b01, 2'b01);
        board = 2'b11;
        check(2'b11, 2'bxx, 2'bxx);
        board = 2'b00;
        check(2'b00, 2'bxx, 2'bxx);

        board = 2'b10;
        rx_disable = 1;
        check(2'b10, 2'b10, 2'b11);
        rx_disable = 0;
        board = 2'bzz;
        tm = 0;
        ts = 0;
        check(2'b01, 2'b01, 2'b11);
        tx = 1;
        check(2'b10, 2'b10, 2'b11);

        ts = 1;
        tx = 0;
        board = 2'bz1;
        check(2'b01, 2'b01, 2'b11);
        tm = 1;
        ts = 0;
        tx = 1;
        board = 2'b1z;
        check(2'b10, 2'b10, 2'b11);

        $display("12 DQS receive, bias, disable and loopback cases passed");
        $finish;
    end
endmodule
