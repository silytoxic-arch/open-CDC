`timescale 1ns/1ps

module registered_read_tb;
    reg write_clk = 0, read_clk = 0, reset = 1;
    reg write_en = 0, read_en = 0;
    reg [15:0] data = 0;
    wire [15:0] controlled_q, advancing_q;
    wire [12:0] controlled_count, advancing_count;
    always #5 write_clk = ~write_clk;
    always #7 read_clk = ~read_clk;

    video_fifo controlled(.Data(data), .Reset(reset), .WrClk(write_clk), .RdClk(read_clk),
                           .WrEn(write_en), .RdEn(read_en), .Rnum(controlled_count), .Q(controlled_q),
                           .Empty(), .Full());
    video_fifo_ungated advancing(.Data(data), .Reset(reset), .WrClk(write_clk), .RdClk(read_clk),
                                 .WrEn(write_en), .RdEn(read_en), .Rnum(advancing_count), .Q(advancing_q),
                                 .Empty(), .Full());

    task push(input [15:0] value);
        begin
            @(negedge write_clk);
            data = value;
            write_en = 1;
            @(negedge write_clk);
            write_en = 0;
        end
    endtask

    task expect_next_read_edge(input [15:0] gated, ungated);
        begin
            @(posedge read_clk);
            #1;
            if (controlled_q !== gated || advancing_q !== ungated)
                $fatal(1, "Q at %0t: expected %h/%h, got %h/%h", $time, gated, ungated, controlled_q, advancing_q);
        end
    endtask

    initial begin
        repeat (2) @(negedge read_clk);
        reset = 0;
        repeat (6) @(negedge read_clk);
        push(16'h1122);
        push(16'h3344);
        repeat (6) @(negedge read_clk);
        if (controlled_count !== 13'd2 || advancing_count !== 13'd2)
            $fatal(1, "two writes must be visible to both read domains");
        read_en = 1;
        expect_next_read_edge(16'h0000, 16'h0000);
        expect_next_read_edge(16'h1122, 16'h1122);
        @(negedge read_clk);
        read_en = 0;
        expect_next_read_edge(16'h1122, 16'h3344);
        read_en = 1; // Empty masks even a high read-enable request.
        expect_next_read_edge(16'h1122, 16'h3344);
        read_en = 0;
        push(16'h5566);
        repeat (6) @(negedge read_clk);
        if (controlled_count !== 13'd1 || advancing_count !== 13'd1)
            $fatal(1, "the later read burst must see one pending FIFO word");
        read_en = 1;
        expect_next_read_edge(16'h3344, 16'h3344);
        @(negedge read_clk);
        read_en = 0;
        expect_next_read_edge(16'h3344, 16'h5566);
        reset = 1;
        #1;
        if (controlled_q !== 16'h0000 || advancing_q !== 16'h0000)
            $fatal(1, "reset must clear both registered outputs before the next read edge");
        $display("Registered read model matches the documented output delay, pause, restart, and reset");
        $finish;
    end

    initial #5000 $fatal(1, "timed out");
endmodule
