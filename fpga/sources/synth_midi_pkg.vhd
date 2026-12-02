-- Defines the numeric formats used for MIDI amplitude and pitch control.
--
-- Velocity gain has eight fractional bits, with 256 representing a gain of 1.
-- Pitch-bend ratio has sixteen fractional bits, with 65536 representing the
-- original note frequency. Its limits correspond to +/-2 semitones.
-- A five-bit identifier records the MIDI channel and a flag for the local PLAY
-- note. The allocator and voice engine use these shared definitions.

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

package synth_midi_pkg is
    subtype t_velocity_gain is unsigned(8 downto 0);
    subtype t_bend_ratio is unsigned(16 downto 0);
    subtype t_voice_source is std_logic_vector(4 downto 0);
    constant C_VELOCITY_UNITY : t_velocity_gain := to_unsigned(256, 9);
    constant C_BEND_UNITY : t_bend_ratio := to_unsigned(65536, 17);
    constant C_BEND_MIN : t_bend_ratio := to_unsigned(58386, 17);
    constant C_BEND_MAX : t_bend_ratio := to_unsigned(73562, 17);
end package;
