library IEEE;
use IEEE.STD_LOGIC_1164.ALL;
use IEEE.NUMERIC_STD.ALL;
use work.spPKG.all;


entity frame_buffer is
    generic(
        VIDEO_X     : integer := 320;
        VIDEO_Y     : integer := 240;
        VIDEO_PIXEL : integer := 9;
        N_Z         : integer := 4
    );
    Port (
        clock_w, clock_r, rst : in std_logic;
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
end frame_buffer;

architecture Behavioral of frame_buffer is
    constant FB_SIZE : integer := VIDEO_X * VIDEO_Y; -- 320 * 240 = 76,800

    -- Framebuffer VRAM 
    type mem_type is array (0 to 2*FB_SIZE-1) of std_logic_vector(14 downto 0);
    signal VRAM : mem_type;

    -- Z-Buffer ZRAM 
    type z_mem_type is array (0 to FB_SIZE-1) of std_logic_vector(N_Z-1 downto 0);
    signal ZRAM : z_mem_type := (others => (others => '1'));

    attribute ram_style : string;
    attribute ram_style of VRAM : signal is "block";
    attribute ram_style of ZRAM : signal is "block";

    signal state      : integer range 0 to 3 := 0;
    signal current_fb : std_logic := '0';
    signal normal     : std_logic := '0';

    signal clear_cnt       : unsigned(16 downto 0) := (others => '0');
    signal offset_w        : unsigned(17 downto 0);
    signal offset_r        : unsigned(17 downto 0);
    signal address_w       : unsigned(16 downto 0);
    signal address_r       : unsigned(16 downto 0);
    signal address_r_final : unsigned(17 downto 0);

    signal enb_s2     : std_logic := '0';
    signal addr_w_s2  : unsigned(16 downto 0) := (others => '0');
    signal data_w_s2  : std_logic_vector(14 downto 0) := (others => '0');
    signal z_w_s2     : std_logic_vector(N_Z-1 downto 0) := (others => '0');
    signal z_rd_data  : std_logic_vector(N_Z-1 downto 0) := (others => '1');

    signal z_fwd_hit  : std_logic := '0';
    signal z_fwd_val  : std_logic_vector(N_Z-1 downto 0) := (others => '1');

    signal z_current         : std_logic_vector(N_Z-1 downto 0);
    signal z_pass            : std_logic;
    signal pixel_wr_en       : std_logic;
    signal z_wr_addr         : unsigned(16 downto 0);
    signal z_wr_data         : std_logic_vector(N_Z-1 downto 0);
    signal z_wr_en           : std_logic;
    signal vram_wr_addr_next : unsigned(17 downto 0);
    signal vram_wr_data_next : std_logic_vector(14 downto 0);
    signal vram_wr_en_next   : std_logic;

    signal vram_wr_addr_reg : unsigned(17 downto 0) := (others => '0');
    signal vram_wr_data_reg : std_logic_vector(14 downto 0) := (others => '0');
    signal vram_wr_en_reg   : std_logic := '0';

    signal v_sync_meta : std_logic := '1';
    signal v_sync_sync : std_logic := '1';

    attribute ASYNC_REG : string;
    attribute ASYNC_REG of v_sync_meta : signal is "TRUE";
    attribute ASYNC_REG of v_sync_sync : signal is "TRUE";

begin


    sync_proc : process(clock_w)
    begin
        if rising_edge(clock_w) then
            v_sync_meta <= v_sync;
            v_sync_sync <= v_sync_meta;
        end if;
    end process sync_proc;


    address_r <= shift_left(resize(unsigned(y_r), 17), 8) +
                 shift_left(resize(unsigned(y_r), 17), 6) +
                 resize(unsigned(x_r), 17);

    address_w <= shift_left(resize(unsigned(y_w), 17), 8) +
                 shift_left(resize(unsigned(y_w), 17), 6) +
                 resize(unsigned(x_w), 17);

    offset_w <= to_unsigned(FB_SIZE, 18) when current_fb = '0' else (others => '0');
    offset_r <= to_unsigned(FB_SIZE, 18) when current_fb = '1' else (others => '0');

    address_r_final <= resize(address_r, 18) + offset_r;


    z_current   <= z_fwd_val when z_fwd_hit = '1' else z_rd_data;
    z_pass      <= '1' when (unsigned(z_w_s2) <= unsigned(z_current)) else '0';
    pixel_wr_en <= enb_s2 and z_pass and normal;

    z_wr_addr <= addr_w_s2 when normal = '1' else clear_cnt;
    z_wr_data <= z_w_s2    when normal = '1' else (others => '1');
    z_wr_en   <= pixel_wr_en when normal = '1' else
                 '1' when state = 2 else '0';

    vram_wr_addr_next <= (resize(addr_w_s2, 18) + offset_w) when normal = '1'
                         else (resize(clear_cnt, 18) + offset_w);
    vram_wr_data_next <= data_w_s2 when normal = '1' else "111111111111111";
    vram_wr_en_next   <= pixel_wr_en when normal = '1' else
                         '1' when state = 2 else '0';


    pipe_stage1 : process(clock_w, rst)
    begin
        if rst = '1' then
            enb_s2    <= '0';
            addr_w_s2 <= (others => '0');
            data_w_s2 <= (others => '0');
            z_w_s2    <= (others => '0');
            z_fwd_hit <= '0';
            z_fwd_val <= (others => '1');
        elsif rising_edge(clock_w) then
            enb_s2    <= enb and normal;
            addr_w_s2 <= address_w;
            data_w_s2 <= data_w;
            z_w_s2    <= z_w;

            if z_wr_en = '1' and z_wr_addr = address_w then
                z_fwd_hit <= '1';
                z_fwd_val <= z_wr_data;
            else
                z_fwd_hit <= '0';
            end if;
        end if;
    end process pipe_stage1;


    pipe_vram_wr : process(clock_w, rst)
    begin
        if rst = '1' then
            vram_wr_en_reg   <= '0';
            vram_wr_addr_reg <= (others => '0');
            vram_wr_data_reg <= (others => '0');
        elsif rising_edge(clock_w) then
            vram_wr_en_reg   <= vram_wr_en_next;
            vram_wr_addr_reg <= vram_wr_addr_next;
            vram_wr_data_reg <= vram_wr_data_next;
        end if;
    end process pipe_vram_wr;


    rst_fsm : process(clock_w, rst)
    begin
        if rst = '1' then
            normal     <= '0';
            swapped    <= '0';
            state      <= 0;
            current_fb <= '0';
            clear_cnt  <= (others => '0');
        elsif rising_edge(clock_w) then
            case state is
                when 0 => -- Scrittura nel back buffer
                    swapped <= '0';
                    normal  <= '1';
                    if fb_swap = '1' then
                        state <= 1;
                    else
                        state <= 0;
                    end if;

                when 1 => -- Pronto allo swap: attende VSYNC solo se vsync_en = '1'
                    swapped   <= '0';
                    clear_cnt <= (others => '0');
                    normal    <= '0';
                    if (v_sync_sync = '0') or (vsync_en = '0') then
                        state      <= 2;
                        current_fb <= not current_fb; -- SWAP!
                    else
                        state <= 1;
                    end if;

                when 2 => -- Pulizia back buffer a bianco + reset Z-Buffer a 15
                    if clear_cnt = to_unsigned(FB_SIZE - 1, 17) then
                        state   <= 3;
                        swapped <= '1';
                        normal  <= '1';
                    else
                        clear_cnt <= clear_cnt + 1;
                        state     <= 2;
                        normal    <= '0';
                        swapped   <= '0';
                    end if;

                when 3 => -- Attende rilascio fb_swap
                    swapped <= '0';
                    normal  <= '1';
                    if fb_swap = '0' then
                        state <= 0;
                    end if;

                when others =>
                    normal  <= '0';
                    state   <= 0;
                    swapped <= '0';
            end case;
        end if;
    end process rst_fsm;


    zram_proc : process(clock_w)
    begin
        if rising_edge(clock_w) then
            if z_wr_en = '1' then
                ZRAM(to_integer(z_wr_addr)) <= z_wr_data;
            end if;
            z_rd_data <= ZRAM(to_integer(address_w));
        end if;
    end process zram_proc;

    write_proc : process(clock_w)
    begin
        if rising_edge(clock_w) then
            if vram_wr_en_reg = '1' then
                VRAM(to_integer(vram_wr_addr_reg)) <= vram_wr_data_reg;
            end if;
        end if;
    end process write_proc;

    read_proc : process(clock_r)
    begin
        if rising_edge(clock_r) then
            data_r <= VRAM(to_integer(address_r_final));
        end if;
    end process read_proc;

end Behavioral;
