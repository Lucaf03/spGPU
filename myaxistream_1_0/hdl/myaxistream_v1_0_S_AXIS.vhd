    library ieee;
    use ieee.std_logic_1164.all;
    use ieee.numeric_std.all;

    entity myaxistream_v1_0_S_AXIS is
        generic (
            C_S_AXIS_TDATA_WIDTH : integer := 64
        );
        port (
            ready_enb      : in  std_logic;
            instr_valid    : out std_logic;
            instr_word     : out std_logic_vector(C_S_AXIS_TDATA_WIDTH-1 downto 0);
            S_AXIS_ACLK    : in  std_logic;
            S_AXIS_ARESETN : in  std_logic;
            S_AXIS_TREADY  : out std_logic;
            S_AXIS_TDATA   : in  std_logic_vector(C_S_AXIS_TDATA_WIDTH-1 downto 0);
            S_AXIS_TVALID  : in  std_logic
        );
    end myaxistream_v1_0_S_AXIS;

    architecture arch_imp of myaxistream_v1_0_S_AXIS is

        type FSM is (WAIT_S, RX_S);
        signal state_t        : FSM;
        signal tready         : std_logic;
        signal fsm_start_prev : std_logic;
        signal fsm_start_edge : std_logic;

    begin

        S_AXIS_TREADY <= tready;

        -- Rilevamento combinatorio del fronte di salita di ready_enb (valido in VHDL-93 e VHDL-2008)
        fsm_start_edge <= '1' when (ready_enb = '1' and fsm_start_prev = '0') else '0';

        -- FSM sincrona con gestione corretta dell'handshake AXI4-Stream
        process(S_AXIS_ACLK)
        begin
            if rising_edge(S_AXIS_ACLK) then
                if S_AXIS_ARESETN = '0' then
                    state_t        <= WAIT_S;
                    tready         <= '0';
                    instr_valid    <= '0';
                    instr_word     <= (others => '0');
                    fsm_start_prev <= '0';
                else
                    fsm_start_prev <= ready_enb;
                    instr_valid    <= '0'; -- Default: impulso alto per 1 solo ciclo di clock

                    case state_t is
                        when WAIT_S =>
                            if fsm_start_edge = '1' then
                                tready  <= '1';
                                state_t <= RX_S;
                            else
                                tready  <= '0';
                                state_t <= WAIT_S;
                            end if;

                        when RX_S =>
                            -- Handshake AXI4-Stream: trasferimento sul fronte in cui TVALID='1' e TREADY='1'
                            if S_AXIS_TVALID = '1' and tready = '1' then
                                instr_word  <= S_AXIS_TDATA;
                                instr_valid <= '1';
                                tready      <= '0';
                                state_t     <= WAIT_S;
                            end if;

                        when others =>
                            tready  <= '0';
                            state_t <= WAIT_S;
                    end case;
                end if;
            end if;
        end process;

    end arch_imp;
