library IEEE;
use IEEE.STD_LOGIC_1164.ALL;
use IEEE.NUMERIC_STD.ALL;


entity edge_fill_top_v2 is
    generic(
        N_pixel : integer
    );
Port (
    x1, y1, x2, y2, x3, y3 : in std_logic_vector(N_pixel-1 downto 0);
    clk, rst, start : in std_logic;
    finish : out std_logic;
    color : in std_logic_vector(14 downto 0);
    pixel_color : out std_logic_vector(14 downto 0);
    pixel_valid : out std_logic;
    pixel_x, pixel_y : out std_logic_vector(N_pixel-1 downto 0)
);
end edge_fill_top_v2;

architecture Behavioral of edge_fill_top_v2 is
    type fsm_t is (S_IDLE, S_INIT, S_WAIT_AREA, S_WAIT_EDGE, S_EVAL_STEP);
    signal state : fsm_t := S_IDLE;

    signal enb_comp, start_area, start_edge : std_logic := '0';
    signal done_area, done_w0, done_w1, done_w2 : std_logic;

    signal x, y : std_logic_vector(N_pixel-1 downto 0) := (others => '0');
    signal x_min_reg, x_max_reg, y_max_reg : std_logic_vector(N_pixel-1 downto 0) := (others => '0');
    signal area_neg, area_pos : std_logic := '0';

    signal area, w0, w1, w2 : std_logic_vector((N_pixel+N_pixel+1) downto 0);
    signal minx, maxx, miny, maxy : std_logic_vector(N_pixel-1 downto 0);

    component edge_fill_v2 is
    generic(
        N_pixel : integer
    );
    port(
        x1, y1, x2, y2, px, py : in std_logic_vector(N_pixel-1 downto 0);
        clk, rst, start : in std_logic;
        done : out std_logic;
        area : out std_logic_vector((N_pixel+N_pixel+1) downto 0)
    );
    end component;

    component minmax is
    generic(
        N_pixel : integer
    );
    Port (
        enable : in std_logic;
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
        x1 => x1,
        x2 => x2,
        y1 => y1,
        y2 => y2,
        x3 => x3,
        y3 => y3,
        minx => minx,
        maxx => maxx,
        miny => miny,
        maxy => maxy
    );

    EDGE_AREA_MAP_1 : edge_fill_v2
    generic map(
        N_pixel => N_pixel
    )
    port map(
        clk => clk,
        rst => rst,
        start => start_area,
        done => done_area,
        x1 => x1,
        y1 => y1,
        x2 => x2,
        y2 => y2,
        px => x3,
        py => y3,
        area => area
    );

    EDGE_AREA_MAP_2 : edge_fill_v2
    generic map(
        N_pixel => N_pixel
    )
    port map(
        clk => clk,
        rst => rst,
        start => start_edge,
        done => done_w0,
        x1 => x2,
        y1 => y2,
        x2 => x3,
        y2 => y3,
        px => x,
        py => y,
        area => w0
    );

    EDGE_AREA_MAP_3 : edge_fill_v2
    generic map(
        N_pixel => N_pixel
    )
    port map(
        clk => clk,
        rst => rst,
        start => start_edge,
        done => done_w1,
        x1 => x3,
        y1 => y3,
        x2 => x1,
        y2 => y1,
        px => x,
        py => y,
        area => w1
    );

    EDGE_AREA_MAP_4 : edge_fill_v2
    generic map(
        N_pixel => N_pixel
    )
    port map(
        clk => clk,
        rst => rst,
        start => start_edge,
        done => done_w2,
        x1 => x1,
        y1 => y1,
        x2 => x2,
        y2 => y2,
        px => x,
        py => y,
        area => w2
    );

    fsm_proc : process(clk, rst)
        variable inside_tri : std_logic;
    begin
        if rst = '1' then
            state       <= S_IDLE;
            enb_comp    <= '0';
            start_area  <= '0';
            start_edge  <= '0';
            finish      <= '0';
            x           <= (others => '0');
            y           <= (others => '0');
            x_min_reg   <= (others => '0');
            x_max_reg   <= (others => '0');
            y_max_reg   <= (others => '0');
            area_neg    <= '0';
            area_pos    <= '0';
            pixel_x     <= (others => '0');
            pixel_y     <= (others => '0');
            pixel_color <= (others => '0');
            pixel_valid <= '0';
        elsif rising_edge(clk) then
            -- Default impulsi a 0
            start_area  <= '0';
            start_edge  <= '0';
            finish      <= '0';
            pixel_valid <= '0';

            case state is
                when S_IDLE =>
                    enb_comp <= '0';
                    if start = '1' then
                        enb_comp <= '1';
                        state    <= S_INIT;
                    end if;

                when S_INIT =>
                    x          <= minx;
                    y          <= miny;
                    x_min_reg  <= minx;
                    x_max_reg  <= maxx;
                    y_max_reg  <= maxy;
                    enb_comp   <= '0';
                    start_area <= '1';
                    state      <= S_WAIT_AREA;

                when S_WAIT_AREA =>
                    if done_area = '1' then
                        if signed(area) < 0 then
                            area_neg   <= '1';
                            area_pos   <= '0';
                            start_edge <= '1';
                            state      <= S_WAIT_EDGE;
                        elsif signed(area) > 0 then
                            area_neg   <= '0';
                            area_pos   <= '1';
                            start_edge <= '1';
                            state      <= S_WAIT_EDGE;
                        else
                            area_neg <= '0';
                            area_pos <= '0';
                            finish   <= '1';
                            state    <= S_IDLE;
                        end if;
                    end if;

                when S_WAIT_EDGE =>
                    if done_w0 = '1' and done_w1 = '1' and done_w2 = '1' then
                        state <= S_EVAL_STEP;
                    end if;

                when S_EVAL_STEP =>
                    inside_tri := '0';
                    if area_neg = '1' and signed(w0) <= 0 and signed(w1) <= 0 and signed(w2) <= 0 then
                        inside_tri := '1';
                    elsif area_pos = '1' and signed(w0) >= 0 and signed(w1) >= 0 and signed(w2) >= 0 then
                        inside_tri := '1';
                    end if;

                    if inside_tri = '1' then
                        pixel_x     <= x;
                        pixel_y     <= y;
                        pixel_color <= color;
                        pixel_valid <= '1';
                    end if;

                    if unsigned(x) < unsigned(x_max_reg) then
                        x          <= std_logic_vector(unsigned(x) + 1);
                        start_edge <= '1';
                        state      <= S_WAIT_EDGE;
                    elsif unsigned(y) < unsigned(y_max_reg) then
                        x          <= x_min_reg;
                        y          <= std_logic_vector(unsigned(y) + 1);
                        start_edge <= '1';
                        state      <= S_WAIT_EDGE;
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
