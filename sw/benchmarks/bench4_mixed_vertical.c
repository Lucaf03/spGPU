/*
 * ============================================================================
 * spGPU Benchmark 4: Mixed Vertical Scene (Non-Tile-Optimized Twin of Bench 3)
 * ============================================================================
 * Target:      Xilinx Zynq-7000 (PYNQ-Z1) - Bare-metal C (Vitis)
 * Dipendenze:  sp_lib.h (con DrawTriangleF 9-bit e StartDMATransfer fix),
 *              BSP Xilinx (XScuGic, XGpio, XTime)
 *
 * Scopo del test:
 *   Versione ruotata di 90 gradi (colonne verticali anziche' strisce orizzontali)
 *   di bench3_mixed_scene.c, con lo STESSO numero di primitive (820/frame) e la
 *   STESSA area di bounding-box dei triangoli (30x220 = 6.600 px vs 300x22 = 6.600 px).
 *   Poiche' ogni colonna verticale attraversa tutte e 10 le tile orizzontali del
 *   multicore (Y in [10..229]), lo scheduler e' costretto a inviare ogni triangolo
 *   e ogni linea a tutti i 10 core contemporaneamente: misura il comportamento del
 *   multicore rispetto al single-core su codice NON ottimizzato per il tiling!
 *
 * Controllo VSYNC hardware:
 *   - SW0 = UP   (LD0 ON)  -> VSYNC attivo (tetto 60 FPS, zero tearing)
 *   - SW0 = DOWN (LD0 OFF) -> VSYNC disabilitato (FPS massimi reali uncapped)
 *
 * Composizione del carico per frame (10 colonne verticali da 32 px):
 *   Ogni colonna (c = 0..9, larghezza utile 30 px, altezza 220 px):
 *     - 12 triangoli pieni verticali 30x220 px (EDGE_FILL_TOP_V2, bbox 6.600 px)
 *     - 30 linee verticali/diagonali 220 px    (LINE_ACC)
 *     - 40 sfere piene r=10 px in movimento Y  (F_CIRCLE_ACC)
 *   Totale: 820 primitive/frame (120 Tri + 300 Lin + 400 Cir = ~587.600 px/frame).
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
#define NUM_COLS            10
#define COL_WIDTH           32    /* 320 / 10 = 32 px per colonna verticale */

/* Stessa composizione esatta di bench3_mixed_scene.c, ma disposta in verticale */
#define TRIS_PER_COL        12
#define CIRCLES_PER_COL     40
#define LINES_PER_COL       30
#define TOTAL_PRIMS_FRAME   ((TRIS_PER_COL + CIRCLES_PER_COL + LINES_PER_COL) * NUM_COLS) /* 820 */
/* Pixel stimati/frame: 120*(30*220/2) + 400*314 + 300*220 = 396000 + 125600 + 66000 = 587.600 px */
#define PIXELS_PER_FRAME    587600u

#define Y_TOP               10
#define Y_BOT               229   /* altezza 220 px -> attraversa tutte e 10 le tile! */
#define Y_SPAN              (Y_BOT - Y_TOP)
#define ORB_RADIUS          10
#define ORB_Y_MIN           (Y_TOP + ORB_RADIUS)
#define ORB_Y_MAX           (Y_BOT - ORB_RADIUS)
#define ORB_Y_SPAN          (ORB_Y_MAX - ORB_Y_MIN)

#define SUMMARY_WINDOW_SEC  10

#define INTC_DEVICE_ID      XPAR_SCUGIC_0_DEVICE_ID
#define CORE0NIRQ_INT_ID    61

#define RGB555(r5, g5, b5) \
    ((unsigned int)((((r5) & 0x1F) << 10) | (((g5) & 0x1F) << 5) | ((b5) & 0x1F)))

static XScuGic InterruptController;
static XGpio FpsGpio;

static volatile int g_fps_ready = 0;
static volatile u32 g_fps_val = 0;

/* Stessa palette di bench3, ora applicata alle 10 colonne verticali */
static const unsigned int g_tri_col[NUM_COLS] = {
    RGB555(14,  4,  6), RGB555(16,  8,  3), RGB555(15, 14,  3),
    RGB555( 7, 15,  5), RGB555( 3, 14, 10), RGB555( 3, 12, 16),
    RGB555( 4,  8, 17), RGB555( 7,  5, 17), RGB555(12,  4, 16),
    RGB555(16,  4, 11)
};

static const unsigned int g_line_col[NUM_COLS] = {
    RGB555(24, 10, 12), RGB555(26, 16,  8), RGB555(25, 24,  8),
    RGB555(14, 25, 10), RGB555( 8, 24, 18), RGB555( 8, 22, 26),
    RGB555(10, 16, 27), RGB555(14, 12, 27), RGB555(21, 10, 26),
    RGB555(26, 10, 20)
};

static const unsigned int g_orb_col[NUM_COLS] = {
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

/* Scena mista VERTICALE: 10 colonne da 32 px che attraversano tutte e 10 le tile */
static void RenderMixedVerticalFrame(uint32_t anim_step) {
    int64_t tri_apex_y[NUM_COLS];
    int64_t orb_y[NUM_COLS];

    for (int c = 0; c < NUM_COLS; c++) {
        uint32_t p_tri = triangle_wave(anim_step + (uint32_t)c * 24u, Y_SPAN);
        uint32_t p_orb = triangle_wave(anim_step + (uint32_t)c * 24u, ORB_Y_SPAN);
        tri_apex_y[c] = (int64_t)(Y_TOP + p_tri);
        orb_y[c]      = (int64_t)(ORB_Y_MAX - p_orb);
    }

    /* 1. Sfondo geometrico: 12 triangoli pieni verticali per colonna (bbox 30x220 = 6.600 px) */
    for (int k = 0; k < TRIS_PER_COL; k++) {
        for (int c = 0; c < NUM_COLS; c++) {
            int64_t x_left  = (int64_t)(c * COL_WIDTH + 1);
            int64_t x_right = (int64_t)(c * COL_WIDTH + 30); /* larghezza 30 px */
            DrawTriangleF(x_left,  (int64_t)Y_TOP,
                          x_left,  (int64_t)Y_BOT,
                          x_right, tri_apex_y[c],
                          g_tri_col[c], 0);
        }
    }

    /* 2. Strato vettoriale: 30 linee verticali/diagonali per colonna (lunghezza ~220 px) */
    for (int k = 0; k < LINES_PER_COL; k++) {
        int64_t dx1 = (int64_t)(2 + (k % 27));
        int64_t dx2 = (int64_t)(29 - (k % 27));
        for (int c = 0; c < NUM_COLS; c++) {
            int64_t base_x = (int64_t)(c * COL_WIDTH);
            DrawLine(base_x + dx1, (int64_t)Y_TOP,
                     base_x + dx2, (int64_t)Y_BOT,
                     g_line_col[c], 0);
        }
    }

    /* 3. Primo piano: 40 passate di sfere piene r=10 in movimento verticale per colonna */
    for (int k = 0; k < CIRCLES_PER_COL; k++) {
        for (int c = 0; c < NUM_COLS; c++) {
            int64_t xc = (int64_t)(c * COL_WIDTH + 15);
            unsigned int col = (k == CIRCLES_PER_COL - 1) ? RGB555(31, 31, 31) : g_orb_col[c];
            int64_t rad = (k == CIRCLES_PER_COL - 1) ? 3 : (int64_t)ORB_RADIUS;
            int64_t ox  = (k == CIRCLES_PER_COL - 1) ? (xc - 3) : xc;
            int64_t oy  = (k == CIRCLES_PER_COL - 1) ? (orb_y[c] - 3) : orb_y[c];
            DrawCircleF(ox, oy, rad, col, 0);
        }
    }
}

int main(void) {
    init_platform();
    ps7_post_config();
    Xil_DCacheDisable();
    InitDMA();
    SetBackground(RGB555(3, 1, 2));
    SwapBuffers();

    if (XGpio_Initialize(&FpsGpio, XPAR_AXI_GPIO_0_DEVICE_ID) != XST_SUCCESS) {
        xil_printf("ERRORE: Inizializzazione AXI GPIO FPS fallita!\r\n");
    }
    XGpio_SetDataDirection(&FpsGpio, 1, 0xFFFF);

    if (SetupInterruptSystem(&InterruptController, &FpsGpio) != XST_SUCCESS) {
        xil_printf("ERRORE: Inizializzazione GIC IRQ 61 fallita!\r\n");
    }

    xil_printf("\r\n========================================================================\r\n");
    xil_printf(" spGPU BENCHMARK 4: MIXED VERTICAL (Non-Tile-Optimized Twin of Bench 3)\r\n");
    xil_printf(" Carico: %d prim/frame (120 Tri 30x220 + 300 Lin + 400 Cir) | %u px/frame\r\n",
               TOTAL_PRIMS_FRAME, (unsigned int)PIXELS_PER_FRAME);
    xil_printf(" Colonne verticali: attraversano TUTTE le 10 tile (worst-case tiling!)\r\n");
    xil_printf(" SW0=UP (LD0 ON): VSYNC 60Hz | SW0=DOWN (LD0 OFF): UNCAPPED MAX FPS\r\n");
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
        RenderMixedVerticalFrame(anim_step++);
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
            uint32_t avg_us     = (win_frames > 0) ? (uint32_t)(win_frame_us_sum / win_frames) : 0;
            uint32_t min_us     = (win_frames > 0) ? (uint32_t)win_frame_us_min : 0;
            uint32_t max_us     = (win_frames > 0) ? (uint32_t)win_frame_us_max : 0;
            uint32_t prim_per_s = (uint32_t)(((uint64_t)win_frames * (uint64_t)TOTAL_PRIMS_FRAME * 1000000ULL) / win_us);
            uint32_t mpx_x10    = (uint32_t)(((uint64_t)win_frames * (uint64_t)PIXELS_PER_FRAME * 10ULL) / win_us);

            xil_printf("[B4-VRT t=%3us] FPS_HW:%3u | FPS_SW:%3u.%u | Frame:%3u.%02u ms (min %u.%02u / max %u.%02u) | %6u prm/s | %3u.%u Mpx/s\r\n",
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
                    xil_printf(" >>> 10s AVG [B4-VRT]: FPS_HW=%u.%u | FPS_SW=%u.%u | Frame=%u.%02u ms | %u prm/s | %u.%u Mpx/s\r\n",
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
