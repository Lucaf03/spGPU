library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use std.textio.all;

entity tb_spcore is
end entity;

architecture tb of tb_spcore is

    --------------------------------------------------------------------
    -- Component Under Test (CUT)
    --------------------------------------------------------------------
    component spCORE is
        generic (
            INSTR_LENGTH   : integer := 64;
            N_opcode       : integer := 8;
            N_color        : integer := 15;
            N_pixel        : integer := 9;
            N_z            : integer := 4;
            N_Accelerators : integer := 6;
            TILE_X         : integer := 320;
            TILE_Y         : integer := 24
        );
        port(
            clk, rst       : in  std_logic;
            instr_valid    : in  std_logic;
            instr_word     : in  std_logic_vector(INSTR_LENGTH-1 downto 0);
            core_halt      : in  std_logic;
            swapped        : in  std_logic;
            tile_index     : in  std_logic_vector(3 downto 0);
            instr_req      : out std_logic;
            fb_swap        : out std_logic;
            pixel_valid_o  : out std_logic;
            pixel_x_o      : out std_logic_vector(N_pixel-1 downto 0);
            pixel_y_o      : out std_logic_vector(N_pixel-1 downto 0);
            pixel_color_o  : out std_logic_vector(N_color-1 downto 0);
            bg_color_o     : out std_logic_vector(N_color-1 downto 0);
            pixel_z_o      : out std_logic_vector(N_z-1 downto 0)
        );
    end component;

    --------------------------------------------------------------------
    -- Signals
    --------------------------------------------------------------------
    signal clk           : std_logic := '0';
    signal rst           : std_logic := '1';
    signal instr_valid   : std_logic := '0';
    signal instr_word    : std_logic_vector(63 downto 0) := (others => '0');
    signal core_halt     : std_logic := '0';
    signal swapped       : std_logic := '0';
    signal tile_index    : std_logic_vector(3 downto 0) := (others => '0');
    signal instr_req     : std_logic;
    signal fb_swap       : std_logic;
    signal pixel_valid_o : std_logic;
    signal pixel_x_o     : std_logic_vector(8 downto 0);
    signal pixel_y_o     : std_logic_vector(8 downto 0);
    signal pixel_color_o : std_logic_vector(14 downto 0);
    signal bg_color_o    : std_logic_vector(14 downto 0);
    signal pixel_z_o     : std_logic_vector(3 downto 0);
    signal finish_debug  : std_logic := '0';
    constant CLK_PERIOD  : time := 10 ns;

    --------------------------------------------------------------------
    -- Funzione: string (es: "0101...") → std_logic_vector
    --------------------------------------------------------------------
    function str_to_slv(s: in string) return std_logic_vector is
        variable result : std_logic_vector(s'length-1 downto 0);
    begin
        for i in s'range loop
            if s(i) = '1' then
                result(s'length-1 - (i - s'low)) := '1';
            else
                result(s'length-1 - (i - s'low)) := '0';
            end if;
        end loop;
        return result;
    end function;

begin

    --------------------------------------------------------------------
    -- Clock
    --------------------------------------------------------------------
    clk_process : process
    begin
        clk <= '0';
        wait for CLK_PERIOD/2;
        clk <= '1';
        wait for CLK_PERIOD/2;
    end process;

    --------------------------------------------------------------------
    -- Reset
    --------------------------------------------------------------------
    rst_process : process
    begin
        rst <= '1';
        wait for 50 ns;
        rst <= '0';
        wait;
    end process;

    --------------------------------------------------------------------
    -- Instantiate DUT
    --------------------------------------------------------------------
    dut: spCORE
        port map (
            clk           => clk,
            rst           => rst,
            instr_valid   => instr_valid,
            instr_word    => instr_word,
            core_halt     => core_halt,
            swapped       => swapped,
            tile_index    => tile_index,
            instr_req     => instr_req,
            fb_swap       => fb_swap,
            pixel_valid_o => pixel_valid_o,
            pixel_x_o     => pixel_x_o,
            pixel_y_o     => pixel_y_o,
            pixel_color_o => pixel_color_o,
            bg_color_o    => bg_color_o,
            pixel_z_o     => pixel_z_o
        );

    --------------------------------------------------------------------
    -- Stimulus (lettura file + scrittura output)
    --------------------------------------------------------------------
    stimulus : process
    file instr_file : text open read_mode  is "instr_input.txt";
    file out_file   : text open write_mode is "output_pixels.txt";
    variable line_in  : line;
    variable line_out : line;
    variable instr_str : string(1 to 64);
begin
    -- Attendi fine reset
    wait until rst = '0';

    instr_valid <= '0';

    -- Loop principale finché ci sono istruzioni nel file
    while not endfile(instr_file) loop
        report "instr_req = " & std_logic'image(instr_req);

        ------------------------------------------------------------
        -- Aspetta che la GPU richieda un'istruzione
        ------------------------------------------------------------
        wait until rising_edge(clk) and instr_req = '1';

        -- Legge istruzione dal file
        readline(instr_file, line_in);
        read(line_in, instr_str);

        -- Metti l’istruzione sul bus
        instr_word <= str_to_slv(instr_str);

        ------------------------------------------------------------
        -- Alza instr_valid per 1 solo ciclo di clock
        ------------------------------------------------------------
        instr_valid <= '1';
        wait until rising_edge(clk);
        instr_valid <= '0';
        -- A questo punto la GPU eseguirà e poi alzerà di nuovo instr_req

    end loop;

    ------------------------------------------------------------
    -- Fine delle istruzioni: segnalo eventualmente halt
    ------------------------------------------------------------
    core_halt <= '1';

    wait;
end process;

output_process : process
    file out_file   : text open write_mode is "output_pixels.txt";
    variable line_out : line;
begin
    -- Attendi fine reset
    wait until rst = '0';

    -- Finché la GPU non segnala fine...
    while finish_debug = '0' loop
        wait until rising_edge(clk);

        -- Scrivi SOLO quando pixel_valid = '1'
        if pixel_valid_o = '1' then
            write(line_out, to_integer(unsigned(pixel_x_o)));
            write(line_out, ' ');
            write(line_out, to_integer(unsigned(pixel_y_o)));
            write(line_out, ' ');
            write(line_out, to_integer(unsigned(pixel_color_o)));
            writeline(out_file, line_out);
        end if;
    end loop;

    -- La GPU ha finito: segnala halt
    core_halt <= '1';

    wait; -- fine
end process;


end architecture;
