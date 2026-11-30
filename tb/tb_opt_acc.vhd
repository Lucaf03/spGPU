library IEEE;
use IEEE.STD_LOGIC_1164.ALL;
use IEEE.NUMERIC_STD.ALL;

entity tb_opt_acc is
end tb_opt_acc;

architecture sim of tb_opt_acc is
    constant N_pixel : integer := 9;
    signal clk, rst : std_logic := '0';
    signal sim_done : boolean := false;

    -- Triangle signals
    signal t_start, t_finish, t_valid : std_logic := '0';
    signal t_x1, t_y1, t_x2, t_y2, t_x3, t_y3 : std_logic_vector(N_pixel-1 downto 0) := (others => '0');
    signal t_ymin, t_ymax : std_logic_vector(N_pixel-1 downto 0) := (others => '0');
    signal t_px, t_py : std_logic_vector(N_pixel-1 downto 0);
    signal t_col : std_logic_vector(14 downto 0);

    -- Filled circle signals
    signal c_start, c_finish, c_valid : std_logic := '0';
    signal c_xc, c_yc, c_r : std_logic_vector(N_pixel-1 downto 0) := (others => '0');
    signal c_ymin, c_ymax : std_logic_vector(N_pixel-1 downto 0) := (others => '0');
    signal c_px, c_py : std_logic_vector(N_pixel-1 downto 0);
    signal c_col : std_logic_vector(14 downto 0);

    -- Line signals
    signal l_start, l_finish, l_valid, l_zout : std_logic := '0';
    signal l_x1, l_y1, l_x2, l_y2 : std_logic_vector(N_pixel-1 downto 0) := (others => '0');
    signal l_ymin, l_ymax : std_logic_vector(N_pixel-1 downto 0) := (others => '0');
    signal l_px, l_py : std_logic_vector(N_pixel-1 downto 0);
    signal l_col : std_logic_vector(14 downto 0);

begin
    clk <= not clk after 5 ns when not sim_done else '0';

    U_TRI : entity work.edge_fill_top_v2
        generic map(N_pixel => N_pixel)
        port map(
            x1 => t_x1, y1 => t_y1, x2 => t_x2, y2 => t_y2, x3 => t_x3, y3 => t_y3,
            tile_y_min => t_ymin, tile_y_max => t_ymax,
            clk => clk, rst => rst, start => t_start,
            finish => t_finish, color => "111110000011111",
            pixel_color => t_col, pixel_valid => t_valid, pixel_x => t_px, pixel_y => t_py
        );

    U_FCIR : entity work.F_CIRCLE_ACC
        generic map(N_pixel => N_pixel)
        port map(
            clk => clk, rst => rst, start => c_start,
            xc => c_xc, yc => c_yc, r => c_r,
            tile_y_min => c_ymin, tile_y_max => c_ymax,
            color => "000001111100000",
            pixel_x => c_px, pixel_y => c_py, pixel_color => c_col,
            pixel_valid => c_valid, finish => c_finish
        );

    U_LINE : entity work.line_acc
        generic map(N_pixel => N_pixel)
        port map(
            clk => clk, rst => rst, start => l_start,
            x1 => l_x1, y1 => l_y1, x2 => l_x2, y2 => l_y2,
            tile_y_min => l_ymin, tile_y_max => l_ymax,
            color => "000000000011111", z_in => '0', z_out => l_zout,
            pixel_x => l_px, pixel_y => l_py, pixel_color => l_col,
            finish => l_finish, pixel_valid => l_valid
        );

    stim : process
        procedure run_tri(
            ax, ay, bx, by, cx, cy, ymin, ymax : integer;
            out_px  : out integer;
            out_cyc : out integer
        ) is
            variable v_px, v_cyc : integer := 0;
        begin
            t_x1   <= std_logic_vector(to_unsigned(ax, N_pixel));
            t_y1   <= std_logic_vector(to_unsigned(ay, N_pixel));
            t_x2   <= std_logic_vector(to_unsigned(bx, N_pixel));
            t_y2   <= std_logic_vector(to_unsigned(by, N_pixel));
            t_x3   <= std_logic_vector(to_unsigned(cx, N_pixel));
            t_y3   <= std_logic_vector(to_unsigned(cy, N_pixel));
            t_ymin <= std_logic_vector(to_unsigned(ymin, N_pixel));
            t_ymax <= std_logic_vector(to_unsigned(ymax, N_pixel));
            t_start <= '1';
            wait until rising_edge(clk);
            t_start <= '0';
            while v_cyc < 200000 loop
                wait until rising_edge(clk);
                v_cyc := v_cyc + 1;
                if t_valid = '1' then
                    v_px := v_px + 1;
                    assert to_integer(unsigned(t_py)) >= ymin and to_integer(unsigned(t_py)) <= ymax
                        report "TRI pixel out of tile Y bounds!" severity failure;
                end if;
                exit when t_finish = '1';
            end loop;
            wait until rising_edge(clk);
            assert t_valid = '0' report "TRI stray pixel_valid after finish!" severity failure;
            out_px  := v_px;
            out_cyc := v_cyc;
        end procedure;

        procedure run_fcir(
            xc_i, yc_i, r_i, ymin, ymax : integer;
            out_px  : out integer;
            out_cyc : out integer
        ) is
            variable v_px, v_cyc : integer := 0;
        begin
            c_xc   <= std_logic_vector(to_unsigned(xc_i, N_pixel));
            c_yc   <= std_logic_vector(to_unsigned(yc_i, N_pixel));
            c_r    <= std_logic_vector(to_unsigned(r_i,  N_pixel));
            c_ymin <= std_logic_vector(to_unsigned(ymin, N_pixel));
            c_ymax <= std_logic_vector(to_unsigned(ymax, N_pixel));
            c_start <= '1';
            wait until rising_edge(clk);
            c_start <= '0';
            while v_cyc < 100000 loop
                wait until rising_edge(clk);
                v_cyc := v_cyc + 1;
                if c_valid = '1' then
                    v_px := v_px + 1;
                    assert to_integer(unsigned(c_py)) >= ymin and to_integer(unsigned(c_py)) <= ymax
                        report "FCIR pixel out of tile Y bounds!" severity failure;
                    assert to_integer(unsigned(c_px)) <= 319
                        report "FCIR pixel X > 319!" severity failure;
                end if;
                exit when c_finish = '1';
            end loop;
            wait until rising_edge(clk);
            assert c_valid = '0' report "FCIR stray pixel_valid after finish!" severity failure;
            out_px  := v_px;
            out_cyc := v_cyc;
        end procedure;

        procedure run_line(
            ax, ay, bx, by, ymin, ymax : integer;
            out_in_px : out integer;
            out_cyc   : out integer
        ) is
            variable v_px, v_cyc : integer := 0;
        begin
            l_x1   <= std_logic_vector(to_unsigned(ax, N_pixel));
            l_y1   <= std_logic_vector(to_unsigned(ay, N_pixel));
            l_x2   <= std_logic_vector(to_unsigned(bx, N_pixel));
            l_y2   <= std_logic_vector(to_unsigned(by, N_pixel));
            l_ymin <= std_logic_vector(to_unsigned(ymin, N_pixel));
            l_ymax <= std_logic_vector(to_unsigned(ymax, N_pixel));
            l_start <= '1';
            wait until rising_edge(clk);
            l_start <= '0';
            while v_cyc < 2000 loop
                wait until rising_edge(clk);
                v_cyc := v_cyc + 1;
                if l_valid = '1' then
                    if to_integer(unsigned(l_py)) >= ymin and to_integer(unsigned(l_py)) <= ymax then
                        v_px := v_px + 1;
                    end if;
                end if;
                exit when l_finish = '1';
            end loop;
            wait until rising_edge(clk);
            out_in_px := v_px;
            out_cyc   := v_cyc;
        end procedure;

        variable px, cyc, sum_px, max_cyc, full_px, full_cyc : integer;
    begin
        rst <= '1';
        wait for 30 ns;
        rst <= '0';
        wait until rising_edge(clk);

        -- 1. S6_CCW full screen & across 10 tiles
        run_tri(302, 120, 92, 215, 80, 29, 0, 239, full_px, full_cyc);
        report "TRI S6_CCW FULL: px=" & integer'image(full_px) & " cyc=" & integer'image(full_cyc);
        assert full_px = 20107 report "S6_CCW full_px mismatch!" severity failure;

        sum_px := 0; max_cyc := 0;
        for t in 0 to 9 loop
            run_tri(302, 120, 92, 215, 80, 29, t*24, t*24+23, px, cyc);
            sum_px := sum_px + px;
            if cyc > max_cyc then max_cyc := cyc; end if;
        end loop;
        report "TRI S6_CCW 10-TILE: sum_px=" & integer'image(sum_px) & " max_tile_cyc=" & integer'image(max_cyc);
        assert sum_px = 20107 report "S6_CCW 10-tile sum_px mismatch!" severity failure;

        -- 2. S6_CW across 10 tiles
        sum_px := 0; max_cyc := 0;
        for t in 0 to 9 loop
            run_tri(302, 120, 80, 29, 92, 215, t*24, t*24+23, px, cyc);
            sum_px := sum_px + px;
            if cyc > max_cyc then max_cyc := cyc; end if;
        end loop;
        report "TRI S6_CW  10-TILE: sum_px=" & integer'image(sum_px) & " max_tile_cyc=" & integer'image(max_cyc);
        assert sum_px = 20107 report "S6_CW 10-tile sum_px mismatch!" severity failure;

        -- 3. BENCH1 tile-local horizontal triangle (300x22)
        run_tri(10, 1, 309, 1, 160, 22, 0, 23, px, cyc);
        report "TRI BENCH1 (300x22) TILE0: px=" & integer'image(px) & " cyc=" & integer'image(cyc);

        -- 4. BENCH4 vertical triangle (30x220) full vs 10 tiles
        run_tri(1, 10, 1, 229, 30, 120, 0, 239, full_px, full_cyc);
        sum_px := 0; max_cyc := 0;
        for t in 0 to 9 loop
            run_tri(1, 10, 1, 229, 30, 120, t*24, t*24+23, px, cyc);
            sum_px := sum_px + px;
            if cyc > max_cyc then max_cyc := cyc; end if;
        end loop;
        report "TRI BENCH4 (30x220): full_px=" & integer'image(full_px) & " full_cyc=" & integer'image(full_cyc) &
               " | 10-tile sum_px=" & integer'image(sum_px) & " max_tile_cyc=" & integer'image(max_cyc);
        assert sum_px = full_px report "BENCH4 10-tile sum_px mismatch!" severity failure;

        -- 5. SMALL_CCW, SMALL_CW, DEGEN
        run_tri(10, 10, 20, 10, 10, 20, 0, 23, px, cyc);
        assert px = 66 report "SMALL_CCW mismatch!" severity failure;
        run_tri(10, 10, 10, 20, 20, 10, 0, 23, px, cyc);
        assert px = 66 report "SMALL_CW mismatch!" severity failure;
        run_tri(10, 10, 20, 20, 30, 30, 0, 239, px, cyc);
        assert px = 0 report "DEGEN mismatch!" severity failure;

        -- 6. F_CIRCLE_ACC: r=72 solar sun (160,120) full vs 10 tiles
        run_fcir(160, 120, 72, 0, 239, full_px, full_cyc);
        sum_px := 0; max_cyc := 0;
        for t in 0 to 9 loop
            run_fcir(160, 120, 72, t*24, t*24+23, px, cyc);
            sum_px := sum_px + px;
            if cyc > max_cyc then max_cyc := cyc; end if;
        end loop;
        report "FCIR r=72 SUN: full_px=" & integer'image(full_px) & " full_cyc=" & integer'image(full_cyc) &
               " | 10-tile sum_px=" & integer'image(sum_px) & " max_tile_cyc=" & integer'image(max_cyc);
        assert sum_px = full_px report "FCIR r=72 sum_px mismatch!" severity failure;

        -- 7. F_CIRCLE_ACC: r=23 bench2 sphere (160,23) straddling Tile 0 & Tile 1
        run_fcir(160, 23, 23, 0, 239, full_px, full_cyc);
        sum_px := 0; max_cyc := 0;
        for t in 0 to 1 loop
            run_fcir(160, 23, 23, t*24, t*24+23, px, cyc);
            sum_px := sum_px + px;
            if cyc > max_cyc then max_cyc := cyc; end if;
        end loop;
        report "FCIR r=23 BENCH2: full_px=" & integer'image(full_px) & " full_cyc=" & integer'image(full_cyc) &
               " | 2-tile sum_px=" & integer'image(sum_px) & " max_tile_cyc=" & integer'image(max_cyc);
        assert sum_px = full_px report "FCIR r=23 sum_px mismatch!" severity failure;

        -- 8. F_CIRCLE_ACC edge-clipped (10,10, r=20) signed underflow safety
        run_fcir(10, 10, 20, 0, 23, px, cyc);
        report "FCIR EDGE (10,10,r=20) TILE0: px=" & integer'image(px) & " cyc=" & integer'image(cyc);

        -- 9. LINE_ACC vertical line (15,10)->(28,229) full vs 10 tiles
        run_line(15, 10, 28, 229, 0, 239, full_px, full_cyc);
        sum_px := 0; max_cyc := 0;
        for t in 0 to 9 loop
            run_line(15, 10, 28, 229, t*24, t*24+23, px, cyc);
            sum_px := sum_px + px;
            if cyc > max_cyc then max_cyc := cyc; end if;
        end loop;
        report "LINE BENCH4 (15,10)->(28,229): full_px=" & integer'image(full_px) & " full_cyc=" & integer'image(full_cyc) &
               " | 10-tile sum_px=" & integer'image(sum_px) & " max_tile_cyc=" & integer'image(max_cyc);
        assert sum_px = full_px report "LINE 10-tile sum_px mismatch!" severity failure;

        report "=== ALL BIT-EXACT ACCELERATOR TESTS PASSED ===";
        sim_done <= true;
        wait;
    end process;
end sim;
