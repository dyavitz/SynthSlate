-- Generates the active-low reset used by the audio blocks.
--
-- Reset asserts immediately when the PS asserts i_ps_reset_n or the clock wizard
-- deasserts i_clock_locked_a. Release passes through three registers clocked by
-- i_audio_clk, allowing the audio logic to resume on a stable clock edge.
-- o_audio_reset_n connects to the synth core and I2S output block.

library ieee;
use ieee.std_logic_1164.all;

entity audio_reset_sync is
    port (
        i_audio_clk      : in  std_logic;
        i_ps_reset_n     : in  std_logic;
        i_clock_locked_a : in  std_logic;
        o_audio_reset_n  : out std_logic
    );
end entity;

architecture rtl of audio_reset_sync is
    signal w_reset_n_a : std_logic;
    signal r_release_s : std_logic_vector(2 downto 0) := (others => '0');

    -- ASYNC_REG identifies the three registers that synchronize reset release.
    attribute ASYNC_REG : string;
    attribute ASYNC_REG of r_release_s : signal is "TRUE";
begin
    w_reset_n_a <= i_ps_reset_n and i_clock_locked_a;
    o_audio_reset_n <= r_release_s(2);

    p_release : process(i_audio_clk, w_reset_n_a)
    begin
        if w_reset_n_a = '0' then
            r_release_s <= (others => '0');
        elsif rising_edge(i_audio_clk) then
            r_release_s <= r_release_s(1 downto 0) & '1';
        end if;
    end process;
end architecture;
