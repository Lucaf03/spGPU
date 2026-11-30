library IEEE;
use IEEE.STD_LOGIC_1164.ALL;
use IEEE.NUMERIC_STD.ALL;
use work.spPKG.all;

entity tb_setbg is
end entity tb_setbg;

architecture sim of tb_setbg is
    constant CLK_W_PERIOD : time := 10 ns; -- 100 MHz
    constant CLK_R_PERIOD : time := 40 ns; -- 25 MHz

    signal clk_w         : std_logic := '0';
    signal clk_r         : std_logic := '0';
    signal rst           : std_logic := '1';
    signal instr_valid   : std_logic := '0';
    signal instr_word    : std_logic_vector(63 downto 0) := (others => '0');
    signal instr_req_sc  : std_logic;

    signal fifo_out_core   : sch_instr;
    signal fifo_valid_core : std_logic_vector(N_cores-1 downto 0);
    signal instr_req_core  : std_logic_vector(N_cores-1 downto 0);

    type coord_arr is array (0 to N_cores-1) of std_logic_vector(N_pixel-1 downto 0);
    type col_arr   is array (0 to N_cores-1) of std_logic_vector(N_color-1 downto 0);
    type z_arr     is array (0 to N_cores-1) of std_logic_vector(N_z-1 downto 0);

    signal px_sig, py_sig     : coord_arr;
    signal pcol_sig, bg_sig   : col_arr;
    signal pz_sig             : z_arr;
    signal pval_sig           : std_logic_vector(N_cores-1 downto 0);
    signal fb_swap_sig        : std_logic_vector(N_cores-1 downto 0);
    signal swapped_sig        : std_logic_vector(N_cores-1 downto 0);
    signal fb_swap_general    : std_logic;

    signal x_r, y_r           : std_logic_vector(N_pixel-1 downto 0) := (others => '0');
    signal tile_data_r        : col_arr;

    function mk_setcolor(c : unsigned(14 downto 0)) return std_logic_vector is
        variable w : std_logic_vector(63 downto 0) := (others => '0');
    begin
        w(7 downto 0)  := std_logic_vector(to_unsigned(7, 8));
        w(22 downto 8) := std_logic_vector(c);
        return w;
    end function;

    function mk_setbg(c : unsigned(14 downto 0)) return std_logic_vector is
        variable w : std_logic_vector(63 downto 0) := (others => '0');
    begin
        w(7 downto 0)  := std_logic_vector(to_unsigned(9, 8));
        w(22 downto 8) := std_logic_vector(c);
        return w;
    end function;

    function mk_swap return std_logic_vector is
        variable w : std_logic_vector(63 downto 0) := (others => '0');
    begin
        w(7 downto 0) := std_logic_vector(to_unsigned(8, 8));
        return w;
    end function;

    function mk_pixel(x, y : integer; z : integer) return std_logic_vector is
        variable w : std_logic_vector(63 downto 0) := (others => '0');
    begin
        w(3 downto 0)   := std_logic_vector(to_unsigned(1, 4));
        w(7 downto 4)   := std_logic_vector(to_unsigned(z, 4));
        w(16 downto 8)  := std_logic_vector(to_unsigned(x, 9));
        w(25 downto 17) := std_logic_vector(to_unsigned(y, 9));
        return w;
    end function;
begin
    clk_w <= not clk_w after CLK_W_PERIOD / 2;
    clk_r <= not clk_r after CLK_R_PERIOD / 2;

    SCHED : entity work.spScheduler
        generic map(
            INSTR_LENGTH => 64,
            FIFO_DEPTH   => 15,
            N_cores      => N_cores,
            N_pixel      => N_pixel,
            N_opcode     => N_opcode,
            VIDEO_X      => 320,
            VIDEO_Y      => 240
        )
        port map(
            clk             => clk_w,
            rst             => rst,
            core_halt       => '0',
            instr_word_axi  => instr_word,
            instr_req_core  => instr_req_core,
            instr_valid_axi => instr_valid,
            fifo_out_core   => fifo_out_core,
            fifo_valid_core => fifo_valid_core,
            instr_req_sc    => instr_req_sc
        );

    GEN_TILES : for i in 0 to N_cores-1 generate
        CORE_I : entity work.spCORE
            port map(
                clk           => clk_w,
                rst           => rst,
                instr_valid   => fifo_valid_core(i),
                instr_word    => fifo_out_core(i),
                core_halt     => '0',
                swapped       => swapped_sig(i),
                tile_index    => std_logic_vector(to_unsigned(i, 4)),
                instr_req     => instr_req_core(i),
                fb_swap       => fb_swap_sig(i),
                pixel_valid_o => pval_sig(i),
                pixel_x_o     => px_sig(i),
                pixel_y_o     => py_sig(i),
                pixel_color_o => pcol_sig(i),
                bg_color_o    => bg_sig(i),
                pixel_z_o     => pz_sig(i)
            );

        TILE_I : entity work.tile
            port map(
                clock_w    => clk_w,
                clock_r    => clk_r,
                rst        => rst,
                fb_swap    => fb_swap_general,
                enb        => pval_sig(i),
                v_sync     => '1',
                vsync_en   => '0',
                swapped    => swapped_sig(i),
                x_w        => px_sig(i),
                y_w        => py_sig(i),
                x_r        => x_r,
                y_r        => y_r,
                tile_index => std_logic_vector(to_unsigned(i, 4)),
                data_w     => pcol_sig(i),
                bg_color   => bg_sig(i),
                z_w        => pz_sig(i),
                data_r     => tile_data_r(i)
            );
    end generate;

    process(fb_swap_sig)
        variable acc : std_logic;
    begin
        acc := '1';
        for i in 0 to N_cores-1 loop
            acc := acc and fb_swap_sig(i);
        end loop;
        fb_swap_general <= acc;
    end process;

    stim : process
        procedure send_instr(w : std_logic_vector(63 downto 0)) is
        begin
            wait for 1 ns;
            while instr_req_sc /= '1' loop
                wait until rising_edge(clk_w);
                wait for 1 ns;
            end loop;
            instr_word  <= w;
            instr_valid <= '1';
            wait until rising_edge(clk_w);
            instr_valid <= '0';
        end procedure;

        procedure wait_swap_done is
        begin
            wait until rising_edge(clk_w) and swapped_sig(0) = '1';
            wait until rising_edge(clk_w) and swapped_sig(0) = '0';
            for k in 0 to 15 loop
                wait until rising_edge(clk_w);
            end loop;
        end procedure;

        procedure check_px(t_idx, x, y : integer; expected : unsigned(14 downto 0); label_s : string) is
        begin
            x_r <= std_logic_vector(to_unsigned(x, N_pixel));
            y_r <= std_logic_vector(to_unsigned(y, N_pixel));
            wait until rising_edge(clk_r);
            wait until rising_edge(clk_r);
            wait for 1 ns;
            assert tile_data_r(t_idx) = std_logic_vector(expected)
                report "MISMATCH [" & label_s & "] tile=" & integer'image(t_idx) &
                       " (" & integer'image(x) & "," & integer'image(y) & ") got=" &
                       integer'image(to_integer(unsigned(tile_data_r(t_idx)))) &
                       " exp=" & integer'image(to_integer(expected))
                severity failure;
        end procedure;

        constant C_WHITE : unsigned(14 downto 0) := to_unsigned(16#7FFF#, 15);
        constant C_BG1   : unsigned(14 downto 0) := to_unsigned(16#1234#, 15);
        constant C_BG2   : unsigned(14 downto 0) := to_unsigned(16#5678#, 15);
        constant C_RED   : unsigned(14 downto 0) := to_unsigned(16#7C00#, 15);
    begin
        rst <= '1';
        for k in 0 to 9 loop wait until rising_edge(clk_w); end loop;
        rst <= '0';
        for k in 0 to 5 loop wait until rising_edge(clk_w); end loop;

        -- TEST 1: Default reset background = WHITE (0x7FFF)
        send_instr(mk_swap);
        wait_swap_done;
        send_instr(mk_swap);
        wait_swap_done;
        check_px(0, 10, 5, C_WHITE, "DEFAULT_WHITE_T0");
        check_px(9, 20, 220, C_WHITE, "DEFAULT_WHITE_T9");
        report "PASS TEST 1: Default reset background is 0x7FFF (white)" severity note;

        -- TEST 2: SETBACKGROUND(0x1234) -> SWAP -> IMMEDIATELY queue SETBACKGROUND(0x5678)
        -- Proves strict FIFO ordering: queued 0x5678 must NOT corrupt in-progress clear for 0x1234!
        send_instr(mk_setbg(C_BG1));
        send_instr(mk_swap);
        -- Enqueue next frame's background + pixels immediately while swap 1 is running
        send_instr(mk_setbg(C_BG2));
        send_instr(mk_setcolor(C_RED));
        send_instr(mk_pixel(10, 5, 1));
        send_instr(mk_pixel(20, 220, 1));
        send_instr(mk_swap);

        -- Wait for BOTH swaps to complete
        wait_swap_done; -- swap 1 finished clearing backbuffer to 0x1234
        wait_swap_done; -- swap 2 flipped 0x1234+pixels to front, cleared new backbuffer to 0x5678

        check_px(0, 10, 5,   C_RED, "FRAME1_PIXEL_T0");
        check_px(0, 11, 5,   C_BG1, "FRAME1_BG1_T0_A");
        check_px(0, 319, 23, C_BG1, "FRAME1_BG1_T0_B");
        check_px(9, 20, 220, C_RED, "FRAME1_PIXEL_T9");
        check_px(9, 21, 220, C_BG1, "FRAME1_BG1_T9");
        report "PASS TEST 2: SETBACKGROUND(0x1234) broadcast & anti-race FIFO ordering exact!" severity note;

        -- TEST 3: Swap once more to bring the 0x5678-cleared backbuffer to frontbuffer
        send_instr(mk_swap);
        wait_swap_done;
        check_px(0, 10, 5,   C_BG2, "FRAME2_BG2_T0");
        check_px(9, 20, 220, C_BG2, "FRAME2_BG2_T9");
        report "PASS TEST 3: SETBACKGROUND(0x5678) cleared next backbuffer cleanly!" severity note;

        report "=== ALL SETBACKGROUND END-TO-END TESTS PASSED ===" severity note;
        std.env.stop;
    end process;
end architecture sim;
