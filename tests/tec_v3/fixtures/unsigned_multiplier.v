// Independent, finite test fixture; no external includes or test vectors.
`timescale 1ns/1ps
`default_nettype none

// Unsigned radix-2 shift/add: accept at start && !busy, latch result 32
// rising edges later. Ignore other requests while busy; done lasts one cycle.
module unsigned_multiplier(
    input wire clk, reset, start,
    input wire [31:0] a, b,
    output reg busy, done,
    output reg [63:0] product
);
    reg [63:0] acc, left;
    reg [31:0] right;
    reg [4:0] step;
    wire [63:0] next_acc = right[0] ? acc + left : acc;

    always @(posedge clk) begin
        if (reset) begin
            busy <= 0;
            done <= 0;
            product <= 0;
            acc <= 0;
            left <= 0;
            right <= 0;
            step <= 0;
        end else begin
            done <= 0;
            if (busy) begin
                if (step == 31) begin
                    busy <= 0;
                    done <= 1;
                    product <= next_acc;  // Include the last, most significant bit.
                end else begin
                    acc <= next_acc;
                    left <= left << 1;
                    right <= right >> 1;
                    step <= step + 1'b1;
                end
            end else if (start) begin
                acc <= 0;
                left <= {32'b0, a};
                right <= b;
                step <= 0;
                busy <= 1;
            end
        end
    end
endmodule

module mult_tb;
    reg clk = 0, reset = 1, start = 0;
    reg [31:0] a = 0, b = 0;
    wire busy, done;
    wire [63:0] product;
    unsigned_multiplier dut(clk, reset, start, a, b, busy, done, product);

    // No waiting for done: missing or late responses produce a finite, failing trace.
    always #5 clk = ~clk;
    task request(input [31:0] x, y);
        begin
            a = x; b = y; start = 1;
            @(negedge clk);
            start = 0;
            @(negedge clk);
            a = ~x; b = ~y; start = 1;  // Busy: this request must be ignored.
            @(negedge clk);
            start = 0;
            repeat (31) @(negedge clk);  // Observe completion and deassertion.
        end
    endtask

    initial begin
        $dumpfile("multiplier.vcd");
        $dumpvars(1, mult_tb);
        repeat (2) @(negedge clk);
        reset = 0;
        request(3, 2);
        request(32'hffffffff, 32'hffffffff);
        request(0, 32'hffffffff);
        request(32'h80000000, 2);
        request(32'ha55a1234, 32'h12345678);
        #1 $finish;
    end
endmodule
`default_nettype wire
