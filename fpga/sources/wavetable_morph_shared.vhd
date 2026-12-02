-- Stores the A/B waveforms and returns interpolated samples to the voice engine.
--
-- Each endpoint has a playing bank and an upload bank. The four BRAM banks each
-- contain 8192 signed 16-bit values representing nine harmonic-limited cycles.
-- All voices read the same banks. synth_poly_pkg defines their layout, matching
-- the samples produced by synth_bandlimit.cpp on the processor.
--
-- The 100 MHz control interface accepts upload, morph and ADSR commands from
-- i_command_word. A changed marker bit identifies each command. Uploads write
-- sequential addresses into the endpoint's inactive bank. After a complete upload,
-- the audio side fades down, switches the playing bank, resets phase and fades up.
-- o_status_word confirms commands and reports upload progress and engine status.
--
-- A voice request supplies its index, phase and pitch increment. The audio side
-- selects suitable pitch bands and reads neighboring phase samples. A and B are
-- read in parallel during a four-clock sequence. Three interpolation steps blend
-- A/B values, adjacent phase positions and neighboring pitch bands. The result
-- returns with its voice index through the sample output ports.
--
-- Morph moves gradually toward the requested value at each 48 kHz sample tick.
-- ADSR settings and the master fade gain are forwarded to the voice engine.
-- The audio clock is 12.288 MHz. Commands crossing between the clocks retain
-- their data until a synchronized confirmation returns. Each clock domain uses
-- its own synchronous active-low reset.

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use work.synth_adsr_pkg.all;
use work.synth_poly_pkg.all;

entity wavetable_morph_shared is
    generic (
        g_master_gain    : natural range 1 to 255 := 128;
        g_morph_slew_step : natural range 1 to 65535 := 128
    );
    port (
        i_ctrl_clk          : in  std_logic;
        i_ctrl_reset_n      : in  std_logic;
        i_audio_clk         : in  std_logic;
        i_audio_reset_n     : in  std_logic;
        i_sample_tick       : in  std_logic;

        i_command_word      : in  std_logic_vector(31 downto 0);
        o_status_word       : out std_logic_vector(31 downto 0);

        i_voice_valid       : in  std_logic;

    -- The reader accepts a new voice request every four audio clocks.
    o_voice_ready       : out std_logic;
        i_voice_id          : in  std_logic_vector(C_VOICE_ID_BITS-1 downto 0);
        i_phase             : in  std_logic_vector(23 downto 0);
        i_phase_inc         : in  std_logic_vector(23 downto 0);
        o_sample_valid      : out std_logic;
        o_sample_voice_id   : out std_logic_vector(C_VOICE_ID_BITS-1 downto 0);
        o_sample            : out std_logic_vector(15 downto 0);
        i_render_overrun    : in  std_logic;

        o_adsr_config       : out std_logic_vector(97 downto 0);
        o_master_gain       : out std_logic_vector(7 downto 0);
        o_phase_reset       : out std_logic
    );
end entity;

architecture rtl of wavetable_morph_shared is
    type t_ram is array (0 to C_PACKED_SAMPLES-1) of t_wave_sample;
    type t_bank_data is array (0 to 3) of t_wave_sample;
    subtype t_voice_id is std_logic_vector(C_VOICE_ID_BITS-1 downto 0);
    subtype t_read_step is natural range 0 to 3;

    signal r_bank_data : t_bank_data := (others => (others => '0'));
    signal r_have_a_audio : std_logic := '0';
    signal r_have_b_audio : std_logic := '0';
    signal r_read_step : t_read_step := 0;
    signal r_read_phase : t_phase_word := (others => '0');
    signal r_read_voice : t_voice_id := (others => '0');
    signal r_read_plan : t_level_plan := (0, 0, (others => '0'));
    signal w_input_plan : t_level_plan;
    signal w_issue_read : std_logic;
    signal w_read_address : t_pack_addr;
    signal w_read_fraction, w_read_blend : t_frac;
    signal w_read_enable : std_logic_vector(0 to 3);

    signal r_rd_valid, r_blend_valid, r_point_valid : std_logic := '0';
    signal r_rd_step, r_blend_step : t_read_step := 0;
    signal r_rd_voice, r_blend_voice, r_point_voice : t_voice_id := (others => '0');
    signal r_rd_frac, r_rd_band, r_rd_morph : t_frac := (others => '0');
    signal r_blend_frac, r_blend_band, r_point_band : t_frac := (others => '0');
    signal r_blended, r_previous, r_point, r_fine_point : t_wave_sample := (others => '0');
    signal r_point_coarse : std_logic := '0';
    signal r_result_valid : std_logic := '0';
    signal r_result_voice : t_voice_id := (others => '0');
    signal r_result : t_wave_sample := (others => '0');

    signal r_overrun_meta, r_overrun_s : std_logic := '0';
    signal r_upload_active_ctrl : std_logic := '0';

    signal r_write_enable_ctrl       : std_logic := '0';
    signal r_write_endpoint_ctrl : std_logic := '0';
    signal r_write_bank_ctrl     : std_logic := '1';
    signal r_write_addr_ctrl     : t_pack_addr :=
        (others => '0');
    signal r_write_data_ctrl     : t_wave_sample :=
        (others => '0');

    signal r_command_seen_ctrl        : std_logic := '0';
    signal r_ack_toggle_ctrl      : std_logic := '0';
    signal r_pending_ack_ctrl     : std_logic := '0';
    signal r_pending_kind_ctrl    : std_logic := '0';
    signal r_busy_ctrl            : std_logic := '0';
    signal r_table_ready_ctrl     : std_logic := '0';
    signal r_error_ctrl           : std_logic := '0';
    signal r_upload_endpoint_ctrl : std_logic := '0';
    signal r_write_count_ctrl     : integer range 0 to C_PACKED_SAMPLES := 0;

    signal r_active_a_audio : std_logic := '0';
    signal r_active_a_meta  : std_logic := '0';
    signal r_active_a_s  : std_logic := '0';
    signal r_active_b_audio : std_logic := '0';
    signal r_active_b_meta  : std_logic := '0';
    signal r_active_b_s  : std_logic := '0';

    signal r_commit_endpoint_ctrl : std_logic := '0';
    signal r_commit_endpoint_meta  : std_logic := '0';
    signal r_commit_endpoint_s  : std_logic := '0';
    signal r_commit_request_ctrl       : std_logic := '0';
    signal r_commit_request_meta       : std_logic := '0';
    signal r_commit_request_s       : std_logic := '0';
    signal r_commit_request_seen       : std_logic := '0';
    signal r_commit_done_audio     : std_logic := '0';
    signal r_commit_done_meta      : std_logic := '0';
    signal r_commit_done_s      : std_logic := '0';
    signal r_commit_done_seen      : std_logic := '0';

    signal r_setting_word_ctrl : std_logic_vector(29 downto 0) := (others => '0');
    signal r_setting_word_meta : std_logic_vector(29 downto 0) := (others => '0');
    signal r_setting_word_s : std_logic_vector(29 downto 0) := (others => '0');
    signal r_morph_target_audio : unsigned(15 downto 0) := (others => '0');
    signal r_morph_current_audio : unsigned(15 downto 0) := (others => '0');
    signal r_setting_request_ctrl    : std_logic := '0';
    signal r_setting_request_meta    : std_logic := '0';
    signal r_setting_request_s    : std_logic := '0';
    signal r_setting_request_seen    : std_logic := '0';
    signal r_setting_ack_audio   : std_logic := '0';
    signal r_setting_ack_meta    : std_logic := '0';
    signal r_setting_ack_s    : std_logic := '0';
    signal r_setting_ack_seen    : std_logic := '0';
    signal r_setting_capture_pending : std_logic := '0';
    signal r_adsr_config_audio : t_adsr_config := C_ADSR_DEFAULT;

    function valid_adsr_setting(i_index : std_logic_vector(1 downto 0);
                                i_value : t_adsr_rate) return boolean is
    begin
        if i_index = "10" then
            return i_value <= resize(C_ADSR_UNITY, i_value'length);
        end if;
        return i_value /= 0 and i_value <= C_ADSR_FASTEST;
    end function;

    signal r_gain_audio        : unsigned(7 downto 0) := (others => '0');
    signal r_phase_reset_audio : std_logic := '0';

    type t_commit_state is (IDLE, FADE_DOWN, SWITCH_BANK, FADE_UP);
    signal r_commit_state : t_commit_state := IDLE;

    attribute ASYNC_REG : string;
    attribute ASYNC_REG of r_overrun_meta : signal is "TRUE";
    attribute ASYNC_REG of r_overrun_s : signal is "TRUE";
    attribute ASYNC_REG of r_active_a_meta : signal is "TRUE";
    attribute ASYNC_REG of r_active_a_s : signal is "TRUE";
    attribute ASYNC_REG of r_active_b_meta : signal is "TRUE";
    attribute ASYNC_REG of r_active_b_s : signal is "TRUE";
    attribute ASYNC_REG of r_commit_endpoint_meta : signal is "TRUE";
    attribute ASYNC_REG of r_commit_endpoint_s : signal is "TRUE";
    attribute ASYNC_REG of r_commit_request_meta : signal is "TRUE";
    attribute ASYNC_REG of r_commit_request_s : signal is "TRUE";
    attribute ASYNC_REG of r_commit_done_meta : signal is "TRUE";
    attribute ASYNC_REG of r_commit_done_s : signal is "TRUE";
    attribute ASYNC_REG of r_setting_request_meta : signal is "TRUE";
    attribute ASYNC_REG of r_setting_request_s : signal is "TRUE";
    attribute ASYNC_REG of r_setting_ack_meta : signal is "TRUE";
    attribute ASYNC_REG of r_setting_ack_s : signal is "TRUE";
    attribute ASYNC_REG of r_setting_word_meta : signal is "TRUE";
    attribute ASYNC_REG of r_setting_word_s : signal is "TRUE";

begin
    o_adsr_config <= r_adsr_config_audio;
    o_master_gain <= std_logic_vector(r_gain_audio);
    o_phase_reset <= r_phase_reset_audio;

    -- Upload-count bits 12 and 13 use status bits 23 and 24.
    p_status_word : process(r_ack_toggle_ctrl, r_active_a_s, r_active_b_s,
                            r_busy_ctrl, r_table_ready_ctrl, r_error_ctrl,
                            r_upload_endpoint_ctrl, r_write_count_ctrl, r_overrun_s)
        variable v_status_word : std_logic_vector(31 downto 0);
        variable v_count : unsigned(13 downto 0);
    begin
        v_status_word := (others => '0');
        v_status_word(0) := r_ack_toggle_ctrl;
        v_status_word(1) := r_active_a_s;
        v_status_word(2) := r_busy_ctrl;
        v_status_word(3) := r_table_ready_ctrl;
        v_status_word(4) := r_error_ctrl;
        v_status_word(5) := r_active_b_s;
        v_status_word(6) := r_upload_endpoint_ctrl;
        v_count := to_unsigned(r_write_count_ctrl, 14);
        v_status_word(18 downto 7) := std_logic_vector(v_count(11 downto 0));
        v_status_word(24 downto 23) := std_logic_vector(v_count(13 downto 12));
        v_status_word(19) := '1';
        v_status_word(20) := '1';
        v_status_word(21) := '1';
        v_status_word(22) := r_overrun_s;
        o_status_word <= v_status_word;
    end process;

    p_control : process(i_ctrl_clk)
        variable v_opcode   : std_logic_vector(1 downto 0);
        variable v_endpoint : std_logic;
        variable v_address  : integer range 0 to C_PACKED_SAMPLES-1;
    begin
        if rising_edge(i_ctrl_clk) then
            r_overrun_meta <= i_render_overrun;
            r_overrun_s <= r_overrun_meta;
            r_active_a_meta <= r_active_a_audio;
            r_active_a_s <= r_active_a_meta;
            r_active_b_meta <= r_active_b_audio;
            r_active_b_s <= r_active_b_meta;
            r_commit_done_meta <= r_commit_done_audio;
            r_commit_done_s <= r_commit_done_meta;
            r_setting_ack_meta <= r_setting_ack_audio;
            r_setting_ack_s <= r_setting_ack_meta;
            r_write_enable_ctrl <= '0';

            if i_ctrl_reset_n = '0' then
                r_active_a_meta       <= '0';
                r_active_a_s       <= '0';
                r_active_b_meta       <= '0';
                r_active_b_s       <= '0';
                r_commit_done_meta    <= '0';
                r_commit_done_s    <= '0';
                r_setting_ack_meta      <= '0';
                r_setting_ack_s      <= '0';
                r_command_seen_ctrl       <= '0';
                r_ack_toggle_ctrl     <= '0';
                r_pending_ack_ctrl    <= '0';
                r_pending_kind_ctrl   <= '0';
                r_busy_ctrl           <= '0';
                r_table_ready_ctrl    <= '0';
                r_error_ctrl          <= '0';
                r_upload_endpoint_ctrl <= '0';
                r_upload_active_ctrl <= '0';
                r_overrun_meta <= '0';
                r_overrun_s <= '0';
                r_write_count_ctrl    <= 0;
                r_write_endpoint_ctrl    <= '0';
                r_write_bank_ctrl        <= '1';
                r_write_addr_ctrl        <= (others => '0');
                r_write_data_ctrl        <= (others => '0');
                r_commit_endpoint_ctrl <= '0';
                r_commit_request_ctrl     <= '0';
                r_commit_done_seen    <= '0';
                r_setting_word_ctrl   <= (others => '0');
                r_setting_request_ctrl      <= '0';
                r_setting_ack_seen      <= '0';
            elsif r_busy_ctrl = '1' then
                if (r_pending_kind_ctrl = '0') and
                   (r_commit_done_s /= r_commit_done_seen) then
                    r_commit_done_seen   <= r_commit_done_s;
                    r_busy_ctrl           <= '0';
                    r_table_ready_ctrl    <= '0';
                    r_upload_active_ctrl <= '0';
                    r_write_count_ctrl    <= 0;
                    r_ack_toggle_ctrl     <= r_pending_ack_ctrl;
                elsif (r_pending_kind_ctrl = '1') and
                      (r_setting_ack_s /= r_setting_ack_seen) then
                    r_setting_ack_seen  <= r_setting_ack_s;
                    r_busy_ctrl       <= '0';
                    r_ack_toggle_ctrl <= r_pending_ack_ctrl;
                end if;
            elsif i_command_word(31) /= r_command_seen_ctrl then
                r_command_seen_ctrl <= i_command_word(31);
                v_opcode := i_command_word(30 downto 29);
                v_endpoint := i_command_word(17);
                if v_opcode = "00" then

                    v_address := to_integer(unsigned(i_command_word(28 downto 16)));
                    if r_upload_active_ctrl = '1' and v_address = r_write_count_ctrl then
                        r_write_enable_ctrl <= '1';
                        r_write_addr_ctrl <= unsigned(i_command_word(28 downto 16));
                        r_write_data_ctrl <= signed(i_command_word(15 downto 0));
                        r_write_count_ctrl <= r_write_count_ctrl + 1;
                        if v_address = C_PACKED_SAMPLES-1 then
                            r_table_ready_ctrl <= '1';
                        end if;
                    else
                        r_error_ctrl <= '1';
                        r_upload_active_ctrl <= '0';
                        r_table_ready_ctrl <= '0';
                    end if;
                    r_ack_toggle_ctrl <= i_command_word(31);

                elsif v_opcode = "01" then
                    if i_command_word(16) = '1' then

                        r_error_ctrl <= '0';
                        r_table_ready_ctrl <= '0';
                        r_upload_active_ctrl <= '1';
                        r_upload_endpoint_ctrl <= v_endpoint;
                        r_write_endpoint_ctrl <= v_endpoint;
                        r_write_count_ctrl <= 0;
                        if v_endpoint = '0' then
                            r_write_bank_ctrl <= not r_active_a_s;
                        else
                            r_write_bank_ctrl <= not r_active_b_s;
                        end if;
                        r_ack_toggle_ctrl <= i_command_word(31);
                    elsif r_upload_active_ctrl = '1' and r_table_ready_ctrl = '1' and
                          r_write_count_ctrl = C_PACKED_SAMPLES and
                          r_upload_endpoint_ctrl = v_endpoint then
                        r_busy_ctrl <= '1';
                        r_pending_kind_ctrl <= '0';
                        r_pending_ack_ctrl <= i_command_word(31);
                        r_error_ctrl <= '0';
                        r_commit_endpoint_ctrl <= v_endpoint;
                        r_commit_request_ctrl <= not r_commit_request_ctrl;
                    else
                        r_error_ctrl <= '1';
                        r_ack_toggle_ctrl <= i_command_word(31);
                    end if;

                else

                    if v_opcode = "11" and not valid_adsr_setting(
                        i_command_word(28 downto 27), unsigned(i_command_word(26 downto 0))) then
                        r_error_ctrl      <= '1';
                        r_ack_toggle_ctrl <= i_command_word(31);
                    else
                        r_busy_ctrl            <= '1';
                        r_pending_kind_ctrl    <= '1';
                        r_pending_ack_ctrl     <= i_command_word(31);
                        r_error_ctrl           <= '0';
                        r_setting_word_ctrl    <= i_command_word(29 downto 0);
                        r_setting_request_ctrl <= not r_setting_request_ctrl;
                    end if;
                end if;
            end if;
        end if;
    end process;

    p_audio_control : process(i_audio_clk)
        variable v_difference : unsigned(15 downto 0);
        constant C_STEP_VALUE : unsigned(15 downto 0) :=
            to_unsigned(g_morph_slew_step, 16);
    begin
        if rising_edge(i_audio_clk) then
            r_commit_request_meta <= r_commit_request_ctrl;
            r_commit_request_s <= r_commit_request_meta;
            r_commit_endpoint_meta <= r_commit_endpoint_ctrl;
            r_commit_endpoint_s <= r_commit_endpoint_meta;
            r_setting_request_meta <= r_setting_request_ctrl;
            r_setting_request_s <= r_setting_request_meta;
            r_setting_word_meta <= r_setting_word_ctrl;
            r_setting_word_s <= r_setting_word_meta;
            r_phase_reset_audio <= '0';

            if i_audio_reset_n = '0' then
                r_commit_request_meta      <= '0';
                r_commit_request_s      <= '0';
                r_commit_request_seen      <= '0';
                r_commit_endpoint_meta <= '0';
                r_commit_endpoint_s <= '0';
                r_commit_done_audio    <= '0';
                r_active_a_audio       <= '0';
                r_active_b_audio       <= '0';
                r_have_a_audio         <= '0';
                r_have_b_audio         <= '0';
                r_setting_request_meta       <= '0';
                r_setting_request_s       <= '0';
                r_setting_request_seen       <= '0';
                r_setting_ack_audio      <= '0';
                r_setting_capture_pending <= '0';
                r_adsr_config_audio <= C_ADSR_DEFAULT;
                r_setting_word_meta    <= (others => '0');
                r_setting_word_s    <= (others => '0');
                r_morph_target_audio   <= (others => '0');
                r_morph_current_audio  <= (others => '0');
                r_gain_audio           <= (others => '0');
                r_phase_reset_audio    <= '0';
                r_commit_state         <= IDLE;
            else
                if r_setting_request_s /= r_setting_request_seen then
                    r_setting_request_seen <= r_setting_request_s;

                    r_setting_capture_pending <= '1';

                -- Capture the data one audio clock after recognizing the request marker.
                elsif r_setting_capture_pending = '1' then
                    r_setting_capture_pending <= '0';
                    if r_setting_word_s(29) = '0' then
                        r_morph_target_audio <= unsigned(r_setting_word_s(15 downto 0));
                    else
                        case r_setting_word_s(28 downto 27) is
                            when "00" =>
                                r_adsr_config_audio(26 downto 0) <= r_setting_word_s(26 downto 0);
                            when "01" =>
                                r_adsr_config_audio(53 downto 27) <= r_setting_word_s(26 downto 0);
                            when "10" =>
                                r_adsr_config_audio(70 downto 54) <= r_setting_word_s(16 downto 0);
                            when others =>
                                r_adsr_config_audio(97 downto 71) <= r_setting_word_s(26 downto 0);
                        end case;
                    end if;
                    r_setting_ack_audio <= r_setting_request_seen;
                end if;

                if i_sample_tick = '1' then
                    if r_morph_current_audio < r_morph_target_audio then
                        v_difference := r_morph_target_audio - r_morph_current_audio;
                        if v_difference <= C_STEP_VALUE then
                            r_morph_current_audio <= r_morph_target_audio;
                        else
                            r_morph_current_audio <=
                                r_morph_current_audio + C_STEP_VALUE;
                        end if;
                    elsif r_morph_current_audio > r_morph_target_audio then
                        v_difference := r_morph_current_audio - r_morph_target_audio;
                        if v_difference <= C_STEP_VALUE then
                            r_morph_current_audio <= r_morph_target_audio;
                        else
                            r_morph_current_audio <=
                                r_morph_current_audio - C_STEP_VALUE;
                        end if;
                    end if;

                    case r_commit_state is
                        when IDLE =>
                            if r_commit_request_s /= r_commit_request_seen then
                                r_commit_request_seen <= r_commit_request_s;
                                if r_gain_audio = 0 then
                                    r_commit_state <= SWITCH_BANK;
                                else
                                    r_commit_state <= FADE_DOWN;
                                end if;
                            end if;

                        when FADE_DOWN =>
                            if r_gain_audio = 0 then
                                r_commit_state <= SWITCH_BANK;
                            else
                                r_gain_audio <= r_gain_audio - 1;
                            end if;

                        when SWITCH_BANK =>
                            if r_commit_endpoint_s = '0' then
                                r_active_a_audio <= not r_active_a_audio;
                                r_have_a_audio <= '1';
                            else
                                r_active_b_audio <= not r_active_b_audio;
                                r_have_b_audio <= '1';
                            end if;
                            r_phase_reset_audio <= '1';
                            r_commit_state <= FADE_UP;

                        when FADE_UP =>
                            if r_gain_audio < g_master_gain then
                                r_gain_audio <= r_gain_audio + 1;
                            else
                                r_commit_done_audio <= not r_commit_done_audio;
                                r_commit_state <= IDLE;
                            end if;
                    end case;
                end if;
            end if;
        end if;
    end process;

    o_voice_ready <= '1' when r_read_step = 0 else '0';
    o_sample_valid <= r_result_valid;
    o_sample_voice_id <= r_result_voice;
    o_sample <= std_logic_vector(r_result);
    w_input_plan <= choose_levels(unsigned(i_phase_inc));
    w_issue_read <= '1' when i_audio_reset_n = '1' and
                             (r_read_step /= 0 or i_voice_valid = '1') else '0';

    p_read_address : process(r_read_step, w_input_plan, i_phase, r_read_phase, r_read_plan)
        variable v_level : t_level_id;
        variable v_phase : t_phase_word;
        variable v_next : boolean;
    begin
        v_phase := r_read_phase;
        w_read_blend <= r_read_plan.blend;
        case r_read_step is
            when 0 =>
                v_phase := unsigned(i_phase);
                v_level := w_input_plan.fine;
                w_read_blend <= w_input_plan.blend;
                v_next := false;
            when 1 =>
                v_level := r_read_plan.fine;
                v_next := true;
            when 2 =>
                v_level := r_read_plan.coarse;
                v_next := false;
            when others =>
                v_level := r_read_plan.coarse;
                v_next := true;
        end case;
        w_read_address <= wave_address(v_phase, v_level, v_next);
        w_read_fraction <= phase_fraction(v_phase, v_level);
    end process;

    w_read_enable(0) <= w_issue_read and r_have_a_audio and not r_active_a_audio;
    w_read_enable(1) <= w_issue_read and r_have_a_audio and r_active_a_audio;
    w_read_enable(2) <= w_issue_read and r_have_b_audio and not r_active_b_audio;
    w_read_enable(3) <= w_issue_read and r_have_b_audio and r_active_b_audio;

    g_ram : for v_bank in 0 to 3 generate
        constant C_BANK_ID : std_logic_vector(1 downto 0) :=
            std_logic_vector(to_unsigned(v_bank, 2));
        signal r_memory : t_ram;
        attribute ram_style : string;
        attribute ram_style of r_memory : signal is "block";
    begin
        p_write : process(i_ctrl_clk)
        begin
            if rising_edge(i_ctrl_clk) then
                if i_ctrl_reset_n = '1' and r_write_enable_ctrl = '1' and
                   r_write_endpoint_ctrl = C_BANK_ID(1) and
                   r_write_bank_ctrl = C_BANK_ID(0) then
                    r_memory(to_integer(r_write_addr_ctrl)) <= r_write_data_ctrl;
                end if;
            end if;
        end process;

        p_read : process(i_audio_clk)
        begin
            if rising_edge(i_audio_clk) then
                if w_read_enable(v_bank) = '1' then
                    r_bank_data(v_bank) <= r_memory(to_integer(w_read_address));
                end if;
            end if;
        end process;
    end generate;

    p_request : process(i_audio_clk)
    begin
        if rising_edge(i_audio_clk) then
            if i_audio_reset_n = '0' then
                r_read_step <= 0;
                r_rd_valid <= '0';
            else
                r_rd_valid <= w_issue_read;
                if w_issue_read = '1' then
                    r_rd_step <= r_read_step;
                    r_rd_frac <= w_read_fraction;
                    r_rd_band <= w_read_blend;
                    r_rd_morph <= r_morph_current_audio;
                    if r_read_step = 0 then
                        r_read_phase <= unsigned(i_phase);
                        r_read_plan <= w_input_plan;
                        r_read_voice <= i_voice_id;
                        r_rd_voice <= i_voice_id;
                    else
                        r_rd_voice <= r_read_voice;
                    end if;
                    if r_read_step = 3 then
                        r_read_step <= 0;
                    else
                        r_read_step <= r_read_step + 1;
                    end if;
                end if;
            end if;
        end if;
    end process;

    p_read_pipeline : process(i_audio_clk)
        variable v_a, v_b : t_wave_sample;
    begin
        if rising_edge(i_audio_clk) then
            if i_audio_reset_n = '0' then
                r_blend_valid <= '0';
                r_point_valid <= '0';
                r_result_valid <= '0';
                r_result <= (others => '0');
            else
                r_blend_valid <= r_rd_valid;
                if r_rd_valid = '1' then
                    if r_active_a_audio = '0' then
                        v_a := r_bank_data(0);
                    else
                        v_a := r_bank_data(1);
                    end if;
                    if r_active_b_audio = '0' then
                        v_b := r_bank_data(2);
                    else
                        v_b := r_bank_data(3);
                    end if;
                    if r_have_a_audio = '0' and r_have_b_audio = '0' then
                        v_a := (others => '0');
                        v_b := (others => '0');
                    elsif r_have_a_audio = '0' then
                        v_a := v_b;
                    elsif r_have_b_audio = '0' then
                        v_b := v_a;
                    end if;
                    r_blended <= lerp16(v_a, v_b, r_rd_morph);
                    r_blend_step <= r_rd_step;
                    r_blend_frac <= r_rd_frac;
                    r_blend_band <= r_rd_band;
                    r_blend_voice <= r_rd_voice;
                end if;

                r_point_valid <= '0';
                if r_blend_valid = '1' then
                    if r_blend_step = 0 or r_blend_step = 2 then
                        r_previous <= r_blended;
                    else
                        r_point <= lerp16(r_previous, r_blended, r_blend_frac);
                        r_point_valid <= '1';
                        r_point_voice <= r_blend_voice;
                        r_point_band <= r_blend_band;
                        if r_blend_step = 3 then
                            r_point_coarse <= '1';
                        else
                            r_point_coarse <= '0';
                        end if;
                    end if;
                end if;

                r_result_valid <= '0';
                if r_point_valid = '1' then
                    if r_point_coarse = '0' then
                        r_fine_point <= r_point;
                    else
                        r_result <= lerp16(r_fine_point, r_point, r_point_band);
                        r_result_voice <= r_point_voice;
                        r_result_valid <= '1';
                    end if;
                end if;
            end if;
        end if;
    end process;
end architecture;
