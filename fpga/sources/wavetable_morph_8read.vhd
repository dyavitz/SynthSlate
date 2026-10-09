-- Stores two double-buffered wavetables and blends them for all eight voices.
-- Doing the morph here lets the slider move without rewriting a full table.

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;


entity wavetable_morph_8read is
    generic (
        g_data_width     : positive := 24;
        g_storage_width  : positive := 16;
        g_lut_addr_bits  : positive := 11;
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

        i_read_addr_bus     : in  std_logic_vector(8*g_lut_addr_bits-1 downto 0);
        o_read_data_bus     : out std_logic_vector(8*g_data_width-1 downto 0);

        o_master_gain       : out std_logic_vector(7 downto 0);
        o_phase_reset       : out std_logic
    );
end entity;

architecture rtl of wavetable_morph_8read is
    constant C_TABLE_SIZE : positive := 2**g_lut_addr_bits;

    type t_ram is array (0 to C_TABLE_SIZE-1) of
        signed(g_storage_width-1 downto 0);
    type t_sample_array is array (0 to 7) of
        signed(g_storage_width-1 downto 0);

    signal r_a_bank0_data : t_sample_array := (others => (others => '0'));
    signal r_a_bank1_data : t_sample_array := (others => (others => '0'));
    signal r_b_bank0_data : t_sample_array := (others => (others => '0'));
    signal r_b_bank1_data : t_sample_array := (others => (others => '0'));

    signal r_write_enable_ctrl       : std_logic := '0';
    signal r_write_endpoint_ctrl : std_logic := '0';
    signal r_write_bank_ctrl     : std_logic := '1';
    signal r_write_addr_ctrl     : unsigned(g_lut_addr_bits-1 downto 0) :=
        (others => '0');
    signal r_write_data_ctrl     : signed(g_storage_width-1 downto 0) :=
        (others => '0');

    signal r_command_seen_ctrl        : std_logic := '0';
    signal r_ack_toggle_ctrl      : std_logic := '0';
    signal r_pending_ack_ctrl     : std_logic := '0';
    signal r_pending_kind_ctrl    : std_logic := '0';
    signal r_busy_ctrl            : std_logic := '0';
    signal r_table_ready_ctrl     : std_logic := '0';
    signal r_error_ctrl           : std_logic := '0';
    signal r_upload_endpoint_ctrl : std_logic := '0';
    signal r_expected_addr_ctrl   : integer range 0 to C_TABLE_SIZE := 0;
    signal r_write_count_ctrl     : integer range 0 to C_TABLE_SIZE := 0;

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

    signal r_morph_target_ctrl : unsigned(15 downto 0) := (others => '0');
    signal r_morph_target_meta : unsigned(15 downto 0) := (others => '0');
    signal r_morph_target_s : unsigned(15 downto 0) := (others => '0');
    signal r_morph_target_audio : unsigned(15 downto 0) := (others => '0');
    signal r_morph_current_audio : unsigned(15 downto 0) := (others => '0');
    signal r_morph_request_ctrl    : std_logic := '0';
    signal r_morph_request_meta    : std_logic := '0';
    signal r_morph_request_s    : std_logic := '0';
    signal r_morph_request_seen    : std_logic := '0';
    signal r_morph_ack_audio   : std_logic := '0';
    signal r_morph_ack_meta    : std_logic := '0';
    signal r_morph_ack_s    : std_logic := '0';
    signal r_morph_ack_seen    : std_logic := '0';

    signal r_gain_audio        : unsigned(7 downto 0) := (others => '0');
    signal r_phase_reset_audio : std_logic := '0';

    type t_commit_state is (IDLE, FADE_DOWN, SWITCH_BANK, FADE_UP);
    signal r_commit_state : t_commit_state := IDLE;

    attribute ASYNC_REG : string;
    attribute ASYNC_REG of r_active_a_meta : signal is "TRUE";
    attribute ASYNC_REG of r_active_a_s : signal is "TRUE";
    attribute ASYNC_REG of r_active_b_meta : signal is "TRUE";
    attribute ASYNC_REG of r_active_b_s : signal is "TRUE";
    attribute ASYNC_REG of r_commit_request_meta : signal is "TRUE";
    attribute ASYNC_REG of r_commit_request_s : signal is "TRUE";
    attribute ASYNC_REG of r_commit_done_meta : signal is "TRUE";
    attribute ASYNC_REG of r_commit_done_s : signal is "TRUE";
    attribute ASYNC_REG of r_morph_request_meta : signal is "TRUE";
    attribute ASYNC_REG of r_morph_request_s : signal is "TRUE";
    attribute ASYNC_REG of r_morph_ack_meta : signal is "TRUE";
    attribute ASYNC_REG of r_morph_ack_s : signal is "TRUE";
    attribute ASYNC_REG of r_morph_target_meta : signal is "TRUE";
    attribute ASYNC_REG of r_morph_target_s : signal is "TRUE";

begin
    o_master_gain <= std_logic_vector(r_gain_audio);
    o_phase_reset <= r_phase_reset_audio;

    p_status_word : process(r_ack_toggle_ctrl, r_active_a_s, r_active_b_s,
                            r_busy_ctrl, r_table_ready_ctrl, r_error_ctrl,
                            r_upload_endpoint_ctrl, r_write_count_ctrl)
        variable v_status_word : std_logic_vector(31 downto 0);
    begin
        v_status_word := (others => '0');
        v_status_word(0) := r_ack_toggle_ctrl;
        v_status_word(1) := r_active_a_s;
        v_status_word(2) := r_busy_ctrl;
        v_status_word(3) := r_table_ready_ctrl;
        v_status_word(4) := r_error_ctrl;
        v_status_word(5) := r_active_b_s;
        v_status_word(6) := r_upload_endpoint_ctrl;
        v_status_word(18 downto 7) := std_logic_vector(
            to_unsigned(r_write_count_ctrl, 12));
        o_status_word <= v_status_word;
    end process;

    -- Validate the PS stream and keep writes pointed at an inactive bank.
    p_control : process(i_ctrl_clk)
        variable v_opcode   : std_logic_vector(1 downto 0);
        variable v_endpoint : std_logic;
        variable v_address  : integer range 0 to C_TABLE_SIZE-1;
    begin
        if rising_edge(i_ctrl_clk) then
            r_active_a_meta <= r_active_a_audio;
            r_active_a_s <= r_active_a_meta;
            r_active_b_meta <= r_active_b_audio;
            r_active_b_s <= r_active_b_meta;
            r_commit_done_meta <= r_commit_done_audio;
            r_commit_done_s <= r_commit_done_meta;
            r_morph_ack_meta <= r_morph_ack_audio;
            r_morph_ack_s <= r_morph_ack_meta;
            r_write_enable_ctrl <= '0';

            if i_ctrl_reset_n = '0' then
                r_active_a_meta       <= '0';
                r_active_a_s       <= '0';
                r_active_b_meta       <= '0';
                r_active_b_s       <= '0';
                r_commit_done_meta    <= '0';
                r_commit_done_s    <= '0';
                r_morph_ack_meta      <= '0';
                r_morph_ack_s      <= '0';
                r_command_seen_ctrl       <= '0';
                r_ack_toggle_ctrl     <= '0';
                r_pending_ack_ctrl    <= '0';
                r_pending_kind_ctrl   <= '0';
                r_busy_ctrl           <= '0';
                r_table_ready_ctrl    <= '0';
                r_error_ctrl          <= '0';
                r_upload_endpoint_ctrl <= '0';
                r_expected_addr_ctrl  <= 0;
                r_write_count_ctrl    <= 0;
                r_write_endpoint_ctrl    <= '0';
                r_write_bank_ctrl        <= '1';
                r_write_addr_ctrl        <= (others => '0');
                r_write_data_ctrl        <= (others => '0');
                r_commit_endpoint_ctrl <= '0';
                r_commit_request_ctrl     <= '0';
                r_commit_done_seen    <= '0';
                r_morph_target_ctrl   <= (others => '0');
                r_morph_request_ctrl      <= '0';
                r_morph_ack_seen      <= '0';
            elsif r_busy_ctrl = '1' then
                if (r_pending_kind_ctrl = '0') and
                   (r_commit_done_s /= r_commit_done_seen) then
                    r_commit_done_seen   <= r_commit_done_s;
                    r_busy_ctrl           <= '0';
                    r_table_ready_ctrl    <= '0';
                    r_expected_addr_ctrl  <= 0;
                    r_write_count_ctrl    <= 0;
                    r_ack_toggle_ctrl     <= r_pending_ack_ctrl;
                elsif (r_pending_kind_ctrl = '1') and
                      (r_morph_ack_s /= r_morph_ack_seen) then
                    r_morph_ack_seen  <= r_morph_ack_s;
                    r_busy_ctrl       <= '0';
                    r_ack_toggle_ctrl <= r_pending_ack_ctrl;
                end if;
            elsif i_command_word(31) /= r_command_seen_ctrl then
                r_command_seen_ctrl <= i_command_word(31);
                v_opcode := i_command_word(30 downto 29);
                v_endpoint := i_command_word(17);
                v_address := to_integer(unsigned(i_command_word(28 downto 18)));

                if v_opcode = "00" then
                    if v_address = 0 then
                        r_error_ctrl           <= '0';
                        r_table_ready_ctrl     <= '0';
                        r_upload_endpoint_ctrl <= v_endpoint;
                        r_expected_addr_ctrl   <= 1;
                        r_write_count_ctrl     <= 1;
                        r_write_enable_ctrl           <= '1';
                        r_write_endpoint_ctrl     <= v_endpoint;
                        if v_endpoint = '0' then
                            r_write_bank_ctrl <= not r_active_a_s;
                        else
                            r_write_bank_ctrl <= not r_active_b_s;
                        end if;
                        r_write_addr_ctrl <= (others => '0');
                        r_write_data_ctrl <= signed(i_command_word(15 downto 0));
                    elsif (v_endpoint = r_upload_endpoint_ctrl) and
                          (v_address = r_expected_addr_ctrl) and
                          (r_expected_addr_ctrl < C_TABLE_SIZE) then
                        r_write_enable_ctrl       <= '1';
                        r_write_endpoint_ctrl <= v_endpoint;
                        r_write_addr_ctrl <= unsigned(i_command_word(28 downto 18));
                        r_write_data_ctrl <= signed(i_command_word(15 downto 0));
                        r_write_count_ctrl <= r_write_count_ctrl + 1;
                        if v_address = C_TABLE_SIZE-1 then
                            r_expected_addr_ctrl <= C_TABLE_SIZE;
                            r_table_ready_ctrl <= '1';
                        else
                            r_expected_addr_ctrl <= r_expected_addr_ctrl + 1;
                        end if;
                    else
                        r_error_ctrl       <= '1';
                        r_table_ready_ctrl <= '0';
                    end if;
                    r_ack_toggle_ctrl <= i_command_word(31);

                elsif v_opcode = "01" then
                    if (r_table_ready_ctrl = '1') and
                       (r_write_count_ctrl = C_TABLE_SIZE) and
                       (v_endpoint = r_upload_endpoint_ctrl) then
                        r_busy_ctrl            <= '1';
                        r_pending_kind_ctrl    <= '0';
                        r_pending_ack_ctrl     <= i_command_word(31);
                        r_error_ctrl           <= '0';
                        r_commit_endpoint_ctrl <= v_endpoint;
                        r_commit_request_ctrl      <= not r_commit_request_ctrl;
                    else
                        r_error_ctrl      <= '1';
                        r_ack_toggle_ctrl <= i_command_word(31);
                    end if;

                elsif v_opcode = "10" then
                    r_busy_ctrl          <= '1';
                    r_pending_kind_ctrl  <= '1';
                    r_pending_ack_ctrl   <= i_command_word(31);
                    r_error_ctrl         <= '0';
                    r_morph_target_ctrl  <= unsigned(i_command_word(15 downto 0));
                    r_morph_request_ctrl     <= not r_morph_request_ctrl;

                else
                    r_error_ctrl      <= '1';
                    r_ack_toggle_ctrl <= i_command_word(31);
                end if;
            end if;
        end if;
    end process;

    -- Capture requests, slew the morph value, and handle quiet bank swaps.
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
            r_morph_request_meta <= r_morph_request_ctrl;
            r_morph_request_s <= r_morph_request_meta;
            r_morph_target_meta <= r_morph_target_ctrl;
            r_morph_target_s <= r_morph_target_meta;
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
                r_morph_request_meta       <= '0';
                r_morph_request_s       <= '0';
                r_morph_request_seen       <= '0';
                r_morph_ack_audio      <= '0';
                r_morph_target_meta    <= (others => '0');
                r_morph_target_s    <= (others => '0');
                r_morph_target_audio   <= (others => '0');
                r_morph_current_audio  <= (others => '0');
                r_gain_audio           <= (others => '0');
                r_phase_reset_audio    <= '0';
                r_commit_state         <= IDLE;
            else
                if r_morph_request_s /= r_morph_request_seen then
                    r_morph_request_seen <= r_morph_request_s;
                    r_morph_target_audio <= r_morph_target_s;
                    r_morph_ack_audio <= r_morph_request_s;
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
                            else
                                r_active_b_audio <= not r_active_b_audio;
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

    -- Each endpoint has two banks, and each bank is copied for eight read ports.
    gen_a_bank0 : for v_voice in 0 to 7 generate
        signal r_memory : t_ram;
        attribute ram_style : string;
        attribute ram_style of r_memory : signal is "block";
    begin
        p_write : process(i_ctrl_clk)
        begin
            if rising_edge(i_ctrl_clk) then
                if (r_write_enable_ctrl = '1') and (r_write_endpoint_ctrl = '0') and
                   (r_write_bank_ctrl = '0') then
                    r_memory(to_integer(r_write_addr_ctrl)) <= r_write_data_ctrl;
                end if;
            end if;
        end process;
        p_read : process(i_audio_clk)
        begin
            if rising_edge(i_audio_clk) then
                if i_audio_reset_n = '0' then
                    r_a_bank0_data(v_voice) <= (others => '0');
                else
                    r_a_bank0_data(v_voice) <= r_memory(to_integer(unsigned(
                        i_read_addr_bus((v_voice+1)*g_lut_addr_bits-1 downto
                                    v_voice*g_lut_addr_bits))));
                end if;
            end if;
        end process;
    end generate;

    gen_a_bank1 : for v_voice in 0 to 7 generate
        signal r_memory : t_ram;
        attribute ram_style : string;
        attribute ram_style of r_memory : signal is "block";
    begin
        p_write : process(i_ctrl_clk)
        begin
            if rising_edge(i_ctrl_clk) then
                if (r_write_enable_ctrl = '1') and (r_write_endpoint_ctrl = '0') and
                   (r_write_bank_ctrl = '1') then
                    r_memory(to_integer(r_write_addr_ctrl)) <= r_write_data_ctrl;
                end if;
            end if;
        end process;
        p_read : process(i_audio_clk)
        begin
            if rising_edge(i_audio_clk) then
                if i_audio_reset_n = '0' then
                    r_a_bank1_data(v_voice) <= (others => '0');
                else
                    r_a_bank1_data(v_voice) <= r_memory(to_integer(unsigned(
                        i_read_addr_bus((v_voice+1)*g_lut_addr_bits-1 downto
                                    v_voice*g_lut_addr_bits))));
                end if;
            end if;
        end process;
    end generate;

    gen_b_bank0 : for v_voice in 0 to 7 generate
        signal r_memory : t_ram;
        attribute ram_style : string;
        attribute ram_style of r_memory : signal is "block";
    begin
        p_write : process(i_ctrl_clk)
        begin
            if rising_edge(i_ctrl_clk) then
                if (r_write_enable_ctrl = '1') and (r_write_endpoint_ctrl = '1') and
                   (r_write_bank_ctrl = '0') then
                    r_memory(to_integer(r_write_addr_ctrl)) <= r_write_data_ctrl;
                end if;
            end if;
        end process;
        p_read : process(i_audio_clk)
        begin
            if rising_edge(i_audio_clk) then
                if i_audio_reset_n = '0' then
                    r_b_bank0_data(v_voice) <= (others => '0');
                else
                    r_b_bank0_data(v_voice) <= r_memory(to_integer(unsigned(
                        i_read_addr_bus((v_voice+1)*g_lut_addr_bits-1 downto
                                    v_voice*g_lut_addr_bits))));
                end if;
            end if;
        end process;
    end generate;

    gen_b_bank1 : for v_voice in 0 to 7 generate
        signal r_memory : t_ram;
        attribute ram_style : string;
        attribute ram_style of r_memory : signal is "block";
    begin
        p_write : process(i_ctrl_clk)
        begin
            if rising_edge(i_ctrl_clk) then
                if (r_write_enable_ctrl = '1') and (r_write_endpoint_ctrl = '1') and
                   (r_write_bank_ctrl = '1') then
                    r_memory(to_integer(r_write_addr_ctrl)) <= r_write_data_ctrl;
                end if;
            end if;
        end process;
        p_read : process(i_audio_clk)
        begin
            if rising_edge(i_audio_clk) then
                if i_audio_reset_n = '0' then
                    r_b_bank1_data(v_voice) <= (others => '0');
                else
                    r_b_bank1_data(v_voice) <= r_memory(to_integer(unsigned(
                        i_read_addr_bus((v_voice+1)*g_lut_addr_bits-1 downto
                                    v_voice*g_lut_addr_bits))));
                end if;
            end if;
        end process;
    end generate;

    gen_outputs : for v_voice in 0 to 7 generate
        signal w_selected_a : signed(g_storage_width-1 downto 0);
        signal w_selected_b : signed(g_storage_width-1 downto 0);
        signal w_blended_sample : signed(g_storage_width-1 downto 0);
        signal w_expanded_sample : signed(g_data_width-1 downto 0);
    begin
        w_selected_a <= r_a_bank0_data(v_voice) when r_active_a_audio = '0'
                      else r_a_bank1_data(v_voice);
        w_selected_b <= r_b_bank0_data(v_voice) when r_active_b_audio = '0'
                      else r_b_bank1_data(v_voice);

        -- Interpolate one sample from A to B with a 16-bit coefficient.
        p_blend : process(w_selected_a, w_selected_b, r_morph_current_audio)
            variable v_delta       : signed(g_storage_width downto 0);
            variable v_coefficient : signed(16 downto 0);
            variable v_product     : signed(g_storage_width+17 downto 0);
            variable v_scaled_a    : signed(g_storage_width+17 downto 0);
            variable v_blend       : signed(g_storage_width+17 downto 0);
        begin
            if r_morph_current_audio = to_unsigned(0, 16) then
                w_blended_sample <= w_selected_a;
            elsif r_morph_current_audio = to_unsigned(65535, 16) then
                w_blended_sample <= w_selected_b;
            else
                v_delta := resize(w_selected_b, g_storage_width+1) -
                               resize(w_selected_a, g_storage_width+1);
                v_coefficient := signed('0' &
                    std_logic_vector(r_morph_current_audio));
                v_product := v_delta * v_coefficient;
                v_scaled_a := shift_left(
                    resize(w_selected_a, v_scaled_a'length), 16);
                v_blend := v_scaled_a + v_product;
                w_blended_sample <= resize(
                    shift_right(v_blend, 16), g_storage_width);
            end if;
        end process;

        w_expanded_sample <= shift_left(
            resize(w_blended_sample, g_data_width), g_data_width-g_storage_width);
        o_read_data_bus((v_voice+1)*g_data_width-1 downto v_voice*g_data_width) <=
            std_logic_vector(w_expanded_sample);
    end generate;

end architecture;
