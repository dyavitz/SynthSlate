-- Transfers the mixed synth sample to the stereo I2S output.
--
-- The block latches i_audio_sample once per frame and supplies that value to
-- both transmit channels of i2s_transceiver. i_enable controls output muting.
-- The falling word-select edge generates o_sample_tick for the synth engine.
--
-- With the default ratios, the 12.288 MHz i_mclk produces a 3.072 MHz bit clock
-- and 48 kHz frames. Each channel has 24 sample bits in a 32-bit slot. MCLK,
-- SCLK and WS are duplicated for the two rows of the Pmod I2S2 connector.
-- The BD ties i_sd_rx low and leaves the received samples unconnected.
-- i_reset_n asynchronously clears the sample latch and frame tracking.

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity i2s_audio_out is
    generic (
        g_data_width      : integer := 24;
        g_mclk_sclk_ratio : integer := 4;
        g_sclk_ws_ratio   : integer := 64
    );
    port (
        i_mclk         : in  std_logic;
        i_reset_n      : in  std_logic;
        i_enable       : in  std_logic;

        i_audio_sample : in  std_logic_vector(g_data_width-1 downto 0);

        o_mclk         : out std_logic_vector(1 downto 0);
        o_sclk         : out std_logic_vector(1 downto 0);
        o_ws           : out std_logic_vector(1 downto 0);
        i_sd_rx        : in  std_logic;
        o_sd_tx        : out std_logic;

        o_sample_tick  : out std_logic
    );
end entity;

architecture rtl of i2s_audio_out is

    component i2s_transceiver is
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
            i_right_tx_data  : in  std_logic_vector(g_data_width-1 downto 0);
            o_left_rx_data   : out std_logic_vector(g_data_width-1 downto 0);
            o_right_rx_data  : out std_logic_vector(g_data_width-1 downto 0)
        );
    end component;

    signal w_serial_clk  : std_logic := '0';
    signal w_word_select : std_logic := '0';

    signal w_left_tx_data  : std_logic_vector(g_data_width-1 downto 0) := (others => '0');
    signal w_right_tx_data : std_logic_vector(g_data_width-1 downto 0) := (others => '0');
    signal w_left_rx_data  : std_logic_vector(g_data_width-1 downto 0);
    signal w_right_rx_data : std_logic_vector(g_data_width-1 downto 0);

    signal r_sample      : std_logic_vector(g_data_width-1 downto 0) := (others => '0');
    signal r_ws_previous : std_logic := '0';
    signal r_sample_tick : std_logic := '0';

begin

    o_sample_tick <= r_sample_tick;

    w_left_tx_data <= r_sample when i_enable = '1' else (others => '0');
    w_right_tx_data <= r_sample when i_enable = '1' else (others => '0');

    u_i2s : i2s_transceiver
        generic map (
            g_mclk_sclk_ratio => g_mclk_sclk_ratio,
            g_sclk_ws_ratio   => g_sclk_ws_ratio,
            g_data_width      => g_data_width
        )
        port map (
            i_reset_n   => i_reset_n,
            i_mclk      => i_mclk,
            o_sclk      => w_serial_clk,
            o_ws        => w_word_select,
            o_sd_tx     => o_sd_tx,
            i_sd_rx     => i_sd_rx,
            i_left_tx_data => w_left_tx_data,
            i_right_tx_data => w_right_tx_data,
            o_left_rx_data => w_left_rx_data,
            o_right_rx_data => w_right_rx_data
        );

    o_mclk(0) <= i_mclk;
    o_mclk(1) <= i_mclk;

    o_sclk(0) <= w_serial_clk;
    o_sclk(1) <= w_serial_clk;

    o_ws(0) <= w_word_select;
    o_ws(1) <= w_word_select;

    p_sample_latch : process(i_mclk, i_reset_n)
    begin
        if i_reset_n = '0' then
            r_sample      <= (others => '0');
            r_ws_previous <= '0';
            r_sample_tick <= '0';

        elsif rising_edge(i_mclk) then
            r_ws_previous <= w_word_select;
            r_sample_tick <= '0';
            if r_ws_previous = '1' and w_word_select = '0' then
                r_sample_tick <= '1';

                if i_enable = '1' then
                    r_sample <= i_audio_sample;
                else
                    r_sample <= (others => '0');
                end if;
            end if;
        end if;
    end process;

end architecture;
