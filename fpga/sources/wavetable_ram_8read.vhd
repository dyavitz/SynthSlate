library IEEE;
use IEEE.STD_LOGIC_1164.ALL;
use IEEE.NUMERIC_STD.ALL;

entity wavetable_ram_8read is
    generic (
        D_WIDTH       : integer := 24;
        LUT_ADDR_BITS : integer := 11
    );
    port (
        clk          : in  std_logic;
        reset_n      : in  std_logic;

        -- Future write interface from SPI.
        -- For now, these are unused because this test version wraps your sine ROM.
        --wr_en        : in  std_logic;
       -- wr_addr      : in  std_logic_vector(LUT_ADDR_BITS-1 downto 0);
      --  wr_data      : in  std_logic_vector(D_WIDTH-1 downto 0);

        -- 8 read addresses from oscillator_voice_bank
        rd_addr_bus  : in  std_logic_vector(8*LUT_ADDR_BITS-1 downto 0);

        -- 8 read samples back to oscillator_voice_bank
        rd_data_bus  : out std_logic_vector(8*D_WIDTH-1 downto 0)
    );
end entity;

architecture rtl of wavetable_ram_8read is

begin

    gen_luts : for i in 0 to 7 generate
    begin

        LUT_INST : entity work.saw_lut_2048
            generic map (
                DATA_WIDTH => D_WIDTH
            )
            port map (
                addr => rd_addr_bus((i+1)*LUT_ADDR_BITS-1 downto i*LUT_ADDR_BITS),
                data => rd_data_bus((i+1)*D_WIDTH-1 downto i*D_WIDTH)
            );

    end generate;

end architecture;