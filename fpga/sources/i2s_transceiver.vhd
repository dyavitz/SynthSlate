-- Generates I2S timing and shifts left/right samples between parallel and serial form.
--
-- i_mclk drives the clock divider and both shift paths. Transmit data changes
-- on generated bit-clock falling edges, and receive data is sampled on rising
-- edges. Counter offsets produce the one-bit I2S delay after word-select changes.
-- The generics set the clock ratios and number of sample bits per channel.
--
-- Parallel transmit samples are latched at channel boundaries. Completed receive
-- words appear on the left/right outputs. SynthSlate supplies identical transmit
-- samples for both channels and leaves the receive outputs unconnected.
-- i_reset_n asynchronously resets the dividers and sample registers.

library ieee;
use ieee.std_logic_1164.all;

entity i2s_transceiver is
    generic (
        g_mclk_sclk_ratio : integer := 4;
        g_sclk_ws_ratio   : integer := 64;
        g_data_width      : integer := 24
    );
    port (
        i_reset_n       : in  std_logic;
        i_mclk          : in  std_logic;
        o_sclk          : out std_logic;
        o_ws            : out std_logic;
        o_sd_tx         : out std_logic;
        i_sd_rx         : in  std_logic;
        i_left_tx_data  : in  std_logic_vector(g_data_width-1 downto 0);
        i_right_tx_data : in  std_logic_vector(g_data_width-1 downto 0);
        o_left_rx_data  : out std_logic_vector(g_data_width-1 downto 0);
        o_right_rx_data : out std_logic_vector(g_data_width-1 downto 0)
    );
end entity;

architecture rtl of i2s_transceiver is
    signal r_sclk          : std_logic := '0';
    signal r_ws            : std_logic := '0';
    signal r_left_rx_data  : std_logic_vector(g_data_width-1 downto 0);
    signal r_right_rx_data : std_logic_vector(g_data_width-1 downto 0);
    signal r_left_tx_data  : std_logic_vector(g_data_width-1 downto 0);
    signal r_right_tx_data : std_logic_vector(g_data_width-1 downto 0);
begin

    p_shift : process(i_mclk, i_reset_n)
        variable v_sclk_count : integer := 0;
        variable v_ws_count   : integer := 0;
    begin
        if (i_reset_n = '0') then
            v_sclk_count := 0;
            v_ws_count := 0;
            r_sclk <= '0';
            r_ws <= '0';
            r_left_rx_data <= (others => '0');
            r_right_rx_data <= (others => '0');
            r_left_tx_data <= (others => '0');
            r_right_tx_data <= (others => '0');
            o_sd_tx <= '0';
            o_left_rx_data <= (others => '0');
            o_right_rx_data <= (others => '0');
        elsif (i_mclk'event and i_mclk = '1') then
            if (v_sclk_count < g_mclk_sclk_ratio/2-1) then
                v_sclk_count := v_sclk_count + 1;
            else
                v_sclk_count := 0;
                r_sclk <= not r_sclk;

                if (v_ws_count < g_sclk_ws_ratio-1) then
                    v_ws_count := v_ws_count + 1;

                    -- The condition reads the clock value from before this process schedules its toggle.
                    if (r_sclk = '0' and v_ws_count > 1 and
                        v_ws_count < g_data_width*2+2) then
                        if (r_ws = '1') then
                            r_right_rx_data <=
                                r_right_rx_data(g_data_width-2 downto 0) & i_sd_rx;
                        else
                            r_left_rx_data <=
                                r_left_rx_data(g_data_width-2 downto 0) & i_sd_rx;
                        end if;
                    end if;

                    if (r_sclk = '1' and v_ws_count < g_data_width*2+3) then
                        if (r_ws = '1') then
                            o_sd_tx <= r_right_tx_data(g_data_width-1);
                            r_right_tx_data <=
                                r_right_tx_data(g_data_width-2 downto 0) & '0';
                        else
                            o_sd_tx <= r_left_tx_data(g_data_width-1);
                            r_left_tx_data <=
                                r_left_tx_data(g_data_width-2 downto 0) & '0';
                        end if;
                    end if;
                else
                    v_ws_count := 0;
                    r_ws <= not r_ws;
                    o_right_rx_data <= r_right_rx_data;
                    o_left_rx_data <= r_left_rx_data;
                    r_right_tx_data <= i_right_tx_data;
                    r_left_tx_data <= i_left_tx_data;
                end if;
            end if;
        end if;
    end process;

    o_sclk <= r_sclk;
    o_ws <= r_ws;
end architecture;
