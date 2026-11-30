library IEEE;
use IEEE.STD_LOGIC_1164.ALL;
use IEEE.NUMERIC_STD.ALL;

entity edge_fill_top_v2 is
    generic(
        N_pixel : integer := 9
    );
    Port (
        x1, y1, x2, y2, x3, y3 : in std_logic_vector(N_pixel-1 downto 0);
        tile_y_min             : in std_logic_vector(N_pixel-1 downto 0) := (others => '0');
        tile_y_max             : in std_logic_vector(N_pixel-1 downto 0) := std_logic_vector(to_unsigned(239, N_pixel));
        clk, rst, start        : in std_logic;
        finish                 : out std_logic;
        color                  : in std_logic_vector(14 downto 0);
        pixel_color            : out std_logic_vector(14 downto 0);
        pixel_valid            : out std_logic;
        pixel_x, pixel_y       : out std_logic_vector(N_pixel-1 downto 0)
    );
end edge_fill_top_v2;

architecture Behavioral of edge_fill_top_v2 is
    constant W_BITS : integer := N_pixel + N_pixel + 2; -- 20 bits for N_pixel=9

    type fsm_t is (S_IDLE, S_MINMAX, S_CLAMP, S_SETUP_AREA, S_SETUP_W0, S_SETUP_W1, S_SETUP_W2, S_SCAN);
    signal state : fsm_t := S_IDLE;

    signal enb_comp : std_logic := '0';
    signal minx, maxx, miny, maxy : std_logic_vector(N_pixel-1 downto 0);

    signal ef_start : std_logic := '0';
    signal ef_done  : std_logic;
    signal ef_x1, ef_y1, ef_x2, ef_y2, ef_px, ef_py : std_logic_vector(N_pixel-1 downto 0) := (others => '0');
    signal ef_area  : std_logic_vector(W_BITS-1 downto 0);

    signal x, y : std_logic_vector(N_pixel-1 downto 0) := (others => '0');
    signal x_min_reg, x_max_reg, y_start_reg, y_max_reg : std_logic_vector(N_pixel-1 downto 0) := (others => '0');

    signal area_neg, area_pos : std_logic := '0';

    signal w0_cur, w1_cur, w2_cur : signed(W_BITS-1 downto 0) := (others => '0');
    signal w0_row, w1_row, w2_row : signed(W_BITS-1 downto 0) := (others => '0');
    signal dx_w0, dx_w1, dx_w2    : signed(N_pixel downto 0)  := (others => '0');
    signal dy_w0, dy_w1, dy_w2    : signed(N_pixel downto 0)  := (others => '0');

    component edge_fill_v2 is
        generic(
            N_pixel : integer
        );
        port(
            x1, y1, x2, y2, px, py : in std_logic_vector(N_pixel-1 downto 0);
            clk, rst, start        : in std_logic;
            done                   : out std_logic;
            area                   : out std_logic_vector((N_pixel+N_pixel+1) downto 0)
        );
    end component;

    component minmax is
        generic(
            N_pixel : integer
        );
        Port (
            enable                 : in std_logic;
            x1, x2, x3, y1, y2, y3 : in std_logic_vector(N_pixel-1 downto 0);
            minx, miny, maxx, maxy : out std_logic_vector(N_pixel-1 downto 0)
        );
    end component;

begin

    MINMAX_MAP : minmax
    generic map(
        N_pixel => N_pixel
    )
    port map(
        enable => enb_comp,
        x1 => x1, x2 => x2, x3 => x3,
        y1 => y1, y2 => y2, y3 => y3,
        minx => minx, maxx => maxx, miny => miny, maxy => maxy
    );

    -- Single shared edge_fill_v2 multiplier engine (replaces 4 parallel units)
    EDGE_SHARED : edge_fill_v2
    generic map(
        N_pixel => N_pixel
    )
    port map(
        clk   => clk,
        rst   => rst,
        start => ef_start,
        done  => ef_done,
        x1    => ef_x1,
        y1    => ef_y1,
        x2    => ef_x2,
        y2    => ef_y2,
        px    => ef_px,
        py    => ef_py,
        area  => ef_area
    );

    fsm_proc : process(clk, rst)
        variable y_s, y_e       : unsigned(N_pixel-1 downto 0);
        variable inside_tri     : std_logic;
        variable w0_row_next    : signed(W_BITS-1 downto 0);
        variable w1_row_next    : signed(W_BITS-1 downto 0);
        variable w2_row_next    : signed(W_BITS-1 downto 0);
    begin
        if rst = '1' then
            state       <= S_IDLE;
            enb_comp    <= '0';
            ef_start    <= '0';
            ef_x1       <= (others => '0');
            ef_y1       <= (others => '0');
            ef_x2       <= (others => '0');
            ef_y2       <= (others => '0');
            ef_px       <= (others => '0');
            ef_py       <= (others => '0');
            finish      <= '0';
            x           <= (others => '0');
            y           <= (others => '0');
            x_min_reg   <= (others => '0');
            x_max_reg   <= (others => '0');
            y_start_reg <= (others => '0');
            y_max_reg   <= (others => '0');
            area_neg    <= '0';
            area_pos    <= '0';
            w0_cur      <= (others => '0');
            w1_cur      <= (others => '0');
            w2_cur      <= (others => '0');
            w0_row      <= (others => '0');
            w1_row      <= (others => '0');
            w2_row      <= (others => '0');
            dx_w0       <= (others => '0');
            dx_w1       <= (others => '0');
            dx_w2       <= (others => '0');
            dy_w0       <= (others => '0');
            dy_w1       <= (others => '0');
            dy_w2       <= (others => '0');
            pixel_x     <= (others => '0');
            pixel_y     <= (others => '0');
            pixel_color <= (others => '0');
            pixel_valid <= '0';
        elsif rising_edge(clk) then
            ef_start    <= '0';
            finish      <= '0';
            pixel_valid <= '0';

            case state is
                when S_IDLE =>
                    enb_comp <= '0';
                    if start = '1' then
                        enb_comp <= '1';
                        state    <= S_MINMAX;
                    end if;

                when S_MINMAX =>
                    enb_comp    <= '0';
                    x_min_reg   <= minx;
                    x_max_reg   <= maxx;
                    y_start_reg <= miny;
                    y_max_reg   <= maxy;

                    dx_w0 <= signed('0' & y3) - signed('0' & y2);
                    dx_w1 <= signed('0' & y1) - signed('0' & y3);
                    dx_w2 <= signed('0' & y2) - signed('0' & y1);
                    dy_w0 <= signed('0' & x2) - signed('0' & x3);
                    dy_w1 <= signed('0' & x3) - signed('0' & x1);
                    dy_w2 <= signed('0' & x1) - signed('0' & x2);
                    state <= S_CLAMP;

                when S_CLAMP =>

                    if unsigned(y_start_reg) > unsigned(tile_y_max) or
                       unsigned(y_max_reg) < unsigned(tile_y_min) then
                        finish <= '1';
                        state  <= S_IDLE;
                    else
                        if unsigned(y_start_reg) > unsigned(tile_y_min) then
                            y_s := unsigned(y_start_reg);
                        else
                            y_s := unsigned(tile_y_min);
                        end if;

                        if unsigned(y_max_reg) < unsigned(tile_y_max) then
                            y_e := unsigned(y_max_reg);
                        else
                            y_e := unsigned(tile_y_max);
                        end if;

                        x           <= x_min_reg;
                        y           <= std_logic_vector(y_s);
                        y_start_reg <= std_logic_vector(y_s);
                        y_max_reg   <= std_logic_vector(y_e);

                        ef_x1    <= x1; ef_y1 <= y1;
                        ef_x2    <= x2; ef_y2 <= y2;
                        ef_px    <= x3; ef_py <= y3;
                        ef_start <= '1';
                        state    <= S_SETUP_AREA;
                    end if;

                when S_SETUP_AREA =>
                    if ef_done = '1' then
                        if signed(ef_area) < 0 then
                            area_neg <= '1';
                            area_pos <= '0';
                            ef_x1    <= x2; ef_y1 <= y2;
                            ef_x2    <= x3; ef_y2 <= y3;
                            ef_px    <= x_min_reg; ef_py <= y_start_reg;
                            ef_start <= '1';
                            state    <= S_SETUP_W0;
                        elsif signed(ef_area) > 0 then
                            area_neg <= '0';
                            area_pos <= '1';
                            ef_x1    <= x2; ef_y1 <= y2;
                            ef_x2    <= x3; ef_y2 <= y3;
                            ef_px    <= x_min_reg; ef_py <= y_start_reg;
                            ef_start <= '1';
                            state    <= S_SETUP_W0;
                        else
                            area_neg <= '0';
                            area_pos <= '0';
                            finish   <= '1';
                            state    <= S_IDLE;
                        end if;
                    end if;

                when S_SETUP_W0 =>
                    if ef_done = '1' then
                        w0_row <= signed(ef_area);
                        w0_cur <= signed(ef_area);
                        ef_x1    <= x3; ef_y1 <= y3;
                        ef_x2    <= x1; ef_y2 <= y1;
                        ef_px    <= x_min_reg; ef_py <= y_start_reg;
                        ef_start <= '1';
                        state    <= S_SETUP_W1;
                    end if;

                when S_SETUP_W1 =>
                    if ef_done = '1' then
                        w1_row <= signed(ef_area);
                        w1_cur <= signed(ef_area);
                        ef_x1    <= x1; ef_y1 <= y1;
                        ef_x2    <= x2; ef_y2 <= y2;
                        ef_px    <= x_min_reg; ef_py <= y_start_reg;
                        ef_start <= '1';
                        state    <= S_SETUP_W2;
                    end if;

                when S_SETUP_W2 =>
                    if ef_done = '1' then
                        w2_row <= signed(ef_area);
                        w2_cur <= signed(ef_area);
                        state  <= S_SCAN;
                    end if;

                when S_SCAN =>
                    inside_tri := '0';
                    if area_neg = '1' and w0_cur <= 0 and w1_cur <= 0 and w2_cur <= 0 then
                        inside_tri := '1';
                    elsif area_pos = '1' and w0_cur >= 0 and w1_cur >= 0 and w2_cur >= 0 then
                        inside_tri := '1';
                    end if;

                    if inside_tri = '1' then
                        pixel_x     <= x;
                        pixel_y     <= y;
                        pixel_color <= color;
                        pixel_valid <= '1';
                    end if;

                    if unsigned(x) < unsigned(x_max_reg) then
                        x      <= std_logic_vector(unsigned(x) + 1);
                        w0_cur <= w0_cur + resize(dx_w0, W_BITS);
                        w1_cur <= w1_cur + resize(dx_w1, W_BITS);
                        w2_cur <= w2_cur + resize(dx_w2, W_BITS);
                    elsif unsigned(y) < unsigned(y_max_reg) then
                        x <= x_min_reg;
                        y <= std_logic_vector(unsigned(y) + 1);
                        w0_row_next := w0_row + resize(dy_w0, W_BITS);
                        w1_row_next := w1_row + resize(dy_w1, W_BITS);
                        w2_row_next := w2_row + resize(dy_w2, W_BITS);
                        w0_row <= w0_row_next;
                        w1_row <= w1_row_next;
                        w2_row <= w2_row_next;
                        w0_cur <= w0_row_next;
                        w1_cur <= w1_row_next;
                        w2_cur <= w2_row_next;
                    else
                        finish <= '1';
                        state  <= S_IDLE;
                    end if;

                when others =>
                    state <= S_IDLE;
            end case;
        end if;
    end process;

end Behavioral;
