library IEEE;
use IEEE.STD_LOGIC_1164.ALL;
use IEEE.NUMERIC_STD.ALL;


entity F_CIRCLE_ACC is
generic(
    N_pixel : integer := 9
);
Port (
    clk, rst, start : in std_logic;
    xc, yc, r       : in std_logic_vector(N_pixel-1 downto 0);
    tile_y_min      : in std_logic_vector(N_pixel-1 downto 0) := (others => '0');
    tile_y_max      : in std_logic_vector(N_pixel-1 downto 0) := std_logic_vector(to_unsigned(239, N_pixel));
    color           : in std_logic_vector(14 downto 0);
    pixel_x, pixel_y : out std_logic_vector(N_pixel-1 downto 0);
    pixel_color     : out std_logic_vector(14 downto 0);
    pixel_valid     : out std_logic;
    finish          : out std_logic
);
end entity F_CIRCLE_ACC;

architecture Behavioral of F_CIRCLE_ACC is
    type state_type is (IDLE, SETCHECK, SPAN_P1, SPAN_M1, SPAN_P2, SPAN_M2, COMPUTE);
    signal state : state_type := IDLE;

    signal d : integer := 0;
    signal x, y : unsigned(N_pixel-1 downto 0) := (others => '0');

    signal i_cur, i_start, i_end : unsigned(N_pixel-1 downto 0) := (others => '0');
    signal j_cur, j_start, j_end : unsigned(N_pixel-1 downto 0) := (others => '0');

    signal y_p1, y_m1, y_p2, y_m2 : unsigned(N_pixel-1 downto 0) := (others => '0');
    signal en_p1, en_m1, en_p2, en_m2 : std_logic := '0';

begin

    pixel_color <= color;

    f_circle_draw : process(clk, rst)
        variable xc_u, yc_u, r_u : unsigned(N_pixel-1 downto 0);
        variable ty_min_s, ty_max_s : signed(N_pixel downto 0);
        variable yc_s, x_s, y_s : signed(N_pixel downto 0);
        variable yp1_s, ym1_s, yp2_s, ym2_s : signed(N_pixel downto 0);
        variable v_en_p1, v_en_m1, v_en_p2, v_en_m2 : std_logic;
        variable v_is, v_ie, v_js, v_je : unsigned(N_pixel-1 downto 0);
        variable x_sum_i, x_sum_j : unsigned(N_pixel downto 0);
    begin
        if rst = '1' then
            state       <= IDLE;
            finish      <= '0';
            pixel_valid <= '0';
            pixel_x     <= (others => '0');
            pixel_y     <= (others => '0');
            x           <= (others => '0');
            y           <= (others => '0');
            d           <= 0;
            i_cur       <= (others => '0');
            i_start     <= (others => '0');
            i_end       <= (others => '0');
            j_cur       <= (others => '0');
            j_start     <= (others => '0');
            j_end       <= (others => '0');
            y_p1        <= (others => '0');
            y_m1        <= (others => '0');
            y_p2        <= (others => '0');
            y_m2        <= (others => '0');
            en_p1       <= '0';
            en_m1       <= '0';
            en_p2       <= '0';
            en_m2       <= '0';
        elsif rising_edge(clk) then
            pixel_valid <= '0';
            finish      <= '0';

            case state is
                when IDLE =>
                    if start = '1' then
                        x     <= (others => '0');
                        y     <= unsigned(r);
                        d     <= 3 - (2 * to_integer(unsigned(r)));
                        state <= SETCHECK;
                    end if;

                when SETCHECK =>
                    if y < x then
                        finish <= '1';
                        state  <= IDLE;
                    else
                        xc_u     := unsigned(xc);
                        yc_u     := unsigned(yc);
                        ty_min_s := signed('0' & tile_y_min);
                        ty_max_s := signed('0' & tile_y_max);
                        yc_s     := signed('0' & std_logic_vector(yc_u));
                        x_s      := signed('0' & std_logic_vector(x));
                        y_s      := signed('0' & std_logic_vector(y));

                        if xc_u >= x then v_is := xc_u - x; else v_is := (others => '0'); end if;
                        x_sum_i := ('0' & xc_u) + ('0' & x);
                        if x_sum_i > to_unsigned(319, N_pixel+1) then
                            v_ie := to_unsigned(319, N_pixel);
                        else
                            v_ie := x_sum_i(N_pixel-1 downto 0);
                        end if;

                        if xc_u >= y then v_js := xc_u - y; else v_js := (others => '0'); end if;
                        x_sum_j := ('0' & xc_u) + ('0' & y);
                        if x_sum_j > to_unsigned(319, N_pixel+1) then
                            v_je := to_unsigned(319, N_pixel);
                        else
                            v_je := x_sum_j(N_pixel-1 downto 0);
                        end if;

                        i_start <= v_is; i_end <= v_ie; i_cur <= v_is;
                        j_start <= v_js; j_end <= v_je; j_cur <= v_js;

                        yp1_s := yc_s + y_s;
                        ym1_s := yc_s - y_s;
                        yp2_s := yc_s + x_s;
                        ym2_s := yc_s - x_s;

                        if yp1_s >= ty_min_s and yp1_s <= ty_max_s then v_en_p1 := '1'; else v_en_p1 := '0'; end if;
                        if ym1_s >= ty_min_s and ym1_s <= ty_max_s and (y /= 0) then v_en_m1 := '1'; else v_en_m1 := '0'; end if;
                        if yp2_s >= ty_min_s and yp2_s <= ty_max_s and (x /= y) then v_en_p2 := '1'; else v_en_p2 := '0'; end if;
                        if ym2_s >= ty_min_s and ym2_s <= ty_max_s and (x /= 0) and (x /= y) then v_en_m2 := '1'; else v_en_m2 := '0'; end if;

                        y_p1  <= unsigned(yp1_s(N_pixel-1 downto 0));
                        y_m1  <= unsigned(ym1_s(N_pixel-1 downto 0));
                        y_p2  <= unsigned(yp2_s(N_pixel-1 downto 0));
                        y_m2  <= unsigned(ym2_s(N_pixel-1 downto 0));
                        en_p1 <= v_en_p1;
                        en_m1 <= v_en_m1;
                        en_p2 <= v_en_p2;
                        en_m2 <= v_en_m2;

                        if v_en_p1 = '1' then
                            state <= SPAN_P1;
                        elsif v_en_m1 = '1' then
                            state <= SPAN_M1;
                        elsif v_en_p2 = '1' then
                            state <= SPAN_P2;
                        elsif v_en_m2 = '1' then
                            state <= SPAN_M2;
                        else
                            state <= COMPUTE;
                        end if;
                    end if;

                when SPAN_P1 =>
                    pixel_x     <= std_logic_vector(i_cur);
                    pixel_y     <= std_logic_vector(y_p1);
                    pixel_valid <= '1';
                    if i_cur >= i_end then
                        i_cur <= i_start;
                        if en_m1 = '1' then
                            state <= SPAN_M1;
                        elsif en_p2 = '1' then
                            state <= SPAN_P2;
                        elsif en_m2 = '1' then
                            state <= SPAN_M2;
                        else
                            state <= COMPUTE;
                        end if;
                    else
                        i_cur <= i_cur + 1;
                    end if;

                when SPAN_M1 =>
                    pixel_x     <= std_logic_vector(i_cur);
                    pixel_y     <= std_logic_vector(y_m1);
                    pixel_valid <= '1';
                    if i_cur >= i_end then
                        if en_p2 = '1' then
                            state <= SPAN_P2;
                        elsif en_m2 = '1' then
                            state <= SPAN_M2;
                        else
                            state <= COMPUTE;
                        end if;
                    else
                        i_cur <= i_cur + 1;
                    end if;

                when SPAN_P2 =>
                    pixel_x     <= std_logic_vector(j_cur);
                    pixel_y     <= std_logic_vector(y_p2);
                    pixel_valid <= '1';
                    if j_cur >= j_end then
                        j_cur <= j_start;
                        if en_m2 = '1' then
                            state <= SPAN_M2;
                        else
                            state <= COMPUTE;
                        end if;
                    else
                        j_cur <= j_cur + 1;
                    end if;

                when SPAN_M2 =>
                    pixel_x     <= std_logic_vector(j_cur);
                    pixel_y     <= std_logic_vector(y_m2);
                    pixel_valid <= '1';
                    if j_cur >= j_end then
                        state <= COMPUTE;
                    else
                        j_cur <= j_cur + 1;
                    end if;

                when COMPUTE =>
                    if d > 0 then
                        d <= d + (4 * (to_integer(x) - to_integer(y))) + 14;
                        x <= x + 1;
                        y <= y - 1;
                    else
                        d <= d + (4 * to_integer(x)) + 6;
                        x <= x + 1;
                    end if;
                    state <= SETCHECK;

                when others =>
                    state <= IDLE;
            end case;
        end if;
    end process f_circle_draw;

end architecture Behavioral;
