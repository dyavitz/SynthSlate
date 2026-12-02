-- Receives processor-generated MIDI events and assigns notes to voice slots.
--
-- The processor holds a 32-bit event on i_ps_event_word_a and changes bit 31 for
-- each new event. Two registers synchronize that marker to i_clk. The receiver
-- then copies the event's status and data fields. Software holds each word for
-- 100 us to allow this transfer to complete.
--
-- Each slot records a note, MIDI channel or local-PLAY identifier, and velocity
-- gain. New notes use idle slots first, followed by slots whose keys have been
-- released. i_voice_busy identifies release tails that are still sounding.
-- Duplicate held notes are ignored, and a full set of held slots rejects new notes.
--
-- Outputs contain the per-voice notes, gains, held flags and start pulses, plus
-- 16 channel pitch-bend ratios. Voice 0 uses the lowest bits of each packed bus.
-- All Notes Off (CC123) starts release. All Sound Off (CC120) requests silence.
-- The block runs on the audio clock and has an asynchronous active-low reset.

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use work.synth_midi_pkg.all;
use work.synth_poly_pkg.all;

entity ps_midi_note_rx is
    generic (g_voice_count : positive range 1 to C_VOICE_COUNT := C_VOICE_COUNT);
    port (
        i_clk             : in  std_logic;
        i_reset_n         : in  std_logic;
        i_ps_event_word_a : in  std_logic_vector(31 downto 0);
        i_voice_busy      : in  std_logic_vector(g_voice_count-1 downto 0);

        o_note_bus      : out std_logic_vector(8*g_voice_count-1 downto 0);
        o_voice_active  : out std_logic_vector(g_voice_count-1 downto 0);
        o_voice_start   : out std_logic_vector(g_voice_count-1 downto 0);
        o_all_sound_off : out std_logic;
        o_voice_source_bus  : out std_logic_vector(5*g_voice_count-1 downto 0);
        o_velocity_gain_bus : out std_logic_vector(9*g_voice_count-1 downto 0);
        o_velocity_enabled  : out std_logic;
        o_bend_ratio_bus    : out std_logic_vector(271 downto 0);

        o_last_note     : out std_logic_vector(7 downto 0);
        o_event_strobe  : out std_logic
    );
end entity;

architecture rtl of ps_midi_note_rx is

    type t_note_array is array (0 to g_voice_count-1) of std_logic_vector(7 downto 0);
    type t_source_array is array (0 to g_voice_count-1) of t_voice_source;
    type t_velocity_array is array (0 to g_voice_count-1) of t_velocity_gain;
    type t_bend_array is array (0 to 15) of t_bend_ratio;

    signal r_active_notes : t_note_array := (others => (others => '0'));
    signal r_active_sources : t_source_array := (others => (others => '0'));
    signal r_velocity_gains : t_velocity_array := (others => C_VELOCITY_UNITY);
    signal r_velocity_enabled : std_logic := '1';
    signal r_channel_bends : t_bend_array := (others => C_BEND_UNITY);
    signal r_voice_active : std_logic_vector(g_voice_count-1 downto 0) := (others => '0');
    signal r_voice_start : std_logic_vector(g_voice_count-1 downto 0) := (others => '0');
    signal r_all_sound_off : std_logic := '0';

    signal r_event_toggle_meta : std_logic := '0';
    signal r_event_toggle_s    : std_logic := '0';
    signal r_event_toggle_seen : std_logic := '0';
    signal r_sync_init_count : unsigned(1 downto 0) := (others => '0');

    attribute ASYNC_REG : string;
    attribute ASYNC_REG of r_event_toggle_meta : signal is "TRUE";
    attribute ASYNC_REG of r_event_toggle_s : signal is "TRUE";

    signal r_event_valid : std_logic := '0';
    signal r_event_extra    : std_logic_vector(6 downto 0) := (others => '0');
    signal r_event_command  : std_logic_vector(7 downto 0) := (others => '0');
    signal r_event_data1    : std_logic_vector(7 downto 0) := (others => '0');
    signal r_event_data2    : std_logic_vector(7 downto 0) := (others => '0');

    signal r_last_note    : std_logic_vector(7 downto 0) := (others => '0');
    signal r_event_strobe : std_logic := '0';

begin

    p_event_sync : process(i_clk, i_reset_n)
    begin
        if i_reset_n = '0' then
            r_event_toggle_meta <= '0';
            r_event_toggle_s <= '0';
            r_event_toggle_seen <= '0';
            r_sync_init_count <= (others => '0');
            r_event_valid <= '0';
            r_event_extra    <= (others => '0');
            r_event_command  <= (others => '0');
            r_event_data1    <= (others => '0');
            r_event_data2    <= (others => '0');

        elsif rising_edge(i_clk) then
            r_event_toggle_meta <= i_ps_event_word_a(31);
            r_event_toggle_s <= r_event_toggle_meta;

            r_event_valid <= '0';

            if r_sync_init_count /= "11" then
                r_sync_init_count <= r_sync_init_count + 1;
                r_event_toggle_seen <= r_event_toggle_s;

            elsif r_event_toggle_s /= r_event_toggle_seen then
                r_event_toggle_seen <= r_event_toggle_s;
                r_event_extra    <= i_ps_event_word_a(30 downto 24);
                r_event_command  <= i_ps_event_word_a(23 downto 16);
                r_event_data1    <= i_ps_event_word_a(15 downto 8);
                r_event_data2    <= i_ps_event_word_a(7 downto 0);
                r_event_valid <= '1';
            end if;
        end if;
    end process;

    -- A released slot can remain busy until its amplitude envelope reaches zero.
    p_voice_allocator : process(i_clk, i_reset_n)
        variable v_duplicate_note : boolean;
        variable v_slot : integer range -1 to g_voice_count-1;
        variable v_source : t_voice_source;
        variable v_gain : t_velocity_gain;
        variable v_ratio : t_bend_ratio;
    begin
        if i_reset_n = '0' then
            r_active_notes  <= (others => (others => '0'));
            r_active_sources <= (others => (others => '0'));
            r_velocity_gains <= (others => C_VELOCITY_UNITY);
            r_velocity_enabled <= '1';
            r_channel_bends <= (others => C_BEND_UNITY);
            r_voice_active  <= (others => '0');
            r_voice_start   <= (others => '0');
            r_all_sound_off <= '0';
            r_last_note     <= (others => '0');
            r_event_strobe  <= '0';

        elsif rising_edge(i_clk) then
            r_event_strobe <= '0';
            r_voice_start <= (others => '0');
            r_all_sound_off <= '0';

            if r_event_valid = '1' then
                r_event_strobe <= '1';
                v_source(4) := r_event_extra(1);
                v_source(3 downto 0) := r_event_command(3 downto 0);
                if r_event_extra(5) = '1' then
                    v_gain(8) := r_event_extra(0);
                    v_gain(7 downto 0) := unsigned(r_event_data2);
                    if v_gain > C_VELOCITY_UNITY then
                        v_gain := C_VELOCITY_UNITY;
                    end if;
                elsif r_event_data2 = x"00" then
                    v_gain := (others => '0');
                else
                    v_gain := C_VELOCITY_UNITY;
                end if;

                if r_event_extra(6) = '1' then
                    r_velocity_enabled <= r_event_data2(0);

                elsif r_event_command(7 downto 4) = "1110" and
                      r_event_extra(5) = '1' then

                    v_ratio(16) := r_event_extra(0);
                    v_ratio(15 downto 8) := unsigned(r_event_data1);
                    v_ratio(7 downto 0) := unsigned(r_event_data2);
                    if v_ratio >= C_BEND_MIN and v_ratio <= C_BEND_MAX then
                        r_channel_bends(to_integer(unsigned(r_event_command(3 downto 0)))) <= v_ratio;
                    end if;

                elsif r_event_command(7 downto 4) = "1001" and v_gain /= 0 then
                    r_last_note <= r_event_data1;
                    v_duplicate_note := false;

                    for v_voice in 0 to g_voice_count-1 loop
                        if r_voice_active(v_voice) = '1' and
                           r_active_notes(v_voice) = r_event_data1 and
                           r_active_sources(v_voice) = v_source then
                            v_duplicate_note := true;
                        end if;
                    end loop;

                    if not v_duplicate_note then
                        v_slot := -1;
                        for v_voice in 0 to g_voice_count-1 loop
                            if r_voice_active(v_voice) = '0' then
                                if v_slot = -1 then
                                    v_slot := v_voice;
                                end if;
                                if i_voice_busy(v_voice) = '0' then
                                    v_slot := v_voice;
                                    exit;
                                end if;
                            end if;
                        end loop;

                        if v_slot /= -1 then
                            r_active_notes(v_slot) <= r_event_data1;
                            r_active_sources(v_slot) <= v_source;
                            r_velocity_gains(v_slot) <= v_gain;
                            r_voice_active(v_slot) <= '1';
                            r_voice_start(v_slot) <= '1';
                        end if;
                    end if;

                elsif r_event_command(7 downto 4) = "1000" or
                      (r_event_command(7 downto 4) = "1001" and v_gain = 0) then
                    r_last_note <= r_event_data1;

                    for v_voice in 0 to g_voice_count-1 loop
                        if r_voice_active(v_voice) = '1' and
                           r_active_notes(v_voice) = r_event_data1 and
                           r_active_sources(v_voice) = v_source then
                            r_voice_active(v_voice) <= '0';
                        end if;
                    end loop;

                elsif r_event_command(7 downto 4) = "1011" and
                      (r_event_data1 = x"78" or r_event_data1 = x"7B") then
                    r_voice_active <= (others => '0');

                    if r_event_data1 = x"78" then
                        r_all_sound_off <= '1';
                    end if;
                end if;
            end if;
        end if;
    end process;

    g_voice_fields : for v_voice in 0 to g_voice_count-1 generate
        o_note_bus(8*v_voice+7 downto 8*v_voice) <= r_active_notes(v_voice);
        o_voice_source_bus(5*v_voice+4 downto 5*v_voice) <= r_active_sources(v_voice);
        o_velocity_gain_bus(9*v_voice+8 downto 9*v_voice) <=
            std_logic_vector(r_velocity_gains(v_voice));
    end generate;

    g_bend_fields : for v_channel in 0 to 15 generate
        o_bend_ratio_bus(17*v_channel+16 downto 17*v_channel) <=
            std_logic_vector(r_channel_bends(v_channel));
    end generate;

    o_velocity_enabled <= r_velocity_enabled;
    o_voice_active <= r_voice_active;
    o_voice_start <= r_voice_start;
    o_all_sound_off <= r_all_sound_off;
    o_last_note    <= r_last_note;
    o_event_strobe <= r_event_strobe;

end architecture;
