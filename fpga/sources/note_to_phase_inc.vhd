-- Converts a MIDI note number into a 24-bit oscillator phase increment.
--
-- The lookup table contains increments for a 48 kHz sample rate. Adding an
-- increment once per sample produces f = increment * 48000 / 2**24.
-- i_note(6 downto 0) selects one of 128 entries, and i_active='0' produces zero.
-- The lookup is combinational. The voice engine applies pitch bend to its result.

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity note_to_phase_inc_24 is
    port (
        i_note      : in  std_logic_vector(7 downto 0);
        i_active    : in  std_logic;
        o_phase_inc : out std_logic_vector(23 downto 0)
    );
end entity;

architecture rtl of note_to_phase_inc_24 is

    type t_phase_lut is array (0 to 127) of std_logic_vector(23 downto 0);

    constant C_MIDI_PHASE_LUT : t_phase_lut := (
          0 => x"000B2A",
          1 => x"000BD4",
          2 => x"000C88",
          3 => x"000D46",
          4 => x"000E10",
          5 => x"000EE7",
          6 => x"000FC9",
          7 => x"0010BA",
          8 => x"0011B8",
          9 => x"0012C6",
         10 => x"0013E4",
         11 => x"001513",
         12 => x"001653",
         13 => x"0017A7",
         14 => x"00190F",
         15 => x"001A8D",
         16 => x"001C21",
         17 => x"001DCD",
         18 => x"001F93",
         19 => x"002173",
         20 => x"002370",
         21 => x"00258C",
         22 => x"0027C8",
         23 => x"002A25",
         24 => x"002CA7",
         25 => x"002F4E",
         26 => x"00321E",
         27 => x"003519",
         28 => x"003842",
         29 => x"003B9A",
         30 => x"003F25",
         31 => x"0042E7",
         32 => x"0046E1",
         33 => x"004B18",
         34 => x"004F8F",
         35 => x"00544A",
         36 => x"00594D",
         37 => x"005E9D",
         38 => x"00643D",
         39 => x"006A33",
         40 => x"007083",
         41 => x"007734",
         42 => x"007E4B",
         43 => x"0085CD",
         44 => x"008DC2",
         45 => x"009630",
         46 => x"009F1E",
         47 => x"00A894",
         48 => x"00B29A",
         49 => x"00BD39",
         50 => x"00C87A",
         51 => x"00D465",
         52 => x"00E107",
         53 => x"00EE68",
         54 => x"00FC95",
         55 => x"010B9A",
         56 => x"011B84",
         57 => x"012C60",
         58 => x"013E3C",
         59 => x"015128",
         60 => x"016535",
         61 => x"017A72",
         62 => x"0190F3",
         63 => x"01A8CB",
         64 => x"01C20D",
         65 => x"01DCD0",
         66 => x"01F92A",
         67 => x"021734",
         68 => x"023708",
         69 => x"0258BF",
         70 => x"027C78",
         71 => x"02A251",
         72 => x"02CA6A",
         73 => x"02F4E5",
         74 => x"0321E7",
         75 => x"035196",
         76 => x"03841A",
         77 => x"03B9A0",
         78 => x"03F255",
         79 => x"042E69",
         80 => x"046E0F",
         81 => x"04B17E",
         82 => x"04F8F0",
         83 => x"0544A1",
         84 => x"0594D3",
         85 => x"05E9C9",
         86 => x"0643CD",
         87 => x"06A32B",
         88 => x"070835",
         89 => x"077340",
         90 => x"07E4AA",
         91 => x"085CD1",
         92 => x"08DC1E",
         93 => x"0962FD",
         94 => x"09F1E0",
         95 => x"0A8943",
         96 => x"0B29A6",
         97 => x"0BD393",
         98 => x"0C879A",
         99 => x"0D4656",
        100 => x"0E1069",
        101 => x"0EE681",
        102 => x"0FC953",
        103 => x"10B9A3",
        104 => x"11B83C",
        105 => x"12C5F9",
        106 => x"13E3C0",
        107 => x"151286",
        108 => x"16534C",
        109 => x"17A726",
        110 => x"190F34",
        111 => x"1A8CAC",
        112 => x"1C20D3",
        113 => x"1DCD02",
        114 => x"1F92A7",
        115 => x"217345",
        116 => x"237078",
        117 => x"258BF2",
        118 => x"27C781",
        119 => x"2A250C",
        120 => x"2CA698",
        121 => x"2F4E4B",
        122 => x"321E69",
        123 => x"351958",
        124 => x"3841A6",
        125 => x"3B9A04",
        126 => x"3F254E",
        127 => x"42E68B"
    );

begin

    p_lookup : process(i_note, i_active)
    begin
        if i_active = '0' then
            o_phase_inc <= (others => '0');
        else
            o_phase_inc <= C_MIDI_PHASE_LUT(to_integer(unsigned(i_note(6 downto 0))));
        end if;
    end process;

end architecture;
