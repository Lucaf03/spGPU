library ieee;
use ieee.STD_LOGIC_1164.all;
use ieee.NUMERIC_STD.all;

use work.spPKG.all;

entity spPIPE is 
generic(
	INSTR_LENGTH : integer   := 64; --#Istruction bits
	N_opcode : integer       := 8;  --#Opcode bits
	N_color : integer        := 15; --#RGB bits
	N_pixel : integer        := 9;  --#Pixel coordinates bits
	N_z : integer            := 4;  --#Z coordinates bits
	N_Accelerators : integer := 6   --#Accelerators
);
port(
	clk, rst 				: in std_logic;
	instr_valid 			: in std_logic;
	instr_word      		: in std_logic_vector(INSTR_LENGTH-1 downto 0);
	finish_exec	    		: in std_logic;
	core_halt               : in std_logic;
	instr_req   			: out std_logic;
	dec_instr_o             : out instr_isa;
	x1, y1, x2, y2, x3, y3  : out std_logic_vector(N_pixel-1 downto 0);
	color                   : out std_logic_vector(N_color-1 downto 0);
	bg_color                : out std_logic_vector(N_color-1 downto 0);
	z_o                     : out std_logic_vector(N_z-1 downto 0);
	acc_enable_vec          : out std_logic_vector(N_Accelerators-1 downto 0); --1Pixel|2Line|3Triangle|4Filled Triangle|5Circle|6Filled Circle
	acc_busy_vec 			: out std_logic_vector(N_Accelerators-1 downto 0);
	swap 					: out std_logic;
	instr_o                 : out std_logic_vector(INSTR_LENGTH-1 downto 0)
);
end entity;

architecture RTL of spPIPE is 
	signal state : fsm_state;
	signal dec_instr    : instr_isa;
	signal color_reg_en : std_logic;
	signal instr        : std_logic_vector(INSTR_LENGTH-1 downto 0);
	signal opcode       : std_logic_vector(N_opcode-1 downto 0);
	signal instr_req_int : std_logic;
	signal color_int : std_logic_vector(N_color-1 downto 0);
	signal bg_color_int : std_logic_vector(N_color-1 downto 0) := (others => '1');
begin
   
    color <= color_int;
    bg_color <= bg_color_int;
	opcode <= instr(N_opcode-1 downto 0); 
	instr_o <= instr;
	dec_instr_o <= dec_instr;
	instr_req <= instr_req_int;
	instr  <= instr_word;
	fetch_proc : process(clk, rst)
	begin 
		if rst = '1' then
			instr_req_int <= '0';
			state <= normal;
			z_o <= (others => '0');
			bg_color_int <= (others => '1');
		elsif rising_edge(clk) then
			case state is 
				when normal =>
					if core_halt = '1' then
						state <= halt;
						instr_req_int <= '0';
					elsif instr_valid = '1' then
						instr_req_int <= '0';
						case opcode(3 downto 0) is 
							when "0000" => 
								dec_instr      <= NOP;
								swap           <= '0';
								z_o            <= (others => '0');
								x1             <= (others => '0');
								y1             <= (others => '0');
								x2             <= (others => '0');
								y2             <= (others => '0');
								x3             <= (others => '0');
								y3             <= (others => '0');
								state          <= normal;
								acc_busy_vec   <= "000000";
								acc_enable_vec <= "000000";
							when "0001" =>
								dec_instr      <= DRAWPIXEL;
								swap           <= '0';
								z_o            <= instr(7 downto 4);
								x1             <= instr((N_pixel+N_opcode)-1 downto N_opcode);
								y1             <= instr(((2*N_pixel)+N_opcode)-1 downto (N_pixel+N_opcode));
							    x2             <= (others => '0');
								y2             <= (others => '0');
								x3             <= (others => '0');
								y3             <= (others => '0');
								state 		   <= drawing;	
								instr_req_int 	   <= '0';		
								acc_busy_vec   <= "000001";				
								acc_enable_vec <= "000001";
							when "0010" =>
								dec_instr      <= DRAWLINE;
								swap           <= '0';
								z_o            <= instr(7 downto 4);
								x1             <= instr((N_pixel+N_opcode)-1 downto N_opcode);
								y1             <= instr(((2*N_pixel)+N_opcode)-1 downto (N_pixel+N_opcode));
								x2             <= instr(((3*N_pixel)+N_opcode)-1 downto ((2*N_pixel)+N_opcode));
								y2             <= instr(((4*N_pixel)+N_opcode)-1 downto ((3*N_pixel)+N_opcode));
								x3             <= (others => '0');
								y3             <= (others => '0');	
								state 		   <= drawing;	
								instr_req_int      <= '0';	
								acc_busy_vec   <= "000010";				
								acc_enable_vec <= "000010";
							when "0011" => 
								dec_instr      <= DRAWTRIANGLE;
								swap           <= '0';
								z_o            <= instr(7 downto 4);
								x1             <= instr((N_pixel+N_opcode)-1 downto N_opcode);
								y1             <= instr(((2*N_pixel)+N_opcode)-1 downto (N_pixel+N_opcode));
								x2             <= instr(((3*N_pixel)+N_opcode)-1 downto ((2*N_pixel)+N_opcode));
								y2             <= instr(((4*N_pixel)+N_opcode)-1 downto ((3*N_pixel)+N_opcode));
								x3             <= instr(((5*N_pixel)+N_opcode)-1 downto ((4*N_pixel)+N_opcode));
								y3             <= instr(((6*N_pixel)+N_opcode)-1 downto ((5*N_pixel)+N_opcode));
								state 		   <= drawing;	
								instr_req_int 	   <= '0';		
								acc_busy_vec   <= "000100";	
								acc_enable_vec <= "000100";
							when "0100" =>
								dec_instr      <= DRAWTRIANGLE_F;
								swap           <= '0';
								z_o            <= instr(7 downto 4);
								x1             <= instr((N_pixel+N_opcode)-1 downto N_opcode);
								y1             <= instr(((2*N_pixel)+N_opcode)-1 downto (N_pixel+N_opcode));
								x2             <= instr(((3*N_pixel)+N_opcode)-1 downto ((2*N_pixel)+N_opcode));
								y2             <= instr(((4*N_pixel)+N_opcode)-1 downto ((3*N_pixel)+N_opcode));
								x3             <= instr(((5*N_pixel)+N_opcode)-1 downto ((4*N_pixel)+N_opcode));
								y3             <= instr(((6*N_pixel)+N_opcode)-1 downto ((5*N_pixel)+N_opcode));	
								state 		   <= drawing;	
								instr_req_int      <= '0';		
								acc_busy_vec   <= "001000";	
								acc_enable_vec <= "001000";
							when "0101" => 
								dec_instr      <= DRAWCIRCLE;
								swap           <= '0';
								z_o            <= instr(7 downto 4);
								x1             <= instr((N_pixel+N_opcode)-1 downto N_opcode); --Center x coord (xc)
								y1             <= instr(((2*N_pixel)+N_opcode)-1 downto (N_pixel+N_opcode)); --Center y coord (yc)
								x2             <= instr(((3*N_pixel)+N_opcode)-1 downto ((2*N_pixel)+N_opcode)); --Radius	(r)	
								y2             <= instr(((4*N_pixel)+N_opcode)-1 downto ((3*N_pixel)+N_opcode));
								x3             <= instr(((5*N_pixel)+N_opcode)-1 downto ((4*N_pixel)+N_opcode));
								y3             <= instr(((6*N_pixel)+N_opcode)-1 downto ((5*N_pixel)+N_opcode));
								state 		   <= drawing;
								instr_req_int      <= '0';	
								acc_busy_vec   <= "010000";	
								acc_enable_vec <= "010000";
							when "0110" => 
								dec_instr      <= DRAWCIRCLE_F;
								swap           <= '0';
								z_o            <= instr(7 downto 4);
								x1             <= instr((N_pixel+N_opcode)-1 downto N_opcode); --Center x coord (xc)
								y1             <= instr(((2*N_pixel)+N_opcode)-1 downto (N_pixel+N_opcode)); --Center y coord (yc)
								x2             <= instr(((3*N_pixel)+N_opcode)-1 downto ((2*N_pixel)+N_opcode)); --Radius	(r)	
								y2             <= instr(((4*N_pixel)+N_opcode)-1 downto ((3*N_pixel)+N_opcode));
								x3             <= instr(((5*N_pixel)+N_opcode)-1 downto ((4*N_pixel)+N_opcode));
								y3             <= instr(((6*N_pixel)+N_opcode)-1 downto ((5*N_pixel)+N_opcode));
								state 		   <= drawing;	
								instr_req_int      <= '0';
								acc_busy_vec   <= "100000";
								acc_enable_vec <= "100000";
							when "0111" => 
							    swap           <= '0';
								dec_instr      <= SETCOLOR;
								z_o            <= (others => '0');
								x1             <= (others => '0');
								y1             <= (others => '0');
								x2             <= (others => '0');
								y2             <= (others => '0');
								x3             <= (others => '0');
								y3             <= (others => '0');
								state 		   <= normal;	
								color_int      <= instr((N_color+N_opcode)-1 downto N_opcode);
								acc_busy_vec   <= "000000";
								acc_enable_vec <= "000000";
							when "1000" => 
								dec_instr      <= SWAP_BUFFERS;
								swap           <= '1';
								z_o            <= (others => '0');
								x1             <= (others => '0');
								y1             <= (others => '0');
								x2             <= (others => '0');
								y2             <= (others => '0');
								x3             <= (others => '0');
								y3             <= (others => '0');
								state 		   <= drawing;	
								acc_busy_vec   <= "000000";
								acc_enable_vec <= "000000";
							when "1001" =>
								swap           <= '0';
								dec_instr      <= SETBACKGROUND;
								z_o            <= (others => '0');
								x1             <= (others => '0');
								y1             <= (others => '0');
								x2             <= (others => '0');
								y2             <= (others => '0');
								x3             <= (others => '0');
								y3             <= (others => '0');
								state          <= normal;
								bg_color_int   <= instr((N_color+N_opcode)-1 downto N_opcode);
								acc_busy_vec   <= "000000";
								acc_enable_vec <= "000000";
							when others => 
								dec_instr      <= NOP;
								swap           <= '0';
								z_o            <= (others => '0');
								x1             <= (others => '0');
								y1             <= (others => '0');
								x2             <= (others => '0');
								y2             <= (others => '0');
								x3             <= (others => '0');
								y3             <= (others => '0');
								color_int  	   <= (others => '0');
								state 		   <= normal;	
								acc_busy_vec   <= "000000";
								acc_enable_vec <= "000000";
						end case;
					else 
						state <= normal;
						instr_req_int <= '1';
					end if;
				when drawing => 
					swap <= '0';
					instr_req_int <= '0';
					acc_enable_vec <= "000000";
					if finish_exec = '1' then
						state <= normal;
					else
						state <= drawing;
					end if;
				when halt =>
					acc_enable_vec <= "000000";
					instr_req_int <= '0';
					if core_halt = '1' then
						state <= halt;
					else 
						state <= normal;
					end if;
				when others =>
					state <= normal;

				end case;
			end if;
	end process;

end RTL;


