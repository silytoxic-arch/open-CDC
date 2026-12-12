create_clock -name clk_a -period 11 [get_ports clk_a]
create_clock -name clk_b -period 20 [get_ports clk_b]
set_clock_groups -asynchronous -group clk_a -group clk_b
set_input_delay -clock clk_a 0 [get_ports {data[*]}]
