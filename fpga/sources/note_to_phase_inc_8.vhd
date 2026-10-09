library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

-- expands the eight MIDI note slots into eight oscillator phase increments.
-- each slot uses the same single-note lookup block as the rest of the synth.
entity note_to_phase_inc_8 is
    port (
        i_note_bus      : in  std_logic_vector(63 downto 0);   -- 8 notes x 8 bits
        i_voice_active  : in  std_logic_vector(7 downto 0);    -- 8 active bits
        o_phase_inc_bus : out std_logic_vector(191 downto 0)   -- 8 phase incs x 24 bits
    );
end entity;

architecture rtl of note_to_phase_inc_8 is
begin

    g_note_to_phase : for v_voice in 0 to 7 generate
    begin

        u_note_to_phase : entity work.note_to_phase_inc_24
            port map (
                i_note      => i_note_bus((8*v_voice + 7) downto (8*v_voice)),
                i_active    => i_voice_active(v_voice),
                o_phase_inc => o_phase_inc_bus((24*v_voice + 23) downto (24*v_voice))
            );

    end generate;

end architecture;
