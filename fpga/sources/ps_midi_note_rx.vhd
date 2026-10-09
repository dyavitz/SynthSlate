-- Brings PS MIDI events into the synth clock domain and assigns eight voices.
-- Keeping the allocator here gives the audio logic a simple note bus to use.

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;


entity ps_midi_note_rx is
    port (
        i_clk             : in  std_logic;
        i_reset_n         : in  std_logic;
        i_ps_event_word_a : in  std_logic_vector(31 downto 0);

        o_note_bus      : out std_logic_vector(63 downto 0);
        o_voice_active  : out std_logic_vector(7 downto 0);

        o_last_note     : out std_logic_vector(7 downto 0);
        o_event_strobe  : out std_logic
    );
end entity;

architecture rtl of ps_midi_note_rx is

    type t_note_array is array (0 to 7) of std_logic_vector(7 downto 0);

    signal r_active_notes : t_note_array := (others => (others => '0'));
    signal r_voice_active : std_logic_vector(7 downto 0) := (others => '0');


    signal r_event_toggle_meta : std_logic := '0';
    signal r_event_toggle_s    : std_logic := '0';
    signal r_event_toggle_seen : std_logic := '0';
    signal r_sync_init_count : unsigned(1 downto 0) := (others => '0');

    attribute ASYNC_REG : string;
    attribute ASYNC_REG of r_event_toggle_meta : signal is "TRUE";
    attribute ASYNC_REG of r_event_toggle_s : signal is "TRUE";

    signal r_event_valid : std_logic := '0';
    signal r_event_command  : std_logic_vector(7 downto 0) := (others => '0');
    signal r_event_note     : std_logic_vector(7 downto 0) := (others => '0');
    signal r_event_velocity : std_logic_vector(7 downto 0) := (others => '0');

    signal r_last_note    : std_logic_vector(7 downto 0) := (others => '0');
    signal r_event_strobe : std_logic := '0';

begin
    -- The toggle crosses first; the payload has already been held stable by the PS.
    p_event_sync : process(i_clk, i_reset_n)
    begin
        if i_reset_n = '0' then
            r_event_toggle_meta <= '0';
            r_event_toggle_s <= '0';
            r_event_toggle_seen <= '0';
            r_sync_init_count <= (others => '0');
            r_event_valid <= '0';
            r_event_command  <= (others => '0');
            r_event_note     <= (others => '0');
            r_event_velocity <= (others => '0');

        elsif rising_edge(i_clk) then
            r_event_toggle_meta <= i_ps_event_word_a(31);
            r_event_toggle_s <= r_event_toggle_meta;

            r_event_valid <= '0';

            -- Establish a baseline after reset so an old event is not replayed.
            if r_sync_init_count /= "11" then
                r_sync_init_count <= r_sync_init_count + 1;
                r_event_toggle_seen <= r_event_toggle_s;

            elsif r_event_toggle_s /= r_event_toggle_seen then
                r_event_toggle_seen <= r_event_toggle_s;
                r_event_command  <= i_ps_event_word_a(23 downto 16);
                r_event_note     <= i_ps_event_word_a(15 downto 8);
                r_event_velocity <= i_ps_event_word_a(7 downto 0);
                r_event_valid <= '1';
            end if;
        end if;
    end process;

    -- Repeated note-ons reuse the current voice; a ninth note is ignored.
    p_voice_allocator : process(i_clk, i_reset_n)
        variable v_duplicate_note : boolean;
    begin
        if i_reset_n = '0' then
            r_active_notes  <= (others => (others => '0'));
            r_voice_active  <= (others => '0');
            r_last_note     <= (others => '0');
            r_event_strobe  <= '0';

        elsif rising_edge(i_clk) then
            r_event_strobe <= '0';

            if r_event_valid = '1' then
                r_last_note    <= r_event_note;
                r_event_strobe <= '1';

                if r_event_command(7 downto 4) = "1001" and r_event_velocity /= x"00" then
                    v_duplicate_note := false;

                    for v_voice in 0 to 7 loop
                        if r_voice_active(v_voice) = '1' and
                           r_active_notes(v_voice) = r_event_note then
                            v_duplicate_note := true;
                        end if;
                    end loop;

                    if not v_duplicate_note then
                        for v_voice in 0 to 7 loop
                            if r_voice_active(v_voice) = '0' then
                                r_active_notes(v_voice) <= r_event_note;
                                r_voice_active(v_voice) <= '1';
                                exit;
                            end if;
                        end loop;
                    end if;

                elsif r_event_command(7 downto 4) = "1000" or
                      (r_event_command(7 downto 4) = "1001" and r_event_velocity = x"00") then

                    for v_voice in 0 to 7 loop
                        if r_voice_active(v_voice) = '1' and
                           r_active_notes(v_voice) = r_event_note then
                            r_voice_active(v_voice) <= '0';
                        end if;
                    end loop;

                elsif r_event_command(7 downto 4) = "1011" and
                      (r_event_note = x"78" or r_event_note = x"7B") then
                    r_voice_active <= (others => '0');
                end if;
            end if;
        end if;
    end process;

    -- Keep the same byte packing used by the rest of the synth.
    o_note_bus(7 downto 0)    <= r_active_notes(0);
    o_note_bus(15 downto 8)   <= r_active_notes(1);
    o_note_bus(23 downto 16)  <= r_active_notes(2);
    o_note_bus(31 downto 24)  <= r_active_notes(3);
    o_note_bus(39 downto 32)  <= r_active_notes(4);
    o_note_bus(47 downto 40)  <= r_active_notes(5);
    o_note_bus(55 downto 48)  <= r_active_notes(6);
    o_note_bus(63 downto 56)  <= r_active_notes(7);

    o_voice_active <= r_voice_active;
    o_last_note    <= r_last_note;
    o_event_strobe <= r_event_strobe;

end architecture;
