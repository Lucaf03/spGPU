library ieee;
use ieee.STD_LOGIC_1164.all;
use ieee.NUMERIC_STD.all;
use work.spPKG.all;

entity spgpu is
generic(
    -- CORE GENERICS
    INSTR_LENGTH    : integer := 64; -- #Instruction bits
    N_opcode        : integer := 8;  -- #Opcode bits
    N_color         : integer := 15; -- #RGB555 bits
    N_pixel         : integer := 9;  -- #Pixel coordinate bits
    N_z             : integer := 4;  -- #Z coordinate bits
    N_Accelerators  : integer := 6;  -- #Accelerators
    CLK_CNT         : integer := 27;
    SWAP_CNT        : integer := 10;
    TC_VALUE        : integer := 99999999;
    -- FRAMEBUFFER GENERICS
    VIDEO_X_G       : integer := 320;
    VIDEO_Y_G       : integer := 240;
    VIDEO_pixel     : integer := 9;
    -- VGA GENERICS
    H_COORDINATE    : integer := 640;
    V_COORDINATE    : integer := 480;
    N_vga_pixel     : integer := 10;
    HF_PORCH        : integer := 16;
    HB_PORCH        : integer := 48;
    VF_PORCH        : integer := 10;
    VB_PORCH        : integer := 33;
    HSYNC           : integer := 96;
    VSYNC           : integer := 2
);
port(
    clk, rst                : in std_logic;
    pixelclock, serialclock : in std_logic;
    instr_valid             : in std_logic;
    instr_word              : in std_logic_vector(INSTR_LENGTH-1 downto 0);
    core_halt               : in std_logic := '0';
    vsync_en                : in std_logic;
    instr_req               : out std_logic;
    int_pin                 : out std_logic;
    vsync_pin               : out std_logic;
    vsync_led               : out std_logic;
    fps                     : out std_logic_vector(9 downto 0);
    clk_n, clk_p            : out std_logic;
    data_n, data_p          : out std_logic_vector(2 downto 0)
);
end entity;

architecture structural of spgpu is

    component spANALYZER is
    generic(
        CLK_CNT  : integer := 27;
        SWAP_CNT : integer := 10;
        TC_VALUE : integer := 99999999
    );
    port (
        clk, rst : in std_logic;
        swapped  : in std_logic;
        int_pin  : out std_logic;
        fps      : out std_logic_vector(SWAP_CNT-1 downto 0)
    );
    end component spANALYZER;

    component frame_buffer is
    generic(
        VIDEO_X     : integer := 320;
        VIDEO_Y     : integer := 240;
        VIDEO_PIXEL : integer := 9;
        N_Z         : integer := 4
    );
    Port (
        clock_w      : in std_logic;
        clock_r      : in std_logic;
        rst          : in std_logic;
        fb_swap      : in std_logic;
        enb          : in std_logic;
        v_sync       : in std_logic;
        vsync_en     : in std_logic;
        swapped      : out std_logic;
        x_w, y_w     : in std_logic_vector(VIDEO_PIXEL-1 downto 0);
        x_r, y_r     : in std_logic_vector(VIDEO_PIXEL-1 downto 0);
        data_w       : in std_logic_vector(14 downto 0);
        z_w          : in std_logic_vector(N_Z-1 downto 0);
        data_r       : out std_logic_vector(14 downto 0)
    );
    end component;

    component spCORE is
    generic (
        INSTR_LENGTH   : integer := 64;
        N_opcode       : integer := 8;
        N_color        : integer := 15;
        N_pixel        : integer := 9;
        N_z            : integer := 4;
        N_Accelerators : integer := 6
    );
    Port(
        clk, rst        : in std_logic;
        instr_valid     : in std_logic;
        instr_word      : in std_logic_vector(INSTR_LENGTH-1 downto 0);
        core_halt       : in std_logic;
        swapped         : in std_logic;
        instr_req       : out std_logic;
        fb_swap         : out std_logic;
        pixel_valid_o   : out std_logic;
        pixel_x_o       : out std_logic_vector(N_pixel-1 downto 0);
        pixel_y_o       : out std_logic_vector(N_pixel-1 downto 0);
        pixel_color_o   : out std_logic_vector(N_color-1 downto 0);
        pixel_z_o       : out std_logic_vector(N_z-1 downto 0)
    );
    end component;

    component vga_struct is
    generic(
        H_COORDINATE : integer := 640;
        V_COORDINATE : integer := 480;
        N_pixel      : integer := 10;
        VIDEO_pixel  : integer := 9;
        HF_PORCH     : integer := 16;
        HB_PORCH     : integer := 48;
        VF_PORCH     : integer := 10;
        VB_PORCH     : integer := 33;
        HSYNC        : integer := 96;
        VSYNC        : integer := 2
    );
    Port (
        rst            : in std_logic;
        pixelclock     : in std_logic;  -- slow pixel clock 1x
        serialclock    : in std_logic;  -- fast serial clock 5x
        video_data     : in std_logic_vector(14 downto 0);
        h_coord        : out std_logic_vector(VIDEO_pixel-1 downto 0);
        v_coord        : out std_logic_vector(VIDEO_pixel-1 downto 0);
        v_sync         : out std_logic;
        clk_n, clk_p   : out std_logic;
        data_n, data_p : out std_logic_vector(2 downto 0)
    );
    end component;


    signal pixel_x_sig     : std_logic_vector(N_pixel-1 downto 0);
    signal pixel_y_sig     : std_logic_vector(N_pixel-1 downto 0);
    signal pixel_color_sig : std_logic_vector(N_color-1 downto 0);
    signal pixel_z_sig     : std_logic_vector(N_z-1 downto 0);
    signal pixel_valid_sig : std_logic;

    signal fb_swap_sig     : std_logic;
    signal swapped_sig     : std_logic;

    signal x_r, y_r        : std_logic_vector(N_pixel-1 downto 0);
    signal data_r_int      : std_logic_vector(N_color-1 downto 0);
    signal v_sync_int      : std_logic;

    signal vsync_meta      : std_logic := '1';
    signal vsync_sync      : std_logic := '1';
    signal vsync_sync_d    : std_logic := '1';
    signal vsync_pulse     : std_logic := '0';

    signal vsync_en_meta   : std_logic := '1';
    signal vsync_en_sync   : std_logic := '1';


begin


    CORE_INST : spCORE
    generic map (
        INSTR_LENGTH   => INSTR_LENGTH,
        N_opcode       => N_opcode,
        N_color        => N_color,
        N_pixel        => N_pixel,
        N_z            => N_z,
        N_Accelerators => N_Accelerators
    )
    port map (
        clk           => clk,
        rst           => rst,
        instr_valid   => instr_valid,
        instr_word    => instr_word,
        core_halt     => core_halt,
        swapped       => swapped_sig,
        instr_req     => instr_req,
        fb_swap       => fb_swap_sig,
        pixel_valid_o => pixel_valid_sig,
        pixel_x_o     => pixel_x_sig,
        pixel_y_o     => pixel_y_sig,
        pixel_color_o => pixel_color_sig,
        pixel_z_o     => pixel_z_sig
    );

    FB_INST : frame_buffer
    generic map (
        VIDEO_X     => VIDEO_X_G,
        VIDEO_Y     => VIDEO_Y_G,
        VIDEO_PIXEL => N_pixel,
        N_Z         => N_z
    )
    port map (
        clock_w  => clk,
        clock_r  => pixelclock,
        rst      => rst,
        fb_swap  => fb_swap_sig,
        enb      => pixel_valid_sig,
        v_sync   => v_sync_int,
        vsync_en => vsync_en_sync,
        swapped  => swapped_sig,
        x_w      => pixel_x_sig,
        y_w      => pixel_y_sig,
        x_r      => x_r,
        y_r      => y_r,
        data_w   => pixel_color_sig,
        z_w      => pixel_z_sig,
        data_r   => data_r_int
    );


    ANALYZER : spANALYZER
    generic map(
        CLK_CNT  => CLK_CNT,
        SWAP_CNT => SWAP_CNT,
        TC_VALUE => TC_VALUE
    )
    port map(
        clk     => clk,
        rst     => rst,
        swapped => swapped_sig,
        int_pin => int_pin,
        fps     => fps
    );

    VGA_INST : vga_struct
    generic map(
        H_COORDINATE => H_COORDINATE,
        V_COORDINATE => V_COORDINATE,
        N_pixel      => N_vga_pixel,
        VIDEO_pixel  => VIDEO_pixel,
        HF_PORCH     => HF_PORCH,
        HB_PORCH     => HB_PORCH,
        VF_PORCH     => VF_PORCH,
        VB_PORCH     => VB_PORCH,
        HSYNC        => HSYNC,
        VSYNC        => VSYNC
    )
    port map(
        rst         => rst,
        pixelclock  => pixelclock,
        serialclock => serialclock,
        video_data  => data_r_int,
        h_coord     => x_r,
        v_coord     => y_r,
        v_sync      => v_sync_int,
        clk_n       => clk_n,
        clk_p       => clk_p,
        data_n      => data_n,
        data_p      => data_p
    );

    process(clk, rst)
    begin
        if rst = '1' then
            vsync_meta    <= '1';
            vsync_sync    <= '1';
            vsync_sync_d  <= '1';
            vsync_pulse   <= '0';
            vsync_en_meta <= '1';
            vsync_en_sync <= '1';
        elsif rising_edge(clk) then
            vsync_meta    <= v_sync_int;
            vsync_sync    <= vsync_meta;
            vsync_sync_d  <= vsync_sync;
            vsync_en_meta <= vsync_en;
            vsync_en_sync <= vsync_en_meta;

            if vsync_sync_d = '1' and vsync_sync = '0' then
                vsync_pulse <= '1';
            else
                vsync_pulse <= '0';
            end if;
        end if;
    end process;

    vsync_pin <= vsync_pulse;
    vsync_led <= vsync_en_sync;

end structural;
