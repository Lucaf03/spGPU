library IEEE;
use IEEE.STD_LOGIC_1164.ALL;
use IEEE.NUMERIC_STD.ALL;


entity line_acc is
generic(
    N_pixel : integer := 9
);
Port (
    clk, rst, start : in std_logic;
    x1, x2, y1, y2  : in std_logic_vector(N_pixel-1 downto 0);
    tile_y_min      : in std_logic_vector(N_pixel-1 downto 0) := (others => '0');
    tile_y_max      : in std_logic_vector(N_pixel-1 downto 0) := std_logic_vector(to_unsigned(239, N_pixel));
    color           : in std_logic_vector(14 downto 0);
    z_in            : in std_logic;
    z_out           : out std_logic;
    pixel_x, pixel_y : out std_logic_vector(N_pixel-1 downto 0);
    pixel_color     : out std_logic_vector(14 downto 0);
    finish, pixel_valid : out std_logic
);
end line_acc;

architecture Behavioral of line_acc is
    type state_type is (IDLE, DRAW, DONE);
    signal state : state_type := IDLE;
    signal x_temp, y_temp : std_logic_vector(N_pixel downto 0) := (others => '0');
    signal y_going_down   : std_logic := '0';
    signal y_going_up     : std_logic := '0';
begin
    z_out       <= z_in;
    pixel_color <= color;

    process(clk, rst)
        variable dx, dy, sx, sy, e2 : integer;
        variable err                : integer;
        variable y_cur_u            : unsigned(N_pixel-1 downto 0);
        variable ty_min_u, ty_max_u : unsigned(N_pixel-1 downto 0);
    begin
        if rst = '1' then
            state        <= IDLE;
            x_temp       <= (others => '0');
            y_temp       <= (others => '0');
            pixel_x      <= (others => '0');
            pixel_y      <= (others => '0');
            finish       <= '0';
            pixel_valid  <= '0';
            y_going_down <= '0';
            y_going_up   <= '0';
            dx := 0; dy := 0; err := 0; sx := 0; sy := 0; e2 := 0;
        elsif rising_edge(clk) then
            case state is
                when IDLE =>
                    finish      <= '0';
                    pixel_valid <= '0';
                    x_temp      <= '0' & x1;
                    y_temp      <= '0' & y1;
                    if start = '1' then
                        ty_min_u := unsigned(tile_y_min);
                        ty_max_u := unsigned(tile_y_max);
                        dx := abs(to_integer(unsigned(x2)) - to_integer(unsigned(x1)));
                        dy := abs(to_integer(unsigned(y2)) - to_integer(unsigned(y1)));
                        
                        if unsigned(x1) < unsigned(x2) then 
                            sx := 1; 
                        else 
                            sx := -1; 
                        end if;

                        if unsigned(y1) < unsigned(y2) then
                            sy := 1;
                            y_going_down <= '1';
                            y_going_up   <= '0';
                        elsif unsigned(y1) > unsigned(y2) then
                            sy := -1;
                            y_going_down <= '0';
                            y_going_up   <= '1';
                        else
                            sy := 0;
                            y_going_down <= '0';
                            y_going_up   <= '0';
                        end if;

                        err := dx - dy;

                        if (unsigned(y1) = unsigned(y2)) and
                           (unsigned(y1) < ty_min_u or unsigned(y1) > ty_max_u) then
                            state <= DONE;
                        else
                            state <= DRAW;
                        end if;
                    end if;

                when DRAW =>
                    finish   <= '0';
                    y_cur_u  := unsigned(y_temp(N_pixel-1 downto 0));
                    ty_min_u := unsigned(tile_y_min);
                    ty_max_u := unsigned(tile_y_max);

                    if (y_going_down = '1' and y_cur_u > ty_max_u) or
                       (y_going_up   = '1' and y_cur_u < ty_min_u) then
                        pixel_valid <= '0';
                        state       <= DONE;
                    else
                        pixel_valid <= '1';
                        pixel_x     <= x_temp(N_pixel-1 downto 0);
                        pixel_y     <= y_temp(N_pixel-1 downto 0);
                        if unsigned(x_temp(N_pixel-1 downto 0)) /= unsigned(x2) or
                           unsigned(y_temp(N_pixel-1 downto 0)) /= unsigned(y2) then
                            e2 := 2 * err;
                            if (e2 > (-dy)) then
                                err    := err - dy;
                                x_temp <= std_logic_vector(signed(x_temp) + sx);
                            end if;
                            if (e2 < dx) then
                                err    := err + dx;
                                y_temp <= std_logic_vector(signed(y_temp) + sy);
                            end if;
                            state <= DRAW;
                        else
                            state <= DONE;
                        end if;
                    end if;

                when DONE =>
                    finish      <= '1';
                    pixel_valid <= '0';
                    state       <= IDLE;

                when others =>
                    finish      <= '0';
                    pixel_valid <= '0';
                    state       <= IDLE;
            end case;
        end if;
    end process;

end Behavioral;
