-- Defines the voice count, waveform-memory layout and interpolation helpers.
--
-- The engine uses 32 voices, 24-bit phase and signed 16-bit waveform samples.
-- Nine cycles with different harmonic limits share one 8192-sample bank.
-- Their sizes and offsets match the processor's synth_bandlimit.h definitions.
--
-- choose_levels selects pitch bands from the bent phase increment and calculates
-- the transition between them. Band transitions keep the highest retained harmonic
-- below the chosen 7/16-Fs boundary. wave_address wraps sample reads within a band, and
-- phase_fraction extracts the position between neighboring samples.
-- lerp16 blends two signed values and preserves both exact endpoints.

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

package synth_poly_pkg is
    constant C_VOICE_COUNT : positive := 32;
    constant C_VOICE_ID_BITS : positive := 5;
    constant C_PHASE_BITS : positive := 24;
    constant C_PACKED_ADDR_BITS : positive := 13;
    constant C_PACKED_SAMPLES : positive := 2**C_PACKED_ADDR_BITS;
    constant C_LEVELS : positive := 9;

    subtype t_phase_word is unsigned(C_PHASE_BITS-1 downto 0);
    subtype t_pack_addr is unsigned(C_PACKED_ADDR_BITS-1 downto 0);
    subtype t_wave_sample is signed(15 downto 0);
    subtype t_frac is unsigned(15 downto 0);
    subtype t_level_id is natural range 0 to C_LEVELS-1;
    type t_level_map is array (t_level_id) of natural;

    constant C_LEVEL_BITS : t_level_map := (12, 11, 10, 9, 8, 7, 6, 5, 5);
    constant C_LEVEL_MASK : t_level_map := (4095, 2047, 1023, 511, 255, 127, 63, 31, 31);
    constant C_LEVEL_OFFSET : t_level_map := (0, 4096, 6144, 7168, 7680,
                                             7936, 8064, 8128, 8160);

    constant C_LEVEL_LIMIT : t_level_map := (14364, 28784, 57795, 116508, 236775, 489335, 1048576, 2446677, 7340032);

    type t_level_plan is record
        fine : t_level_id;
        coarse : t_level_id;
        blend : t_frac;
    end record;
    function choose_levels(i_increment : t_phase_word) return t_level_plan;
    function wave_address(i_phase : t_phase_word; i_level : t_level_id;
                          i_next : boolean) return t_pack_addr;
    function phase_fraction(i_phase : t_phase_word; i_level : t_level_id)
                            return t_frac;
    function lerp16(i_a, i_b : t_wave_sample; i_frac : t_frac)
                   return t_wave_sample;
end package;

package body synth_poly_pkg is
    function choose_levels(i_increment : t_phase_word) return t_level_plan is
        variable v_plan : t_level_plan := (C_LEVELS-1, C_LEVELS-1, (others => '0'));
        variable v_delta : t_phase_word;
        variable v_start : natural;
    begin
        for v_level in 0 to C_LEVELS-2 loop

            if i_increment < to_unsigned(C_LEVEL_LIMIT(v_level), C_PHASE_BITS) then
                v_start := C_LEVEL_LIMIT(v_level) - 2**(11+v_level);
                v_plan.fine := v_level;
                v_plan.coarse := v_level;
                if i_increment >= to_unsigned(v_start, C_PHASE_BITS) then
                    v_plan.coarse := v_level + 1;
                    v_delta := i_increment - to_unsigned(v_start, C_PHASE_BITS);
                    if v_level <= 5 then
                        v_plan.blend := resize(shift_left(v_delta, 5-v_level), 16);
                    else
                        v_plan.blend := resize(shift_right(v_delta, v_level-5), 16);
                    end if;
                end if;
                return v_plan;
            end if;
        end loop;
        return v_plan;
    end function;

    function wave_address(i_phase : t_phase_word; i_level : t_level_id;
                          i_next : boolean) return t_pack_addr is
        variable v_index : t_pack_addr;
    begin
        v_index := resize(shift_right(i_phase, C_PHASE_BITS-C_LEVEL_BITS(i_level)),
                          C_PACKED_ADDR_BITS);
        if i_next then
            v_index := (v_index + 1) and
                       to_unsigned(C_LEVEL_MASK(i_level), C_PACKED_ADDR_BITS);
        end if;
        return to_unsigned(C_LEVEL_OFFSET(i_level), C_PACKED_ADDR_BITS) + v_index;
    end function;

    function phase_fraction(i_phase : t_phase_word; i_level : t_level_id)
                            return t_frac is
        variable v_fraction : t_phase_word;
    begin
        v_fraction := shift_left(i_phase, C_LEVEL_BITS(i_level));
        return v_fraction(C_PHASE_BITS-1 downto C_PHASE_BITS-16);
    end function;

    function lerp16(i_a, i_b : t_wave_sample; i_frac : t_frac)
                   return t_wave_sample is
        variable v_diff : signed(16 downto 0);
        variable v_product : signed(33 downto 0);
        variable v_result : signed(33 downto 0);
    begin

        -- Explicit endpoint cases preserve the original sample values.
        if i_frac = 0 then
            return i_a;
        elsif i_frac = 65535 then
            return i_b;
        end if;
        v_diff := resize(i_b, 17) - resize(i_a, 17);
        v_product := v_diff * signed('0' & std_logic_vector(i_frac));
        v_result := shift_left(resize(i_a, 34), 16) + v_product + 32768;
        return resize(shift_right(v_result, 16), 16);
    end function;
end package body;
