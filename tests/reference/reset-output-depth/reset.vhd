library ieee;
use ieee.std_logic_1164.all;
entity reset_first_vhdl is
    port(clk, rst_n: in std_logic; release_n: out std_logic);
end entity;
architecture rtl of reset_first_vhdl is
    signal stages: std_logic_vector(2 downto 0);
begin
    process(clk, rst_n) begin
        if rst_n = '0' then stages <= (others => '0');
        elsif rising_edge(clk) then stages <= stages(1 downto 0) & '1';
        end if;
    end process;
    release_n <= stages(0);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
entity reset_second_vhdl is
    port(clk, rst_n: in std_logic; release_n: out std_logic);
end entity;
architecture rtl of reset_second_vhdl is
    signal stages: std_logic_vector(2 downto 0);
begin
    process(clk, rst_n) begin
        if rst_n = '0' then stages <= (others => '0');
        elsif rising_edge(clk) then stages <= stages(1 downto 0) & '1';
        end if;
    end process;
    release_n <= stages(1);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
entity reset_last_vhdl is
    port(clk, rst_n: in std_logic; release_n: out std_logic);
end entity;
architecture rtl of reset_last_vhdl is
    signal stages: std_logic_vector(2 downto 0);
begin
    process(clk, rst_n) begin
        if rst_n = '0' then stages <= (others => '0');
        elsif rising_edge(clk) then stages <= stages(1 downto 0) & '1';
        end if;
    end process;
    release_n <= stages(2);
end architecture;
