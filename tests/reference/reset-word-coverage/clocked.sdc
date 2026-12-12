create_clock -name B -period 10 [get_ports clk]
set_input_delay -clock B 0 [get_ports d]
create_clock -name A -period 13 [get_ports reset_clk]
set_input_delay -clock A 0 [get_ports rst_n]
set_clock_groups -asynchronous -group A -group B
