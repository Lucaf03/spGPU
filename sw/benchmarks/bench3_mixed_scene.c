/*
 * ============================================================================
 * spGPU Benchmark 3: Mixed Multi-Accelerator Scene (Triangles + Circles + Lines)
 * ============================================================================
 * Target:      Xilinx Zynq-7000 (PYNQ-Z1) - Bare-metal C (Vitis)
 * Dipendenze:  sp_lib.h (con DrawTriangleF 9-bit e StartDMATransfer fix),
 *              BSP Xilinx (XScuGic, XGpio, XTime)
 *
 * Controllo VSYNC hardware (spGPU3):
 *   - SW0 = UP   (LD0 ON)  -> VSYNC attivo (tetto 60 FPS, zero tearing)
 *   - SW0 = DOWN (LD0 OFF) -> VSYNC disabilitato (FPS massimi reali uncapped)
 *   NOTA: WaitForVsync() rimossa per misurare gli FPS reali con SW0=DOWN.
 *
 * Scena mista multi-acceleratore (100% tile-local sulle 10 tile da 24 px):
 *   Ogni tile (t = 0..9) riceve in round-robin:
 *     - 12 triangoli pieni 300x22 px (EDGE_FILL_TOP_V2) -> ~634k cicli/tile
 *     - 40 cerchi pieni r=10 px      (F_CIRCLE_ACC)     -> ~16k  cicli/tile
 *     - 30 linee 300 px              (LINE_ACC)         -> ~9k   cicli/tile
 *   Totale: 820 primitive miste/frame (120 Tri + 400 Cir + 300 Lin = ~612k px/frame).
 *   Atteso (SW0=DOWN, uncapped): 10-Core ~130-145 FPS (~7 ms) | 1-Core ~15 FPS (~67 ms)
 *   Atteso (SW0=UP,   VSYNC ON): 10-Core  60 FPS (16.8 ms)    | 1-Core ~15 FPS
 *   Speedup atteso: ~9.0x - 9.5x su workload realistico multi-acceleratore!
 * ============================================================================
 */

#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include "platform.h"
#include "xil_printf.h"
#include "xparameters.h"
#include "xgpio.h"
#include "ps7_init.h"
#include <xil_io.h>
#include "xil_cache.h"
#include "xscugic.h"
#include "xil_exception.h"
#include "xtime_l.h"
#include "sp_lib.h"

#define SCREEN_WIDTH        320
#define SCREEN_HEIGHT       240
#define NUM_TILES           10
#define TILE_HEIGHT         24

/* Composizione del carico misto per singola tile (tutto in round-robin 0..9) */
#define TRIS_PER_TILE       12
#define CIRCLES_PER_TILE    40
#define LINES_PER_TILE      30
#define TOTAL_PRIMS_FRAME   ((TRIS_PER_TILE + CIRCLES_PER_TILE + LINES_PER_TILE) * NUM_TILES) /* 820 */
/* Pixel stimati/frame: 120*3300 + 400*314 + 300*300 = 396000 + 125600 + 90000 = 611.600 px */
#define PIXELS_PER_FRAME    611600u

#define X_LEFT              10
#define X_RIGHT             309
#define X_SPAN              (X_RIGHT - X_LEFT)
#define ORB_RADIUS          10    /* Diametro 21 px: sta interamente in 1 tile da 24 px */

#define SUMMARY_WINDOW_SEC  10

#define INTC_DEVICE_ID      XPAR_SCUGIC_0_DEVICE_ID
#define CORE0NIRQ_INT_ID    61

#define RGB555(r5, g5, b5) \
    ((unsigned int)((((r5) & 0x1F) << 10) | (((g5) & 0x1F) << 5) | ((b5) & 0x1F)))

static XScuGic InterruptController;
static XGpio FpsGpio;

static volatile int g_fps_ready = 0;
static volatile u32 g_fps_val = 0;

/* Palette fissa per ciascuna delle 10 tile */
static const unsigned int g_tri_col[NUM_TILES] = {
    RGB555(14,  4,  6), RGB555(16,  8,  3), RGB555(15, 14,  3),
    RGB555( 7, 15,  5), RGB555( 3, 14, 10), RGB555( 3, 12, 16),
    RGB555( 4,  8, 17), RGB555( 7,  5, 17), RGB555(12,  4, 16),
    RGB555(16,  4, 11)
};

static const unsigned int g_line_col[NUM_TILES] = {
    RGB555(24, 10, 12), RGB555(26, 16,  8), RGB555(25, 24,  8),
    RGB555(14, 25, 10), RGB555( 8, 24, 18), RGB555( 8, 22, 26),
    RGB555(10, 16, 27), RGB555(14, 12, 27), RGB555(21, 10, 26),
    RGB555(26, 10, 20)
};

static const unsigned int g_orb_col[NUM_TILES] = {
    RGB555(31, 14, 14), RGB555(31, 22, 10), RGB555(31, 30, 10),
    RGB555(18, 31, 12), RGB555(10, 31, 22), RGB555(10, 30, 31),
    RGB555(14, 22, 31), RGB555(18, 16, 31), RGB555(27, 14, 31),
    RGB555(31, 14, 25)
};

static void Core0nIRQ_Handler(void *CallbackRef) {
    XGpio *GpioInstancePtr = (XGpio *)CallbackRef;
    g_fps_val = XGpio_DiscreteRead(GpioInstancePtr, 1);
    g_fps_ready = 1;
}

static int SetupInterruptSystem(XScuGic *IntcInstancePtr, XGpio *GpioInstancePtr) {
    int status;
    XScuGic_Config *IntcConfig = XScuGic_LookupConfig(INTC_DEVICE_ID);
    if (NULL == IntcConfig) return XST_FAILURE;

    status = XScuGic_CfgInitialize(IntcInstancePtr, IntcConfig, IntcConfig->CpuBaseAddress);
    if (status != XST_SUCCESS) return XST_FAILURE;

    XScuGic_SetPriorityTriggerType(IntcInstancePtr, CORE0NIRQ_INT_ID, 0xA0, 0x03);
    status = XScuGic_Connect(IntcInstancePtr, CORE0NIRQ_INT_ID,
                             (Xil_ExceptionHandler)Core0nIRQ_Handler,
                             (void *)GpioInstancePtr);
    if (status != XST_SUCCESS) return XST_FAILURE;
    XScuGic_Enable(IntcInstancePtr, CORE0NIRQ_INT_ID);

    Xil_ExceptionInit();
    Xil_ExceptionRegisterHandler(XIL_EXCEPTION_ID_INT,
                                 (Xil_ExceptionHandler)XScuGic_InterruptHandler,
                                 IntcInstancePtr);
    Xil_ExceptionEnable();
    return XST_SUCCESS;
}

static inline uint32_t triangle_wave(uint32_t phase, uint32_t span) {
    uint32_t period = span << 1;
    uint32_t p = phase % period;
    return (p <= span) ? p : (period - p);
}

static inline uint64_t ticks_to_us(uint64_t ticks) {
    return (ticks * 1000000ULL) / (uint64_t)COUNTS_PER_SECOND;
}

/* Scena mista pulita (triangoli sfondo -> griglia linee -> sfere in primo piano) */
static void RenderMixedFrame(uint32_t anim_step) {
    uint64_t tri_apex[NUM_TILES];
    uint64_t orb_x[NUM_TILES];

    for (int t = 0; t < NUM_TILES; t++) {
        uint32_t p = triangle_wave(anim_step + (uint32_t)t * 28u, X_SPAN);
        tri_apex[t] = (uint64_t)(X_LEFT + p);
        orb_x[t]    = (uint64_t)(X_RIGHT - p);
    }

    /* 1. Sfondo geometrico: 12 triangoli pieni per tile (EDGE_FILL_TOP_V2) */
    for (int k = 0; k < TRIS_PER_TILE; k++) {
        for (int t = 0; t < NUM_TILES; t++) {
            uint64_t y_top = (uint64_t)(t * TILE_HEIGHT + 1);
            uint64_t y_bot = (uint64_t)(t * TILE_HEIGHT + (TILE_HEIGHT - 2));
            DrawTriangleF((uint64_t)X_LEFT,  y_bot,
                          (uint64_t)X_RIGHT, y_bot,
                          tri_apex[t],       y_top,
                          g_tri_col[t], 0);
        }
    }

    /* 2. Strato vettoriale: 30 linee Bresenham per tile (LINE_ACC) */
    for (int k = 0; k < LINES_PER_TILE; k++) {
        uint64_t dy1 = (uint64_t)(2 + (k % 19));
        uint64_t dy2 = (uint64_t)(20 - (k % 19));
        for (int t = 0; t < NUM_TILES; t++) {
            uint64_t base_y = (uint64_t)(t * TILE_HEIGHT);
            DrawLine((uint64_t)X_LEFT,  base_y + dy1,
                     (uint64_t)X_RIGHT, base_y + dy2,
                     g_line_col[t], 0);
        }
    }

    /* 3. Primo piano: 40 passate di sfere piene r=10 per tile (F_CIRCLE_ACC) */
    for (int k = 0; k < CIRCLES_PER_TILE; k++) {
        for (int t = 0; t < NUM_TILES; t++) {
            uint64_t yc = (uint64_t)(t * TILE_HEIGHT + 11); /* Y in [24t+1..24t+21] */
            unsigned int col = (k == CIRCLES_PER_TILE - 1) ? RGB555(31, 31, 31) : g_orb_col[t];
            uint64_t rad = (k == CIRCLES_PER_TILE - 1) ? 3u : (uint64_t)ORB_RADIUS;
            uint64_t ox  = (k == CIRCLES_PER_TILE - 1) ? (orb_x[t] - 3u) : orb_x[t];
            uint64_t oy  = (k == CIRCLES_PER_TILE - 1) ? (yc - 3u) : yc;
            DrawCircleF(ox, oy, rad, col, 0);
        }
    }
}

int main(void) {
    init_platform();
    ps7_post_config();
    Xil_DCacheDisable();
    InitDMA();
    SetBackground(RGB555(1, 2, 3));
    SwapBuffers();

    if (XGpio_Initialize(&FpsGpio, XPAR_AXI_GPIO_0_DEVICE_ID) != XST_SUCCESS) {
        xil_printf("ERRORE: Inizializzazione AXI GPIO FPS fallita!\r\n");
    }
    XGpio_SetDataDirection(&FpsGpio, 1, 0xFFFF);

    if (SetupInterruptSystem(&InterruptController, &FpsGpio) != XST_SUCCESS) {
        xil_printf("ERRORE: Inizializzazione GIC IRQ 61 fallita!\r\n");
    }

    xil_printf("\r\n========================================================================\r\n");
    xil_printf(" spGPU BENCHMARK 3: MIXED SCENE (Triangles + Lines + Circles, 10x)\r\n");
    xil_printf(" Carico: %d prim/frame (120 Tri + 300 Lin + 400 Cir) | %u px/frame\r\n",
               TOTAL_PRIMS_FRAME, (unsigned int)PIXELS_PER_FRAME);
    xil_printf(" SW0=UP (LD0 ON): VSYNC 60Hz | SW0=DOWN (LD0 OFF): UNCAPPED MAX FPS\r\n");
    xil_printf(" WaitForVsync(): RIMOSSA (free-running con backpressure hardware)\r\n");
    xil_printf("========================================================================\r\n");

    uint32_t anim_step = 0;
    uint32_t sec_idx = 0;

    XTime win_start, t_frame_start, t_frame_end;
    uint32_t win_frames = 0;
    uint64_t win_frame_us_sum = 0;
    uint64_t win_frame_us_min = 0xFFFFFFFFULL;
    uint64_t win_frame_us_max = 0;

    uint32_t sum_secs = 0;
    uint64_t sum_hw_fps = 0;
    uint64_t sum_sw_frames = 0;
    uint64_t sum_elapsed_us = 0;

    XTime_GetTime(&win_start);

    while (1) {
        XTime_GetTime(&t_frame_start);
        RenderMixedFrame(anim_step++);
        SwapBuffers();
        XTime_GetTime(&t_frame_end);

        uint64_t f_us = ticks_to_us((uint64_t)(t_frame_end - t_frame_start));
        win_frames++;
        win_frame_us_sum += f_us;
        if (f_us < win_frame_us_min) win_frame_us_min = f_us;
        if (f_us > win_frame_us_max) win_frame_us_max = f_us;

        uint64_t win_us = ticks_to_us((uint64_t)(t_frame_end - win_start));
        int fallback_tick = (win_us >= 1050000ULL);

        if (g_fps_ready || fallback_tick) {
            u32 hw_fps = g_fps_ready ? g_fps_val : XGpio_DiscreteRead(&FpsGpio, 1);
            g_fps_ready = 0;
            sec_idx++;

            if (win_us == 0) win_us = 1;
            uint32_t fps_sw_x10 = (uint32_t)(((uint64_t)win_frames * 10000000ULL) / win_us);
            uint32_t avg_us = (win_frames > 0) ? (uint32_t)(win_frame_us_sum / win_frames) : 0;
            uint32_t min_us = (win_frames > 0) ? (uint32_t)win_frame_us_min : 0;
            uint32_t max_us = (win_frames > 0) ? (uint32_t)win_frame_us_max : 0;
            uint32_t prim_per_s = (uint32_t)(((uint64_t)win_frames * (uint64_t)TOTAL_PRIMS_FRAME * 1000000ULL) / win_us);
            uint32_t mpx_x10 = (uint32_t)(((uint64_t)win_frames * (uint64_t)PIXELS_PER_FRAME * 10ULL) / win_us);

            xil_printf("[B3-MIX t=%3us] FPS_HW:%3u | FPS_SW:%3u.%u | Frame:%3u.%02u ms (min %u.%02u / max %u.%02u) | %6u prm/s | %3u.%u Mpx/s\r\n",
                       (unsigned int)sec_idx,
                       (unsigned int)hw_fps,
                       (unsigned int)(fps_sw_x10 / 10u), (unsigned int)(fps_sw_x10 % 10u),
                       (unsigned int)(avg_us / 1000u), (unsigned int)((avg_us % 1000u) / 10u),
                       (unsigned int)(min_us / 1000u), (unsigned int)((min_us % 1000u) / 10u),
                       (unsigned int)(max_us / 1000u), (unsigned int)((max_us % 1000u) / 10u),
                       (unsigned int)prim_per_s,
                       (unsigned int)(mpx_x10 / 10u), (unsigned int)(mpx_x10 % 10u));

            if (sec_idx > 1) {
                sum_secs++;
                sum_hw_fps += hw_fps;
                sum_sw_frames += win_frames;
                sum_elapsed_us += win_us;

                if (sum_secs == SUMMARY_WINDOW_SEC) {
                    uint32_t avg_hw_x10  = (uint32_t)((sum_hw_fps * 10ULL) / sum_secs);
                    uint32_t avg_sw_x10  = (uint32_t)((sum_sw_frames * 10000000ULL) / sum_elapsed_us);
                    uint32_t avg_f_us    = (sum_sw_frames > 0) ? (uint32_t)(sum_elapsed_us / sum_sw_frames) : 0;
                    uint32_t avg_prm_s   = (uint32_t)((sum_sw_frames * (uint64_t)TOTAL_PRIMS_FRAME * 1000000ULL) / sum_elapsed_us);
                    uint32_t avg_mpx_x10 = (uint32_t)((sum_sw_frames * (uint64_t)PIXELS_PER_FRAME * 10ULL) / sum_elapsed_us);

                    xil_printf("------------------------------------------------------------------------\r\n");
                    xil_printf(" >>> 10s AVG [B3-MIX]: FPS_HW=%u.%u | FPS_SW=%u.%u | Frame=%u.%02u ms | %u prm/s | %u.%u Mpx/s\r\n",
                               (unsigned int)(avg_hw_x10 / 10u), (unsigned int)(avg_hw_x10 % 10u),
                               (unsigned int)(avg_sw_x10 / 10u), (unsigned int)(avg_sw_x10 % 10u),
                               (unsigned int)(avg_f_us / 1000u), (unsigned int)((avg_f_us % 1000u) / 10u),
                               (unsigned int)avg_prm_s,
                               (unsigned int)(avg_mpx_x10 / 10u), (unsigned int)(avg_mpx_x10 % 10u));
                    xil_printf("------------------------------------------------------------------------\r\n");

                    sum_secs = 0;
                    sum_hw_fps = 0;
                    sum_sw_frames = 0;
                    sum_elapsed_us = 0;
                }
            }

            win_start = t_frame_end;
            win_frames = 0;
            win_frame_us_sum = 0;
            win_frame_us_min = 0xFFFFFFFFULL;
            win_frame_us_max = 0;
        }
    }

    cleanup_platform();
    return 0;
}
