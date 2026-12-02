-- Defines the envelope settings exchanged by the command receiver and voice engine.
--
-- The 98-bit configuration contains attack, decay and release rates plus sustain
-- level. A timed stage advances a 32-bit progress value once per audio sample.
-- Its 27-bit rate field supports durations from 1 ms through 10 s at 48 kHz.
-- Sustain uses a 17-bit value, with 65536 representing full amplitude.
-- The package also defines initial settings and the short voice-reassignment fade.

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

package synth_adsr_pkg is
    subtype t_adsr_level is unsigned(16 downto 0);
    subtype t_adsr_rate is unsigned(26 downto 0);
    subtype t_adsr_config is std_logic_vector(97 downto 0);
    constant C_ADSR_UNITY : t_adsr_level := to_unsigned(65536, 17);
    constant C_ADSR_FASTEST : t_adsr_rate := to_unsigned(89478486, 27);
    constant C_ADSR_REUSE : t_adsr_rate := to_unsigned(44739243, 27);
    constant C_ADSR_DEFAULT : t_adsr_config :=
        std_logic_vector(to_unsigned(178957, 27)) &
        std_logic_vector(to_unsigned(49152, 17)) &
        std_logic_vector(to_unsigned(357914, 27)) &
        std_logic_vector(to_unsigned(4473925, 27));
end package;
