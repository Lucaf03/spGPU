library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;


package spPKG is

    -- ============================================== CORE GENERICS ============
    constant INSTR_LENGTH   : integer := 64;
    constant N_opcode       : integer := 8;
    constant N_color        : integer := 15;
    constant N_pixel        : integer := 9;
    constant N_z            : integer := 4;
    constant N_Accelerators : integer := 6;
    -- =========================================================================

    -- =============================================== SP-ANALYZER GENERICS ====
    constant CLK_CNT        : integer := 27;
    constant SWAP_CNT       : integer := 10;
    constant TC_VALUE       : integer := 99999999; -- 10^8 - 1 @ 100 MHz
    -- =========================================================================

    -- =============================================== FRAMEBUFFER GENERICS ====
    constant VIDEO_X        : integer := 320;
    constant VIDEO_Y        : integer := 240;
    constant VIDEO_PIXEL    : integer := 9;
    -- =========================================================================

    -- ===================================================== VGA GENERICS ======
    constant H_COORDINATE   : integer := 640;
    constant V_COORDINATE   : integer := 480;
    constant N_coordinates  : integer := 10;
    constant HF_PORCH       : integer := 16;
    constant HB_PORCH       : integer := 48;
    constant VF_PORCH       : integer := 10;
    constant VB_PORCH       : integer := 33;
    constant HSYNC          : integer := 96;
    constant VSYNC          : integer := 2;
    -- =========================================================================

    type instr_isa   is (DRAWPIXEL, DRAWLINE, DRAWTRIANGLE, DRAWTRIANGLE_F, NOP, DRAWCIRCLE, DRAWCIRCLE_F, SETCOLOR, SWAP_BUFFERS);
    type fsm_state   is (normal, drawing, halt);
    type pixel_array is array(0 to N_Accelerators-1) of std_logic_vector(N_pixel-1 downto 0);
    type color_array is array(0 to N_Accelerators-1) of std_logic_vector(N_color-1 downto 0);
    type valid_array is array(0 to N_Accelerators-1) of std_logic;

end package;
