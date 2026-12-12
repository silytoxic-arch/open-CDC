create_clock -name B -period 10 [get_ports clk]
set_input_delay -clock B 0 [get_ports d]
