library ieee;use ieee.std_logic_1164.all;
entity reset_mixed_vhdl is port(clk,reset_clk,rst_n,d:in std_logic;release_n,q:out std_logic);end;
architecture rtl of reset_mixed_vhdl is signal stages:std_logic_vector(2 downto 0);begin
process(clk,rst_n)begin
 if rst_n='0' then stages<=(others=>'0');elsif rising_edge(clk)then stages<=d & stages(0) & '1';end if;
end process;
release_n<=stages(1);q<=stages(2);
end;

library ieee;use ieee.std_logic_1164.all;
entity reset_clean_vhdl is port(clk,reset_clk,rst_n,d:in std_logic;release_n,q:out std_logic);end;
architecture rtl of reset_clean_vhdl is signal stages:std_logic_vector(2 downto 0);begin
process(clk,rst_n)begin
 if rst_n='0' then stages<=(others=>'0');elsif rising_edge(clk)then stages<=stages(1) & stages(0) & '1';end if;
end process;
release_n<=stages(1);q<=stages(2);
end;

library ieee;use ieee.std_logic_1164.all;
entity reset_zero_vhdl is port(clk,reset_clk,rst_n,d:in std_logic;release_n,q:out std_logic);end;
architecture rtl of reset_zero_vhdl is signal stages:std_logic_vector(2 downto 0);begin
process(clk,rst_n)begin
 if rst_n='0' then stages<=(others=>'0');elsif rising_edge(clk)then stages<='0' & stages(0) & '1';end if;
end process;
release_n<=stages(1);q<=stages(2);
end;

library ieee;use ieee.std_logic_1164.all;
entity reset_held_vhdl is port(clk,reset_clk,rst_n,d:in std_logic;release_n,q:out std_logic);end;
architecture rtl of reset_held_vhdl is signal stages:std_logic_vector(2 downto 0);begin
process(clk,rst_n)begin
 if rst_n='0' then stages<=(others=>'0');elsif rising_edge(clk)then stages<=stages(2) & stages(0) & '1';end if;
end process;
release_n<=stages(1);q<=stages(2);
end;
