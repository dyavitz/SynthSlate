-- Runs the eight wavetable voices and mixes them into one audio sample.
-- The short per-voice ramps keep note starts, stops, and slot reuse from clicking.

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;


entity oscillator_voice_bank is
    generic (
        g_data_width    : positive := 24;
        g_lut_addr_bits : positive := 11;
        g_phase_width   : positive := 24
    );
    port (
        i_clk                : in  std_logic;
        i_reset_n            : in  std_logic;
        i_sample_tick        : in  std_logic;
        i_phase_reset        : in  std_logic;
        i_master_gain        : in  std_logic_vector(7 downto 0);

        i_voice_active       : in  std_logic_vector(7 downto 0);
        i_phase_inc_bus      : in  std_logic_vector(8*g_phase_width-1 downto 0);
        o_wavetable_addr_bus : out std_logic_vector(8*g_lut_addr_bits-1 downto 0);
        i_wavetable_data_bus : in  std_logic_vector(8*g_data_width-1 downto 0);
        o_mixed_sample       : out std_logic_vector(g_data_width-1 downto 0)
    );
end entity;

architecture rtl of oscillator_voice_bank is
    type t_phase_array is array (0 to 7) of
        unsigned(g_phase_width-1 downto 0);
    type t_sample_array is array (0 to 7) of
        signed(g_data_width-1 downto 0);
    type t_gain_array is array (0 to 7) of unsigned(7 downto 0);
    type t_voice_state is (VOICE_IDLE, VOICE_ATTACK, VOICE_ON,
                           VOICE_RELEASE, VOICE_RESTART);
    type t_voice_state_array is array (0 to 7) of t_voice_state;

    signal r_phase_acc      : t_phase_array := (others => (others => '0'));
    signal r_phase_inc_hold : t_phase_array := (others => (others => '0'));
    signal r_samples       : t_sample_array := (others => (others => '0'));
    signal r_gains         : t_gain_array := (others => (others => '0'));
    signal r_states        : t_voice_state_array := (others => VOICE_IDLE);

begin
    -- The top phase bits are the lookup address for each voice.
    gen_addresses : for v_voice in 0 to 7 generate
        o_wavetable_addr_bus((v_voice+1)*g_lut_addr_bits-1 downto
                           v_voice*g_lut_addr_bits) <=
            std_logic_vector(r_phase_acc(v_voice)(
                g_phase_width-1 downto g_phase_width-g_lut_addr_bits));
    end generate;

    p_voice_state : process(i_clk)
        variable v_increment  : unsigned(g_phase_width-1 downto 0);
        variable v_ram_sample : signed(g_data_width-1 downto 0);
    begin
        if rising_edge(i_clk) then
            if i_reset_n = '0' or i_phase_reset = '1' then
                r_phase_acc      <= (others => (others => '0'));
                r_phase_inc_hold <= (others => (others => '0'));
                r_samples        <= (others => (others => '0'));
                r_gains          <= (others => (others => '0'));
                r_states         <= (others => VOICE_IDLE);
            elsif i_sample_tick = '1' then
                for v_voice in 0 to 7 loop
                    v_increment := unsigned(i_phase_inc_bus(
                        (v_voice+1)*g_phase_width-1 downto v_voice*g_phase_width));
                    v_ram_sample := signed(i_wavetable_data_bus(
                        (v_voice+1)*g_data_width-1 downto v_voice*g_data_width));

                    case r_states(v_voice) is
                        when VOICE_IDLE =>
                            r_samples(v_voice)  <= (others => '0');
                            r_gains(v_voice)    <= (others => '0');
                            r_phase_acc(v_voice) <= (others => '0');
                            if i_voice_active(v_voice) = '1' then
                                r_phase_inc_hold(v_voice) <= v_increment;
                                r_samples(v_voice) <= v_ram_sample;
                                r_gains(v_voice) <= to_unsigned(1, 8);
                                r_states(v_voice) <= VOICE_ATTACK;
                            end if;

                        when VOICE_ATTACK =>
                            if i_voice_active(v_voice) = '0' then
                                r_states(v_voice) <= VOICE_RELEASE;
                            else
                                r_samples(v_voice) <= v_ram_sample;
                                r_phase_acc(v_voice) <= r_phase_acc(v_voice) +
                                                    r_phase_inc_hold(v_voice);
                                if r_gains(v_voice) < 255 then
                                    r_gains(v_voice) <= r_gains(v_voice) + 1;
                                else
                                    r_states(v_voice) <= VOICE_ON;
                                end if;
                            end if;

                        when VOICE_ON =>
                            r_samples(v_voice) <= v_ram_sample;
                            r_phase_acc(v_voice) <= r_phase_acc(v_voice) +
                                                r_phase_inc_hold(v_voice);
                            if i_voice_active(v_voice) = '0' then
                                r_states(v_voice) <= VOICE_RELEASE;
                            end if;

                        when VOICE_RELEASE =>
                            r_samples(v_voice) <= v_ram_sample;
                            r_phase_acc(v_voice) <= r_phase_acc(v_voice) +
                                                r_phase_inc_hold(v_voice);
                            if r_gains(v_voice) > 0 then
                                r_gains(v_voice) <= r_gains(v_voice) - 1;
                            else
                                r_samples(v_voice) <= (others => '0');
                                r_phase_acc(v_voice) <= (others => '0');
                                r_states(v_voice) <= VOICE_IDLE;
                            end if;
                            if i_voice_active(v_voice) = '1' then
                                -- Finish the old release before reusing this slot.
                                r_states(v_voice) <= VOICE_RESTART;
                            end if;

                        when VOICE_RESTART =>
                            r_samples(v_voice) <= v_ram_sample;
                            r_phase_acc(v_voice) <= r_phase_acc(v_voice) +
                                                r_phase_inc_hold(v_voice);
                            if r_gains(v_voice) > 0 then
                                r_gains(v_voice) <= r_gains(v_voice) - 1;
                            elsif i_voice_active(v_voice) = '1' then
                                r_phase_acc(v_voice) <= (others => '0');
                                r_phase_inc_hold(v_voice) <= v_increment;
                                r_samples(v_voice) <= (others => '0');
                                r_gains(v_voice) <= to_unsigned(1, 8);
                                r_states(v_voice) <= VOICE_ATTACK;
                            else
                                r_samples(v_voice) <= (others => '0');
                                r_phase_acc(v_voice) <= (others => '0');
                                r_states(v_voice) <= VOICE_IDLE;
                            end if;
                    end case;
                end loop;
            end if;
        end if;
    end process;

    -- Scale each voice, add them, then leave headroom for all eight at once.
    p_mix : process(r_samples, r_gains, i_master_gain)
        variable v_sum            : signed(g_data_width+12 downto 0);
        variable v_voice_product  : signed(g_data_width+8 downto 0);
        variable v_master_product : signed(g_data_width+21 downto 0);
    begin
        v_sum := (others => '0');
        for v_voice in 0 to 7 loop
            v_voice_product := r_samples(v_voice) *
                signed('0' & std_logic_vector(r_gains(v_voice)));
            v_sum := v_sum + resize(
                shift_right(v_voice_product, 8), v_sum'length);
        end loop;
        v_sum := shift_right(v_sum, 3);
        v_master_product := v_sum * signed('0' & i_master_gain);
        o_mixed_sample <= std_logic_vector(resize(
            shift_right(v_master_product, 8), g_data_width));
    end process;

end architecture;
