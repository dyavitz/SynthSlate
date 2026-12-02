-- Calculates the 32 voice signals, applies amplitude envelopes and mixes them.
--
-- Each voice has a 24-bit phase accumulator, a note velocity and an ADSR state.
-- At i_sample_tick, the block copies the current note/control inputs for the
-- next frame. It advances each voice's phase by its pitch-bent increment and
-- sends the phase, increment and voice index to wavetable_morph_shared.
-- Returned waveform samples include the index needed to select that voice's gain.
--
-- Attack, decay and release use linear amplitude ramps. Sustain holds a level
-- while the key is pressed. Release begins at the amplitude reached at note-off.
-- Changing a rate preserves the current stage progress. A slot reassigned during
-- its release tail fades briefly before starting the new note. Velocity, pitch
-- bend and sustain changes are also applied gradually.
--
-- The 16-bit waveform values are expanded to 24 bits and multiplied by envelope
-- and velocity gains. A wider accumulator sums the voices. Master gain and mix
-- scaling are applied before the result is limited to the signed 24-bit range.
-- i_phase_reset restarts phase during a waveform-bank change while preserving
-- envelope state. i_all_sound_off clears the voice signals immediately.
--
-- i_clk is 12.288 MHz, with 256 clocks available per 48 kHz frame. The sample
-- tick enables frame processing. o_render_overrun records an unfinished frame
-- when the next tick arrives. i_reset_n is checked on rising clock edges.

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use work.synth_adsr_pkg.all;
use work.synth_midi_pkg.all;
use work.synth_poly_pkg.all;

entity oscillator_voice_bank is
    generic (
        g_voice_count : positive range 1 to C_VOICE_COUNT := C_VOICE_COUNT
    );
    port (
        i_clk                : in  std_logic;
        i_reset_n            : in  std_logic;
        i_sample_tick        : in  std_logic;
        i_phase_reset        : in  std_logic;
        i_master_gain        : in  std_logic_vector(7 downto 0);
        i_adsr_config        : in  std_logic_vector(97 downto 0);
        i_note_bus           : in  std_logic_vector(8*g_voice_count-1 downto 0);
        i_voice_active       : in  std_logic_vector(g_voice_count-1 downto 0);
        i_voice_start        : in  std_logic_vector(g_voice_count-1 downto 0);
        i_all_sound_off      : in  std_logic;
        i_voice_source_bus   : in  std_logic_vector(5*g_voice_count-1 downto 0);
        i_velocity_gain_bus  : in  std_logic_vector(9*g_voice_count-1 downto 0);
        i_velocity_enabled   : in  std_logic;
        i_bend_ratio_bus     : in  std_logic_vector(271 downto 0);
        o_voice_busy         : out std_logic_vector(g_voice_count-1 downto 0);

        i_wave_ready         : in  std_logic;
        o_wave_valid         : out std_logic;
        o_wave_voice_id      : out std_logic_vector(C_VOICE_ID_BITS-1 downto 0);
        o_wave_phase         : out std_logic_vector(23 downto 0);
        o_wave_increment     : out std_logic_vector(23 downto 0);
        i_wave_valid         : in  std_logic;
        i_wave_voice_id      : in  std_logic_vector(C_VOICE_ID_BITS-1 downto 0);
        i_wave_sample        : in  std_logic_vector(15 downto 0);

        o_mixed_sample       : out std_logic_vector(23 downto 0);
        o_render_overrun     : out std_logic
    );
end entity;

architecture rtl of oscillator_voice_bank is
    subtype t_phase is unsigned(C_PHASE_BITS-1 downto 0);
    type t_phase_array is array (0 to g_voice_count-1) of t_phase;
    type t_level_array is array (0 to g_voice_count-1) of t_adsr_level;
    type t_note_array is array (0 to g_voice_count-1) of std_logic_vector(7 downto 0);
    type t_source_array is array (0 to g_voice_count-1) of t_voice_source;
    type t_velocity_array is array (0 to g_voice_count-1) of t_velocity_gain;
    type t_voice_bend_array is array (0 to g_voice_count-1) of t_bend_ratio;
    type t_channel_bend_array is array (0 to 15) of t_bend_ratio;
    type t_progress_array is array (0 to g_voice_count-1) of unsigned(31 downto 0);
    type t_voice_state is (VOICE_IDLE, VOICE_ATTACK, VOICE_DECAY,
                           VOICE_SUSTAIN, VOICE_RELEASE, VOICE_REUSE);
    type t_voice_state_array is array (0 to g_voice_count-1) of t_voice_state;

    constant C_SUSTAIN_SLEW : t_adsr_level := to_unsigned(128, 17);
    constant C_BEND_SLEW : natural := 64;
    constant C_VELOCITY_SLEW : natural := 1;

    signal r_phase_acc      : t_phase_array := (others => (others => '0'));
    signal r_phase_inc_hold : t_phase_array := (others => (others => '0'));
    signal r_voice_source   : t_source_array := (others => (others => '0'));
    signal r_note_velocity  : t_velocity_array := (others => C_VELOCITY_UNITY);
    signal r_velocity_level : t_velocity_array := (others => C_VELOCITY_UNITY);
    signal r_bend_current   : t_voice_bend_array := (others => C_BEND_UNITY);
    signal w_channel_bend   : t_channel_bend_array;
    signal r_gains          : t_level_array := (others => (others => '0'));
    signal r_release_start  : t_level_array := (others => (others => '0'));
    signal r_progress       : t_progress_array := (others => (others => '0'));
    signal r_states         : t_voice_state_array := (others => VOICE_IDLE);
    signal r_start_pending  : std_logic_vector(g_voice_count-1 downto 0) := (others => '0');
    signal r_sustain        : t_adsr_level := unsigned(C_ADSR_DEFAULT(70 downto 54));

    subtype t_slot is natural range 0 to g_voice_count-1;
    subtype t_sample24 is signed(23 downto 0);

    subtype t_sum is signed(28 downto 0);
    signal r_slot : t_slot := 0;
    signal r_issuing : std_logic := '0';
    signal w_issue : std_logic;
    signal w_bent_increment : t_phase;
    signal w_note_increment : std_logic_vector(23 downto 0);
    signal w_slot_note : std_logic_vector(7 downto 0);

    signal r_frame_notes : t_note_array := (others => (others => '0'));
    signal r_frame_sources : t_source_array := (others => (others => '0'));
    signal r_frame_velocity : t_velocity_array := (others => C_VELOCITY_UNITY);
    signal r_frame_active, r_frame_start : std_logic_vector(g_voice_count-1 downto 0) := (others => '0');
    signal r_frame_velocity_enabled : std_logic := '1';
    signal r_frame_bend : std_logic_vector(271 downto 0) := (others => '0');
    signal r_frame_adsr : t_adsr_config := C_ADSR_DEFAULT;
    signal r_frame_sustain : t_adsr_level := unsigned(C_ADSR_DEFAULT(70 downto 54));

    signal r_req_valid : std_logic := '0';
    signal r_req_id : std_logic_vector(C_VOICE_ID_BITS-1 downto 0) := (others => '0');
    signal r_req_phase, r_req_inc : t_phase := (others => '0');

    signal r_frame_open : std_logic := '0';
    signal r_overrun : std_logic := '0';
    signal r_m1_valid, r_m2_valid, r_master_valid : std_logic := '0';
    signal r_m1_last, r_m2_last : std_logic := '0';
    signal r_m1_gain : t_adsr_level := (others => '0');
    signal r_m1_sample, r_m2_sample : t_sample24 := (others => '0');
    signal r_mix_acc, r_master_sum : t_sum := (others => '0');
    signal r_mixed_sample : t_sample24 := (others => '0');

    function mix_shift(i_count : natural) return natural is
    begin
        if i_count <= 8 then
            return 3;
        end if;
        return 4;
    end function;
    constant C_MIX_SHIFT : natural := mix_shift(g_voice_count);

    -- A zero rate selects the fastest supported ramp.
    function ramp_rate(i_rate : std_logic_vector(26 downto 0)) return t_adsr_rate is
    begin
        if unsigned(i_rate) = 0 then
            return C_ADSR_FASTEST;
        end if;
        return unsigned(i_rate);
    end function;

    function slew(i_current, i_target : unsigned; i_step : natural) return unsigned is
    begin
        if i_current < i_target and i_target - i_current > i_step then
            return i_current + i_step;
        elsif i_current > i_target and i_current - i_target > i_step then
            return i_current - i_step;
        end if;
        return i_target;
    end function;

    function bent_increment(i_base : t_phase; i_ratio : t_bend_ratio) return t_phase is
        variable v_product : unsigned(C_PHASE_BITS+16 downto 0);
    begin
        v_product := i_base * i_ratio;
        return resize(shift_right(v_product + 32768, 16), C_PHASE_BITS);
    end function;
begin
    gen_channels : for v_channel in 0 to 15 generate
        w_channel_bend(v_channel) <=
            unsigned(r_frame_bend(17*v_channel+16 downto 17*v_channel));
    end generate;

    gen_voices : for v_voice in 0 to g_voice_count-1 generate
        o_voice_busy(v_voice) <= '0' when r_states(v_voice) = VOICE_IDLE else '1';
    end generate;

    o_mixed_sample <= std_logic_vector(r_mixed_sample);
    o_render_overrun <= r_overrun;

    w_slot_note <= r_frame_notes(r_slot);
    u_note_rom : entity work.note_to_phase_inc_24
        port map (i_note => w_slot_note, i_active => '1', o_phase_inc => w_note_increment);

    w_bent_increment <= bent_increment(r_phase_inc_hold(r_slot), r_bend_current(r_slot));

    w_issue <= '1' when r_issuing = '1' and (r_req_valid = '0' or i_wave_ready = '1') and
                        i_sample_tick = '0' and i_phase_reset = '0' and
                        i_all_sound_off = '0' else '0';
    o_wave_valid <= r_req_valid and not i_sample_tick and not i_phase_reset and
                    not i_all_sound_off;
    o_wave_voice_id <= r_req_id;
    o_wave_phase <= std_logic_vector(r_req_phase);
    o_wave_increment <= std_logic_vector(r_req_inc);

    p_frame : process(i_clk)
    begin
        if rising_edge(i_clk) then
            if i_reset_n = '0' or i_all_sound_off = '1' then
                r_start_pending <= (others => '0');
                r_frame_start <= (others => '0');
                r_issuing <= '0';
                r_req_valid <= '0';
                r_slot <= 0;
            else
                r_start_pending <= r_start_pending or i_voice_start;
                if i_sample_tick = '1' then

                    for v_slot in 0 to g_voice_count-1 loop
                        r_frame_notes(v_slot) <= i_note_bus(8*v_slot+7 downto 8*v_slot);
                        r_frame_sources(v_slot) <= i_voice_source_bus(5*v_slot+4 downto 5*v_slot);
                        r_frame_velocity(v_slot) <= unsigned(i_velocity_gain_bus(9*v_slot+8 downto 9*v_slot));
                    end loop;
                    r_frame_active <= i_voice_active;
                    r_frame_start <= r_start_pending or i_voice_start;
                    r_frame_velocity_enabled <= i_velocity_enabled;
                    r_frame_bend <= i_bend_ratio_bus;
                    r_frame_adsr <= i_adsr_config;
                    r_frame_sustain <= r_sustain;
                    r_start_pending <= (others => '0');
                    r_slot <= 0;
                    r_issuing <= '1';
                    r_req_valid <= '0';
                elsif w_issue = '1' then
                    r_req_valid <= '1';
                    r_req_id <= std_logic_vector(to_unsigned(r_slot, C_VOICE_ID_BITS));
                    r_req_phase <= r_phase_acc(r_slot);
                    r_req_inc <= w_bent_increment;
                    if r_slot = g_voice_count-1 then
                        r_issuing <= '0';
                    else
                        r_slot <= r_slot + 1;
                    end if;
                elsif i_wave_ready = '1' and i_phase_reset = '0' then
                    r_req_valid <= '0';
                end if;
            end if;
        end if;
    end process;

    p_sustain : process(i_clk)
        variable v_target : t_adsr_level;
    begin
        if rising_edge(i_clk) then
            if i_reset_n = '0' then
                r_sustain <= unsigned(C_ADSR_DEFAULT(70 downto 54));
            elsif i_sample_tick = '1' then
                v_target := unsigned(i_adsr_config(70 downto 54));
                if v_target > C_ADSR_UNITY then
                    v_target := C_ADSR_UNITY;
                end if;
                if r_sustain < v_target and v_target - r_sustain > C_SUSTAIN_SLEW then
                    r_sustain <= r_sustain + C_SUSTAIN_SLEW;
                elsif r_sustain > v_target and r_sustain - v_target > C_SUSTAIN_SLEW then
                    r_sustain <= r_sustain - C_SUSTAIN_SLEW;
                else
                    r_sustain <= v_target;
                end if;
            end if;
        end if;
    end process;

    p_voice_state : process(i_clk)
        variable v_voice : t_slot;
        variable v_increment : t_phase;
        variable v_new_note  : boolean;
        variable v_start_attack : boolean;
        variable v_source : t_voice_source;
        variable v_bend_target : t_bend_ratio;
        variable v_velocity : t_velocity_gain;
        variable v_rate      : t_adsr_rate;
        variable v_next      : unsigned(32 downto 0);
        variable v_origin    : t_adsr_level;
        variable v_span      : t_adsr_level;
        variable v_product   : unsigned(32 downto 0);
    begin
        if rising_edge(i_clk) then
            if i_reset_n = '0' or i_all_sound_off = '1' then
                r_phase_acc     <= (others => (others => '0'));
                r_phase_inc_hold <= (others => (others => '0'));
                r_voice_source   <= (others => (others => '0'));
                r_note_velocity  <= (others => C_VELOCITY_UNITY);
                r_velocity_level <= (others => C_VELOCITY_UNITY);
                r_bend_current   <= (others => C_BEND_UNITY);
                r_gains         <= (others => (others => '0'));
                r_release_start <= (others => (others => '0'));
                r_progress      <= (others => (others => '0'));
                r_states        <= (others => VOICE_IDLE);
            else
                if i_phase_reset = '1' then

                    r_phase_acc <= (others => (others => '0'));
                elsif w_issue = '1' then
                    v_voice := r_slot;
                    v_increment := unsigned(w_note_increment);
                    v_new_note := r_frame_start(v_voice) = '1';
                    v_start_attack := false;

                    if r_states(v_voice) /= VOICE_IDLE then
                        r_phase_acc(v_voice) <= r_phase_acc(v_voice) + w_bent_increment;
                    end if;

                    if r_states(v_voice) = VOICE_IDLE then
                        r_gains(v_voice) <= (others => '0');
                        r_phase_acc(v_voice) <= (others => '0');
                        if r_frame_active(v_voice) = '1' then
                            v_start_attack := true;
                            r_progress(v_voice) <= (others => '0');
                            r_states(v_voice) <= VOICE_ATTACK;
                        end if;

                    elsif v_new_note and r_frame_active(v_voice) = '1' and
                          r_states(v_voice) /= VOICE_REUSE then

                        r_progress(v_voice) <= (others => '0');
                        if r_gains(v_voice) = 0 then
                            r_phase_acc(v_voice) <= (others => '0');
                            v_start_attack := true;
                            r_states(v_voice) <= VOICE_ATTACK;
                        else
                            r_release_start(v_voice) <= r_gains(v_voice);
                            r_states(v_voice) <= VOICE_REUSE;
                        end if;

                    elsif r_frame_active(v_voice) = '0' and
                          r_states(v_voice) /= VOICE_RELEASE and
                          r_states(v_voice) /= VOICE_REUSE then

                        r_release_start(v_voice) <= r_gains(v_voice);
                        r_progress(v_voice) <= (others => '0');
                        if r_gains(v_voice) = 0 then
                            r_phase_acc(v_voice) <= (others => '0');
                            r_states(v_voice) <= VOICE_IDLE;
                        else
                            r_states(v_voice) <= VOICE_RELEASE;
                        end if;

                    elsif r_states(v_voice) = VOICE_SUSTAIN then
                        r_gains(v_voice) <= r_frame_sustain;

                    else

                        v_origin := (others => '0');
                        v_span := (others => '0');
                        case r_states(v_voice) is
                            when VOICE_ATTACK =>
                                v_rate := ramp_rate(r_frame_adsr(26 downto 0));
                            when VOICE_DECAY =>
                                v_rate := ramp_rate(r_frame_adsr(53 downto 27));
                                v_origin := C_ADSR_UNITY;
                                v_span := C_ADSR_UNITY - r_frame_sustain;
                            when VOICE_RELEASE =>
                                v_rate := ramp_rate(r_frame_adsr(97 downto 71));
                                v_origin := r_release_start(v_voice);
                                v_span := v_origin;
                            when others =>
                                v_rate := C_ADSR_REUSE;
                                v_origin := r_release_start(v_voice);
                                v_span := v_origin;
                        end case;
                        v_next := resize(r_progress(v_voice), 33) + resize(v_rate, 33);
                        if v_next(32) = '0' then
                            r_progress(v_voice) <= v_next(31 downto 0);
                            if r_states(v_voice) = VOICE_ATTACK then
                                r_gains(v_voice) <= resize(v_next(31 downto 16), 17);
                            else
                                v_product := v_span * v_next(31 downto 16);
                                r_gains(v_voice) <= v_origin - v_product(32 downto 16);
                            end if;
                        else
                            r_progress(v_voice) <= (others => '0');
                            case r_states(v_voice) is
                                when VOICE_ATTACK =>
                                    r_gains(v_voice) <= C_ADSR_UNITY;
                                    r_states(v_voice) <= VOICE_DECAY;
                                when VOICE_DECAY =>
                                    r_gains(v_voice) <= r_frame_sustain;
                                    r_states(v_voice) <= VOICE_SUSTAIN;
                                when others =>
                                    r_gains(v_voice) <= (others => '0');
                                    r_phase_acc(v_voice) <= (others => '0');
                                    if r_frame_active(v_voice) = '1' then
                                        v_start_attack := true;
                                        r_states(v_voice) <= VOICE_ATTACK;
                                    else
                                        r_states(v_voice) <= VOICE_IDLE;
                                    end if;
                            end case;
                        end if;
                    end if;

                    if v_start_attack then
                        v_source := r_frame_sources(v_voice);
                        v_velocity := r_frame_velocity(v_voice);
                        if v_velocity > C_VELOCITY_UNITY then
                            v_velocity := C_VELOCITY_UNITY;
                        end if;
                        r_phase_inc_hold(v_voice) <= v_increment;
                        r_voice_source(v_voice) <= v_source;
                        r_note_velocity(v_voice) <= v_velocity;
                    else
                        v_source := r_voice_source(v_voice);
                        v_velocity := r_note_velocity(v_voice);
                    end if;

                    if v_source(4) = '1' then
                        v_bend_target := C_BEND_UNITY;
                    else
                        v_bend_target := w_channel_bend(
                            to_integer(unsigned(v_source(3 downto 0))));
                    end if;
                    if r_frame_velocity_enabled = '0' or v_source(4) = '1' then
                        v_velocity := C_VELOCITY_UNITY;
                    end if;

                    if v_start_attack then
                        r_bend_current(v_voice) <= v_bend_target;
                        r_velocity_level(v_voice) <= v_velocity;
                    elsif r_states(v_voice) /= VOICE_IDLE then
                        r_bend_current(v_voice) <= slew(
                            r_bend_current(v_voice), v_bend_target, C_BEND_SLEW);
                        r_velocity_level(v_voice) <= slew(
                            r_velocity_level(v_voice), v_velocity, C_VELOCITY_SLEW);
                    end if;
                end if;
            end if;
        end if;
    end process;

    -- The wider sum holds all voice contributions until final gain and output limiting.
    p_mix : process(i_clk)
        variable v_voice : t_slot;
        variable v_gain_product : unsigned(25 downto 0);
        variable v_voice_product : signed(41 downto 0);
        variable v_sum : t_sum;
        variable v_master_product, v_pcm : signed(37 downto 0);
    begin
        if rising_edge(i_clk) then
            if i_reset_n = '0' then
                r_overrun <= '0';
                r_frame_open <= '0';
                r_m1_valid <= '0';
                r_m2_valid <= '0';
                r_master_valid <= '0';
                r_mix_acc <= (others => '0');
                r_mixed_sample <= (others => '0');
            elsif i_all_sound_off = '1' then
                r_frame_open <= '0';
                r_m1_valid <= '0';
                r_m2_valid <= '0';
                r_master_valid <= '0';
                r_mix_acc <= (others => '0');
                r_mixed_sample <= (others => '0');
            elsif i_sample_tick = '1' then
                if r_frame_open = '1' then
                    r_overrun <= '1';
                    -- synthesis translate_off
                    assert false report "Voice renderer missed its I2S deadline" severity failure;
                    -- synthesis translate_on
                end if;
                r_frame_open <= '1';
                r_m1_valid <= '0';
                r_m2_valid <= '0';
                r_master_valid <= '0';
                r_mix_acc <= (others => '0');
            elsif i_phase_reset = '1' then

                r_m1_valid <= '0';
                r_m2_valid <= '0';
                r_master_valid <= '0';
                r_mix_acc <= (others => '0');
                r_mixed_sample <= (others => '0');
            else
                r_m1_valid <= i_wave_valid and r_frame_open;
                if i_wave_valid = '1' and r_frame_open = '1' then
                    v_voice := to_integer(unsigned(i_wave_voice_id));
                    v_gain_product := r_gains(v_voice) * r_velocity_level(v_voice);
                    r_m1_gain <= v_gain_product(24 downto 8);
                    r_m1_sample <= shift_left(resize(signed(i_wave_sample), 24), 8);
                    if v_voice = g_voice_count-1 then
                        r_m1_last <= '1';
                    else
                        r_m1_last <= '0';
                    end if;
                end if;

                r_m2_valid <= r_m1_valid;
                if r_m1_valid = '1' then
                    v_voice_product := r_m1_sample * signed('0' & std_logic_vector(r_m1_gain));
                    r_m2_sample <= resize(shift_right(v_voice_product, 16), 24);
                    r_m2_last <= r_m1_last;
                end if;

                r_master_valid <= '0';
                if r_m2_valid = '1' then
                    v_sum := r_mix_acc + resize(r_m2_sample, t_sum'length);
                    r_mix_acc <= v_sum;
                    if r_m2_last = '1' then
                        r_master_sum <= v_sum;
                        r_master_valid <= '1';
                    end if;
                end if;

                if r_master_valid = '1' then

                    v_master_product := r_master_sum * signed('0' & i_master_gain);
                    v_pcm := shift_right(v_master_product, C_MIX_SHIFT + 8);
                    if v_pcm > to_signed(2**23-1, v_pcm'length) then
                        r_mixed_sample <= to_signed(2**23-1, 24);
                    elsif v_pcm < to_signed(-2**23, v_pcm'length) then
                        r_mixed_sample <= to_signed(-2**23, 24);
                    else
                        r_mixed_sample <= resize(v_pcm, 24);
                    end if;
                    r_frame_open <= '0';
                end if;
            end if;
        end if;
    end process;
end architecture;
