/*
 * ============================================================================
 * spGPU Benchmark 1: Filled Triangles Fill-Rate & 10x Tiling Benchmark
 * ============================================================================
 * Target:      Xilinx Zynq-7000 (PYNQ-Z1) - Bare-metal C (Vitis)
 * Dipendenze:  sp_lib.h (con DrawTriangleF 9-bit e StartDMATransfer fix),
 *              BSP Xilinx (XScuGic, XGpio, XTime)
 *
 * Controllo VSYNC hardware (spGPU3):
 *   - SW0 = UP   (LD0 ON)  -> VSYNC attivo (tetto 60 FPS, zero tearing)
 *   - SW0 = DOWN (LD0 OFF) -> VSYNC disabilitato (FPS massimi reali uncapped)
 *   NOTA: WaitForVsync() e' stata rimossa intenzionalmente! Con SW0=UP il
 *         frame pacing e' garantito dalla backpressure hardware; con SW0=DOWN
 *         la GPU gira alla massima velocita' reale per confrontare 10-core vs 1-core.
 *
 * Metodologia oggettiva di misura:
 *   - FPS_HW:   swap/s reali letti da spANALYZER (IRQ 61 ogni 1.000000 s, con
 *               fallback polling GPIO a 1 s per piena compatibilita' single-core).
 *   - FPS_SW:   framerate continuo misurato con ARM Global Timer (XTime, 325 MHz).
 *   - Frame ms: tempo medio/min/max di frame in millisecondi (risoluzione 0.01 ms).
 *   - Throughput: Triangoli/s e Fill-Rate effettivo in Megapixel/s (Mpx/s).
 *   - Ogni 10 secondi (dopo 1 s di warm-up) stampa una tabella riassuntiva media.
 *
 * Carico per frame:
 *   20 triangoli pieni/tile x 10 tile = 200 triangoli/frame (bbox 300x22 px,
 *   area riempita 3.300 px/tri -> 660.000 px riempiti / 1.320.000 px bbox).
 *   Solo 400 trasferimenti DMA/frame => ~99% GPU-bound, parallelismo ~10x!
 *   Atteso (SW0=DOWN, uncapped): 10-Core ~90 FPS (~11 ms) | 1-Core ~9.3 FPS (~107 ms)
 *   Atteso (SW0=UP,   VSYNC ON): 10-Core  60 FPS (16.8 ms)| 1-Core ~8-9 FPS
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

/* Parametri schermo e tiling hardware */
#define SCREEN_WIDTH       320
#define SCREEN_HEIGHT      240
#define NUM_TILES          10
#define TILE_HEIGHT        24

/* Parametri del carico (facilmente scalabili) */
#define TRIS_PER_TILE      20
#define TOTAL_TRIS_FRAME   (TRIS_PER_TILE * NUM_TILES)   /* 200 triangoli/frame */
#define TRI_X_LEFT         10
#define TRI_X_RIGHT        309                           /* larghezza 300 px */
#define TRI_SPAN_X         (TRI_X_RIGHT - TRI_X_LEFT)
#define PIXELS_PER_TRI     3300u                         /* (300 * 22) / 2 */
#define PIXELS_PER_FRAME   (TOTAL_TRIS_FRAME * PIXELS_PER_TRI) /* 660.000 px */

/* Finestra di media oggettiva (in secondi, escluso il 1o secondo di warm-up) */
#define SUMMARY_WINDOW_SEC 10

/* Interrupt GIC: solo IRQ 61 (spANALYZER 1 Hz). IRQ 62 VSYNC non serve piu'! */
#define INTC_DEVICE_ID     XPAR_SCUGIC_0_DEVICE_ID
#define CORE0NIRQ_INT_ID   61

/* Macro colore RGB555 (componenti 0..31) */
#define RGB555(r5, g5, b5) \
    ((unsigned int)((((r5) & 0x1F) << 10) | (((g5) & 0x1F) << 5) | ((b5) & 0x1F)))

static XScuGic InterruptController;
static XGpio FpsGpio;

static volatile int g_fps_ready = 0;
static volatile u32 g_fps_val = 0;

/* Colori fissi per ciascuna delle 10 tile (nessun lampeggio) */
static const unsigned int g_tile_bg_color[NUM_TILES] = {
    RGB555(16,  4,  4),  RGB555(18,  9,  3),  RGB555(18, 16,  3),
    RGB555( 9, 16,  4),  RGB555( 3, 16,  9),  RGB555( 3, 15, 17),
    RGB555( 4,  9, 19),  RGB555( 6,  5, 19),  RGB555(13,  4, 18),
    RGB555(18,  4, 13)
};

static const unsigned int g_tile_fg_color[NUM_TILES] = {
    RGB555(30,  9,  9),  RGB555(31, 18,  6),  RGB555(30, 28,  7),
    RGB555(16, 29,  8),  RGB555( 6, 29, 17),  RGB555( 6, 28, 30),
    RGB555( 8, 18, 31),  RGB555(12, 11, 31),  RGB555(23,  9, 30),
    RGB555(31,  9, 22)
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

/* Disegna 200 triangoli pieni (20/tile) in round-robin sulle 10 tile */
static void RenderTrianglesFrame(uint32_t anim_step) {
    uint64_t x_apex_fwd[NUM_TILES];
    uint64_t x_apex_rev[NUM_TILES];

    for (int tile = 0; tile < NUM_TILES; tile++) {
        uint32_t offset = triangle_wave(anim_step + (uint32_t)tile * 30u, TRI_SPAN_X);
        x_apex_fwd[tile] = (uint64_t)(TRI_X_LEFT + offset);
        x_apex_rev[tile] = (uint64_t)(TRI_X_RIGHT - offset);
    }

    for (int layer = 0; layer < TRIS_PER_TILE; layer++) {
        for (int tile = 0; tile < NUM_TILES; tile++) {
            uint64_t y_top = (uint64_t)(tile * TILE_HEIGHT + 1);
            uint64_t y_bot = (uint64_t)(tile * TILE_HEIGHT + (TILE_HEIGHT - 2));

            if (layer < TRIS_PER_TILE - 1) {
                DrawTriangleF((uint64_t)TRI_X_LEFT,  y_top,
                              (uint64_t)TRI_X_RIGHT, y_top,
                              x_apex_rev[tile],      y_bot,
                              g_tile_bg_color[tile], 0);
            } else {
                DrawTriangleF((uint64_t)TRI_X_LEFT,  y_bot,
                              (uint64_t)TRI_X_RIGHT, y_bot,
                              x_apex_fwd[tile],      y_top,
                              g_tile_fg_color[tile], 0);
            }
        }
    }
}

int main(void) {
    init_platform();
    ps7_post_config();
    Xil_DCacheDisable();
    InitDMA();
    SetBackground(RGB555(1, 2, 4));
    SwapBuffers();

    if (XGpio_Initialize(&FpsGpio, XPAR_AXI_GPIO_0_DEVICE_ID) != XST_SUCCESS) {
        xil_printf("ERRORE: Inizializzazione AXI GPIO FPS fallita!\r\n");
    }
    XGpio_SetDataDirection(&FpsGpio, 1, 0xFFFF);

    if (SetupInterruptSystem(&InterruptController, &FpsGpio) != XST_SUCCESS) {
        xil_printf("ERRORE: Inizializzazione GIC IRQ 61 fallita!\r\n");
    }

    xil_printf("\r\n========================================================================\r\n");
    xil_printf(" spGPU BENCHMARK 1: FILLED TRIANGLES (10x Tiling Fill-Rate Test)\r\n");
    xil_printf(" Carico: %d triangoli/frame (%d/tile, bbox 300x22) | %u px/frame\r\n",
               TOTAL_TRIS_FRAME, TRIS_PER_TILE, (unsigned int)PIXELS_PER_FRAME);
    xil_printf(" SW0=UP (LD0 ON): VSYNC 60Hz | SW0=DOWN (LD0 OFF): UNCAPPED MAX FPS\r\n");
    xil_printf(" WaitForVsync(): RIMOSSA (free-running con backpressure hardware)\r\n");
    xil_printf("========================================================================\r\n");

    uint32_t anim_step = 0;
    uint32_t sec_idx = 0;

    /* Metriche finestra 1 secondo */
    XTime win_start, t_frame_start, t_frame_end;
    uint32_t win_frames = 0;
    uint64_t win_frame_us_sum = 0;
    uint64_t win_frame_us_min = 0xFFFFFFFFULL;
    uint64_t win_frame_us_max = 0;

    /* Accumulatori media oggettiva su 10 secondi (escluso warm-up) */
    uint32_t sum_secs = 0;
    uint64_t sum_hw_fps = 0;
    uint64_t sum_sw_frames = 0;
    uint64_t sum_elapsed_us = 0;

    XTime_GetTime(&win_start);

    while (1) {
        XTime_GetTime(&t_frame_start);
        RenderTrianglesFrame(anim_step++);
        SwapBuffers();
        XTime_GetTime(&t_frame_end);

        uint64_t f_us = ticks_to_us((uint64_t)(t_frame_end - t_frame_start));
        win_frames++;
        win_frame_us_sum += f_us;
        if (f_us < win_frame_us_min) win_frame_us_min = f_us;
        if (f_us > win_frame_us_max) win_frame_us_max = f_us;

        uint64_t win_us = ticks_to_us((uint64_t)(t_frame_end - win_start));
        int fallback_tick = (win_us >= 1050000ULL); /* fallback se IRQ 61 non cablato */

        if (g_fps_ready || fallback_tick) {
            u32 hw_fps = g_fps_ready ? g_fps_val : XGpio_DiscreteRead(&FpsGpio, 1);
            g_fps_ready = 0;
            sec_idx++;

            if (win_us == 0) win_us = 1;
            uint32_t fps_sw_x10 = (uint32_t)(((uint64_t)win_frames * 10000000ULL) / win_us);
            uint32_t avg_us = (win_frames > 0) ? (uint32_t)(win_frame_us_sum / win_frames) : 0;
            uint32_t min_us = (win_frames > 0) ? (uint32_t)win_frame_us_min : 0;
            uint32_t max_us = (win_frames > 0) ? (uint32_t)win_frame_us_max : 0;
            uint32_t tri_per_s = (uint32_t)(((uint64_t)win_frames * (uint64_t)TOTAL_TRIS_FRAME * 1000000ULL) / win_us);
            uint32_t mpx_x10 = (uint32_t)(((uint64_t)win_frames * (uint64_t)PIXELS_PER_FRAME * 10ULL) / win_us);

            xil_printf("[B1-TRI t=%3us] FPS_HW:%3u | FPS_SW:%3u.%u | Frame:%3u.%02u ms (min %u.%02u / max %u.%02u) | %6u tri/s | %3u.%u Mpx/s\r\n",
                       (unsigned int)sec_idx,
                       (unsigned int)hw_fps,
                       (unsigned int)(fps_sw_x10 / 10u), (unsigned int)(fps_sw_x10 % 10u),
                       (unsigned int)(avg_us / 1000u), (unsigned int)((avg_us % 1000u) / 10u),
                       (unsigned int)(min_us / 1000u), (unsigned int)((min_us % 1000u) / 10u),
                       (unsigned int)(max_us / 1000u), (unsigned int)((max_us % 1000u) / 10u),
                       (unsigned int)tri_per_s,
                       (unsigned int)(mpx_x10 / 10u), (unsigned int)(mpx_x10 % 10u));

            /* Salta il 1o secondo (warm-up) e accumula finestre da 10s */
            if (sec_idx > 1) {
                sum_secs++;
                sum_hw_fps += hw_fps;
                sum_sw_frames += win_frames;
                sum_elapsed_us += win_us;

                if (sum_secs == SUMMARY_WINDOW_SEC) {
                    uint32_t avg_hw_x10 = (uint32_t)((sum_hw_fps * 10ULL) / sum_secs);
                    uint32_t avg_sw_x10 = (uint32_t)((sum_sw_frames * 10000000ULL) / sum_elapsed_us);
                    uint32_t avg_f_us   = (sum_sw_frames > 0) ? (uint32_t)(sum_elapsed_us / sum_sw_frames) : 0;
                    uint32_t avg_tri_s  = (uint32_t)((sum_sw_frames * (uint64_t)TOTAL_TRIS_FRAME * 1000000ULL) / sum_elapsed_us);
                    uint32_t avg_mpx_x10 = (uint32_t)((sum_sw_frames * (uint64_t)PIXELS_PER_FRAME * 10ULL) / sum_elapsed_us);

                    xil_printf("------------------------------------------------------------------------\r\n");
                    xil_printf(" >>> 10s AVG [B1-TRI]: FPS_HW=%u.%u | FPS_SW=%u.%u | Frame=%u.%02u ms | %u tri/s | %u.%u Mpx/s\r\n",
                               (unsigned int)(avg_hw_x10 / 10u), (unsigned int)(avg_hw_x10 % 10u),
                               (unsigned int)(avg_sw_x10 / 10u), (unsigned int)(avg_sw_x10 % 10u),
                               (unsigned int)(avg_f_us / 1000u), (unsigned int)((avg_f_us % 1000u) / 10u),
                               (unsigned int)avg_tri_s,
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
