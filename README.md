# spGPU: A Tiled Multicore 2D/2.5D Graphics Processing Unit on FPGA

**spGPU** (*Sapienza GPU*) is a custom, high-performance 2D/2.5D multicore graphics processor implemented on a **Xilinx Zynq-7000 SoC FPGA** (Digilent PYNQ-Z1). Designed from the ground up for the Digital System Programming (DSP) course at **Sapienza University of Rome** by **Valerio Cilento** and **Luca Filogna**, the architecture features spatial multicore parallelism, dedicated hardware rasterizers, on-chip distributed video memory with hardware Z-buffering, and a direct HDMI physical transmitter.

---

## Key Highlights & Architectural Features

- **Spatial Multicore Tiling**: The $320 \times 240$ display canvas is partitioned into **10 horizontal tiles** of $320 \times 24$ pixels each. Ten independent compute cores (**`spCORE`**) operate in parallel at $100\,\text{MHz}$, providing up to **$10\times$ rasterization speedup**.
- **Tile-Aware Accelerators & Incremental Triangles**: `LINE_ACC`, `F_CIRCLE_ACC`, and `EDGE_FILL_TOP_V2` implement **Early Y-Clamping** to each core's 24-line tile strip, and filled triangles use a single shared `edge_fill_v2` setup unit followed by **1-pixel/cycle incremental edge stepping** (`-3,348` LUTs vs. 4-multiplier baseline, up to `46.6×–53.3×` per-primitive cycle reduction on tall/full-screen shapes).
- **Contention-Free Distributed VRAM**: Each core writes exclusively to its dedicated **Simple Dual-Port Block RAM tile** ($86.5$ total SoC BRAM tiles, $0$ DSP48E1 slices, $0$ latches). No bus arbitration, no memory crossbars, and zero wait states during parallel writes.
- **Hardware Z-Buffering (Depth Test)**: Integrated 4-bit depth memory per tile ($16$ discrete depth layers) with 1-cycle RAW forwarding. Single-cycle depth comparisons resolve 2.5D/3D occlusion automatically with zero CPU sorting overhead.
- **Dynamic Instruction Scheduler**: Two-stage pipelined bounding-box filter routing 64-bit commands selectively only to the cores whose tiles overlap the geometry (broadcasting global state and sync instructions `NOP`, `SETCOLOR`, `SETBACKGROUND`, `SWAP_BUFFERS`).
- **Zero-Tearing Double Buffering, `SETBACKGROUND` & Hardware VSYNC Switch**: Front and back buffers swap synchronously during VSYNC (or uncapped via board switch `SW0` / `LD0` for benchmarking). An autonomous hardware sweeper clears the back buffer in parallel ($76.8\,\mu\text{s}$) to the color programmed by **`SETBACKGROUND`** (opcode `9`, default `0x7FFF` white) and resets depth to $15$.
- **Direct Native HDMI Output**: Built-in VGA timing generator, $2\times$ hardware nearest-neighbor upscaler ($320 \times 240 \to 640 \times 480$ @ $60\,\text{Hz}$), TMDS 8b/10b encoders, and 5:1 DDR `OSERDESE2` serializers driving the physical HDMI port directly.
- **Deterministic 60 FPS Dual-Interrupt System**: Connects hardware performance telemetry ($1\,\text{Hz}$ FPS tick on IRQ 61) and display vertical sync ($60\,\text{Hz}$ VSYNC on IRQ 62) to the ARM CPU.

---

## High-Level System Architecture

The system operates as a tightly integrated heterogeneous System-on-Chip (SoC): the **Processing System (ARM Cortex-A9)** executes high-level physics, collision detection, and scene management, streaming 64-bit graphics commands via **AXI DMA** into the **Programmable Logic (FPGA GPU)**.

```mermaid
graph TD
    subgraph PS [Processing System - ARM Cortex-A9]
        CPU[Application & Physics Loop<br/>Bare-Metal C @ 60 FPS]
        DMA[AXI DMA Controller<br/>Simple Mode MM2S]
        GIC[Generic Interrupt Controller<br/>IRQ 61 & IRQ 62]
        CPU -->|64-bit spISA Buffers| DMA
    end

    DMA -->|AXI4-Stream 64-bit| AXIS[AXI-Stream Interface<br/>myaxistream_1_0]

    subgraph PL [Programmable Logic - spGPU 100 MHz]
        AXIS --> SCHED[Dynamic Instruction Scheduler<br/>Bounding Box Filter & FIFOs]
        
        SCHED -->|FIFO 0| C0[spCORE 0]
        SCHED -->|FIFO 1| C1[spCORE 1]
        SCHED -.->|FIFOs 2..8| CM[...]
        SCHED -->|FIFO 9| C9[spCORE 9]

        C0 -->|Port A 100MHz| T0[Tile 0 VRAM + Z-Buffer<br/>Lines 0..23]
        C1 -->|Port A 100MHz| T1[Tile 1 VRAM + Z-Buffer<br/>Lines 24..47]
        CM -.-> TM[...]
        C9 -->|Port A 100MHz| T9[Tile 9 VRAM + Z-Buffer<br/>Lines 216..239]

        T0 & T1 & TM & T9 -->|Port B 25MHz| MUX[Scanline Multiplexer]
        
        MUX --> DISP[Display Controller<br/>2x Nearest-Neighbor Upscaler]
        DISP --> HDMI[HDMI TMDS Physical Layer<br/>TMDS 8b/10b + OSERDESE2]

        ANALYZER[spANALYZER<br/>Hardware FPS Counter]
    end

    HDMI --> OUT[Physical HDMI Port<br/>640x480 @ 60 Hz Display]
    ANALYZER -->|IRQ 61: 1 Hz Telemetry| GIC
    DISP -->|IRQ 62: 60 Hz VSYNC| GIC
```

---

## How It Works

### 1. Instruction Streaming (`spISA`)
The CPU issues drawing commands formatted according to **spISA**, a compact 64-bit instruction format encoding opcode, 4-bit depth $Z$, packed 9-bit coordinates ($X, Y \in [0, 511]$), and 15-bit RGB555 colors. Commands are transferred to the GPU via AXI DMA with zero CPU polling.

Supported hardware primitives include:
- `DRAWPIXEL`, `DRAWLINE` (Bresenham line engine with monotonic tile early-exit)
- `DRAWTRIANGLE` (SW wireframe), `DRAWTRIANGLE_F` (Incremental 1-px/cycle half-space rasterizer + Early Y-Clamping)
- `DRAWCIRCLE` (Midpoint circle), `DRAWCIRCLE_F` (Tile-aware 4-span horizontal fill)
- `SETCOLOR` (7), `SWAP_BUFFERS` (8), `SETBACKGROUND` (9), `NOP` (0)

### 2. Intelligent Spatial Scheduling
Instead of broadcasting every command to all cores, the **`spScheduler`** computes the vertical bounding box $[Y_{\min}, Y_{\max}]$ of each shape in combinational `pre_decode` logic, registers it into a 2-stage pipeline, and writes the command in parallel **only to the FIFOs of the cores whose tiles overlap the primitive**. Global operations (`NOP`, `SETCOLOR`, `SWAP_BUFFERS`, `SETBACKGROUND`) are broadcast in-order to all cores.

### 3. Parallel Tiled Rasterization & Clipping
Each of the 10 cores processes commands independently from its local FIFO. Dedicated integer hardware rasterizers clamp vertical traversal to `[24*tile_index, 24*tile_index+23]` and emit pixels into the tile's local VRAM:
- **Depth Test**: On every pixel write, a 2-stage synchronous BRAM Z-buffer tests if $Z_{\text{in}} \le Z_{\text{mem}}$ (with 1-cycle RAW forwarding). Obscured pixels are culled in a single cycle.
- **Hardware Boundary Clipping**: Registered clipping in `spEXEC` suppresses any out-of-bounds pixels without stalling the pipeline.
- **Multiplier-Free Addressing**: Memory addresses are calculated strictly using shift-and-add arithmetic ($(Y_{\text{local}} \ll 8) + (Y_{\text{local}} \ll 6) + X$), using **zero** FPGA DSP48E1 slices.

### 4. Tear-Free Double Buffering, `SETBACKGROUND` & Hardware VSYNC Bypass
Each tile stores two frames ($2 \times 7{,}680 = 15{,}360$ words of 15 bits). When all cores reach `SWAP_BUFFERS`, the GPU aligns to `VSYNC` (or swaps immediately when board switch `SW0 = DOWN` disables VSYNC gating for uncapped benchmarking), flips front/back pointers, latches `bg_color` at the swap edge, and clears all 10 tiles in parallel ($76.8\,\mu\text{s}$) to the color programmed by `SETBACKGROUND` (default `0x7FFF` white) while resetting depth to $15$.

### 5. Display Scanning & $2\times$ Upscaling
The display controller scans at a standard 25 MHz VGA pixel clock ($640 \times 480$ @ $60\,\text{Hz}$). As the electron beam / raster line advances down the screen:
1. The **Scanline Multiplexer** selects pixel data from the active tile ($Y / 24$).
2. The **Upscaler** divides horizontal and vertical counters by 2 ($H[9:1], V[9:1]$), doubling each $320 \times 240$ pixel into a clean $2 \times 2$ block on screen.
3. The **TMDS Encoder** and **`OSERDESE2`** serializers transmit 250 Mbps differential streams over HDMI.

---

## Hardware Specifications Summary

| Specification | Parameter Value | Details |
|---|---|---|
| **Target Board** | Digilent PYNQ-Z1 | Xilinx Zynq-7000 SoC (`xc7z020clg400-1`) |
| **Toolflow** | AMD Xilinx Vivado 2023.1 | VHDL-93 RTL (`0` failing timing endpoints at 100 MHz, `WNS = +0.238 ns`) |
| **FPGA Utilization** | 21,855 LUTs (41.08%) | 21,721 FFs (20.41%), 86.5 BRAM tiles (61.79%), 0 DSPs, 0 Latches |
| **On-Chip Power** | 1.853 W ($T_J = 46.4\,^\circ\text{C}$) | Post-route Vivado 2023.1 estimate (PS7 1.256 W + PL 0.439 W + Static 0.158 W) |
| **Logical Resolution** | $320 \times 240$ pixels | 15-bit RGB555 ($32{,}768$ colors) + programmable `SETBACKGROUND` |
| **Display Output** | $640 \times 480$ @ $60\,\text{Hz}$ | HDMI (TMDS 8b/10b, 5:1 DDR @ 125 MHz); hardware VSYNC switch `SW0` / `LD0` |
| **Clock Domains** | 100 MHz / 25 MHz / 125 MHz | Core compute / Pixel clock / TMDS serializer |
| **Parallel Compute** | 10 Cores (`spCORE`) | 10 Horizontal Tiles ($320 \times 24$ px each), tile-aware accelerators |
| **On-Chip VRAM** | 10$\times$ Simple Dual-Port BRAMs | Double-buffered ($2 \times 7{,}680$ words/tile) |
| **Depth Sorting** | Hardware 4-bit Z-Buffer | 16 discrete layers, 2-stage synchronous BRAM + RAW forwarding |
| **Host CPU & Bus** | Dual ARM Cortex-A9 | Bare-metal C, AXI DMA Simple Mode |
| **Interrupts** | Dual GIC Mapping | IRQ 61 (1 Hz FPS counter), IRQ 62 (60 Hz VSYNC) |

---

## Repository Structure

```
spGPU/
├── RTL/                # Primary VHDL-93 RTL sources
│   ├── acc_RTL/        # Tile-aware rasterizers (line, circle, filled circle, incremental triangle)
│   ├── frameBuffer/    # Dual-port tile VRAM, Z-buffer, SETBACKGROUND, and swap controller
│   ├── HDMI_interface/ # VGA timing, TMDS encoders, and OSERDESE2 serializers
│   ├── scheduler/      # Two-stage dynamic instruction scheduler and FIFO queues
│   ├── sp-core.vhd     # Single compute core top-level (spPIPE + spEXEC)
│   ├── sp-gpu.vhd      # GPU multicore structural top-level
│   └── sp-pkg.vhd      # Global package, types, constants, and math functions
├── sw/                 # Bare-metal C driver, physics demo, and benchmark suite
│   ├── benchmarks/     # Standalone & auto-rotating bare-metal benchmarks (bench1..bench5)
│   ├── main.c          # 60 FPS Newtonian physics simulation demo
│   ├── sp_lib.c        # AXI DMA driver and spISA packet builder (incl. SetBackground)
│   └── sp_lib.h        # 64-bit packed bitfield unions and API declarations
├── myaxistream_1_0/    # Custom AXI4-Stream to spGPU bridge peripheral IP
├── software_sim/       # C/C++ golden algorithmic models and Raylib visual simulator
├── tb/                 # VHDL testbench suite (unit, bit-exact accelerator, and SETBACKGROUND tests)
├── doc/                # Complete 52-page LaTeX architectural specification and main.pdf
└── utils/              # Scripts, Makefiles, ModelSim compile/, and xsa/spGPU4_opt.xsa
```

---

## Authors & Acknowledgments

Developed by **Luca Filogna** and **Valerio Cilento** for the *Digital System Programming* course at the Faculty of Information Engineering, Computer Science and Statistics, **Sapienza University of Rome**.
