-- Connects MIDI note allocation, waveform memory and the 32-voice audio engine.
--
-- The processor writes MIDI events through i_midi_word and sends waveform,
-- morph and ADSR commands through i_table_word. o_table_status returns command
-- confirmations and engine status. These ports connect to the AXI GPIO blocks.
--
-- ps_midi_note_rx assigns notes to voice slots. oscillator_voice_bank calculates
-- each voice's phase and amplitude, while wavetable_morph_shared returns the
-- waveform values for those phases. The mixed 24-bit result feeds i2s_audio_out.
--
-- The control interface uses i_ctrl_clk at 100 MHz. Audio processing uses
-- i_audio_clk at 12.288 MHz, with i_sample_tick marking each 48 kHz frame.
-- Each clock domain has its own active-low reset. Port widths are fixed here
-- for Vivado's block design, with internal formats defined in the packages.

library ieee;
use ieee.std_logic_1164.all;
use work.synth_poly_pkg.all;

entity synth_audio_core is
    port (
        i_ctrl_clk : in std_logic;
        i_ctrl_reset_n : in std_logic;
        i_audio_clk : in std_logic;
        i_audio_reset_n : in std_logic;
        i_sample_tick : in std_logic;
        i_midi_word : in std_logic_vector(31 downto 0);
        i_table_word : in std_logic_vector(31 downto 0);
        o_table_status : out std_logic_vector(31 downto 0);
        o_audio_sample : out std_logic_vector(23 downto 0)
    );
end entity;

architecture rtl of synth_audio_core is
    signal w_busy, w_active, w_start : std_logic_vector(C_VOICE_COUNT-1 downto 0);
    signal w_notes : std_logic_vector(8*C_VOICE_COUNT-1 downto 0);
    signal w_sources : std_logic_vector(5*C_VOICE_COUNT-1 downto 0);
    signal w_velocity : std_logic_vector(9*C_VOICE_COUNT-1 downto 0);
    signal w_bend : std_logic_vector(271 downto 0);
    signal w_velocity_enabled, w_panic : std_logic;

    signal w_phase_reset, w_overrun : std_logic;
    signal w_master_gain : std_logic_vector(7 downto 0);
    signal w_adsr : std_logic_vector(97 downto 0);
    signal w_request, w_ready, w_sample_valid : std_logic;
    signal w_request_id, w_sample_id : std_logic_vector(C_VOICE_ID_BITS-1 downto 0);
    signal w_phase, w_increment : std_logic_vector(23 downto 0);
    signal w_sample : std_logic_vector(15 downto 0);
begin
    u_allocator : entity work.ps_midi_note_rx
        generic map (g_voice_count => C_VOICE_COUNT)
        port map (
            i_clk => i_audio_clk, i_reset_n => i_audio_reset_n,
            i_ps_event_word_a => i_midi_word, i_voice_busy => w_busy,
            o_note_bus => w_notes, o_voice_active => w_active, o_voice_start => w_start,
            o_all_sound_off => w_panic, o_voice_source_bus => w_sources,
            o_velocity_gain_bus => w_velocity, o_velocity_enabled => w_velocity_enabled,
            o_bend_ratio_bus => w_bend, o_last_note => open, o_event_strobe => open
        );

    u_tables : entity work.wavetable_morph_shared
        port map (
            i_ctrl_clk => i_ctrl_clk, i_ctrl_reset_n => i_ctrl_reset_n,
            i_audio_clk => i_audio_clk, i_audio_reset_n => i_audio_reset_n,
            i_sample_tick => i_sample_tick, i_command_word => i_table_word,
            o_status_word => o_table_status, i_voice_valid => w_request,
            o_voice_ready => w_ready, i_voice_id => w_request_id,
            i_phase => w_phase, i_phase_inc => w_increment,
            o_sample_valid => w_sample_valid, o_sample_voice_id => w_sample_id,
            o_sample => w_sample, i_render_overrun => w_overrun,
            o_adsr_config => w_adsr, o_master_gain => w_master_gain,
            o_phase_reset => w_phase_reset
        );

    u_renderer : entity work.oscillator_voice_bank
        generic map (g_voice_count => C_VOICE_COUNT)
        port map (
            i_clk => i_audio_clk, i_reset_n => i_audio_reset_n, i_sample_tick => i_sample_tick,
            i_phase_reset => w_phase_reset, i_master_gain => w_master_gain,
            i_adsr_config => w_adsr, i_note_bus => w_notes,
            i_voice_active => w_active, i_voice_start => w_start, i_all_sound_off => w_panic,
            i_voice_source_bus => w_sources, i_velocity_gain_bus => w_velocity,
            i_velocity_enabled => w_velocity_enabled, i_bend_ratio_bus => w_bend,
            o_voice_busy => w_busy, i_wave_ready => w_ready, o_wave_valid => w_request,
            o_wave_voice_id => w_request_id, o_wave_phase => w_phase,
            o_wave_increment => w_increment, i_wave_valid => w_sample_valid,
            i_wave_voice_id => w_sample_id, i_wave_sample => w_sample,
            o_mixed_sample => o_audio_sample, o_render_overrun => w_overrun
        );
end architecture;
