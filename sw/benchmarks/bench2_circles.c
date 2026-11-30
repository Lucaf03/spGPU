/*
 * ============================================================================
 * spGPU Benchmark 2: Filled Circles & 5x Band-Parallelism Benchmark
 * ============================================================================
 * Target:      Xilinx Zynq-7000 (PYNQ-Z1) - Bare-metal C (Vitis)
 * Dipendenze:  sp_lib.h (con StartDMATransfer fix), BSP Xilinx (XScuGic, XGpio, XTime)
 *
 * Controllo VSYNC hardware (spGPU3):
 *   - SW0 = UP   (LD0 ON)  -> VSYNC attivo (tetto 60 FPS, zero tearing)
 *   - SW0 = DOWN (LD0 OFF) -> VSYNC disabilitato (FPS massimi reali uncapped)
 *   NOTA: WaitForVsync() rimossa per misurare gli FPS reali con SW0=DOWN.
 *
 * Carico per frame:
 *   5 corsie disgiunte da 2 tile (48 px/corsia), 2 sfere lucide 3D per corsia
 *   (10 sfere totali, raggio r = 23 px => 2.064 cicli/cerchio in F_CIRCLE_ACC).
 *   PASSES_PER_SPHERE = 200 => 2.000 cerchi r=23 + 30 cerchi shading 3D = 2.030 cerchi/frame
 *   (~3.34 Mpixel pieni/frame). Parallelismo reale 5x sulle 5 coppie di core.
 *   Atteso (SW0=DOWN, uncapped): 10-Core ~85-100 FPS (~10-12 ms) | 1-Core ~22-24 FPS (~42 ms)
 *   Atteso (SW0=UP,   VSYNC ON): 10-Core 60 FPS (16.8 ms)        | 1-Core ~20 FPS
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
#define NUM_BANDS           5
#define BAND_HEIGHT         48
#define CIRCLE_RADIUS       23
#define CIRCLE_X_MIN        24
#define CIRCLE_X_MAX        295
#define CIRCLE_SPAN_X       (CIRCLE_X_MAX - CIRCLE_X_MIN)

/* 200 passate x 2 sfere x 5 corsie = 2.000 cerchi r=23 + 30 shading = 2.030 cerchi/frame */
#define PASSES_PER_SPHERE   200
#define TOTAL_CIRCLES_FRAME ((PASSES_PER_SPHERE * 2 * NUM_BANDS) + (3 * 2 * NUM_BANDS))
/* Area cerchio pi*23^2 ~ 1662 px -> 2000*1662 + 10*(1018+380+50) ~ 3.338.480 px/frame */
#define PIXELS_PER_FRAME    3338480u

#define SUMMARY_WINDOW_SEC  10

#define INTC_DEVICE_ID      XPAR_SCUGIC_0_DEVICE_ID
#define CORE0NIRQ_INT_ID    61

#define RGB555(r5, g5, b5) \
    ((unsigned int)((((r5) & 0x1F) << 10) | (((g5) & 0x1F) << 5) | ((b5) & 0x1F)))

static XScuGic InterruptController;
static XGpio FpsGpio;

static volatile int g_fps_ready = 0;
static volatile u32 g_fps_val = 0;

static const unsigned int g_col_dark[NUM_BANDS] = {
    RGB555(18,  2,  2), RGB555( 2, 16,  4), RGB555( 2, 15, 18),
    RGB555( 3,  6, 20), RGB555(17,  3, 18)
};

static const unsigned int g_col_mid[NUM_BANDS] = {
    RGB555(28,  6,  6), RGB555( 6, 26,  9), RGB555( 6, 25, 28),
    RGB555( 8, 13, 30), RGB555(27,  8, 28)
};

static const unsigned int g_col_light[NUM_BANDS] = {
    RGB555(31, 16, 16), RGB555(15, 31, 18), RGB555(16, 30, 31),
    RGB555(17, 22, 31), RGB555(31, 18, 31)
};

static const unsigned int g_col_specular = RGB555(31, 31, 31);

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

static inline void DrawSphereShading(uint64_t xc, uint64_t yc, int band) {
    DrawCircleF(xc - 2, yc - 2, 18, g_col_mid[band],   0);
    DrawCircleF(xc - 4, yc - 4, 11, g_col_light[band], 0);
    DrawCircleF(xc - 7, yc - 7,  4, g_col_specular,    0);
}

static void RenderCirclesFrame(uint32_t anim_step) {
    static const uint64_t band_yc[NUM_BANDS] = {
        0 * BAND_HEIGHT + CIRCLE_RADIUS,
        1 * BAND_HEIGHT + CIRCLE_RADIUS,
        2 * BAND_HEIGHT + CIRCLE_RADIUS,
        3 * BAND_HEIGHT + CIRCLE_RADIUS,
        4 * BAND_HEIGHT + CIRCLE_RADIUS
    };

    uint64_t xc_a[NUM_BANDS];
    uint64_t xc_b[NUM_BANDS];

    for (int band = 0; band < NUM_BANDS; band++) {
        uint32_t pos = triangle_wave(anim_step + (uint32_t)band * 54u, CIRCLE_SPAN_X);
        xc_a[band] = (uint64_t)(CIRCLE_X_MIN + pos);
        xc_b[band] = (uint64_t)(CIRCLE_X_MAX - pos);
    }

    for (int pass = 0; pass < PASSES_PER_SPHERE; pass++) {
        for (int band = 0; band < NUM_BANDS; band++) {
            DrawCircleF(xc_a[band], band_yc[band], (uint64_t)CIRCLE_RADIUS, g_col_dark[band], 0);
        }
        for (int band = 0; band < NUM_BANDS; band++) {
            DrawCircleF(xc_b[band], band_yc[band], (uint64_t)CIRCLE_RADIUS, g_col_dark[band], 0);
        }
    }

    for (int band = 0; band < NUM_BANDS; band++) {
        DrawSphereShading(xc_a[band], band_yc[band], band);
    }
    for (int band = 0; band < NUM_BANDS; band++) {
        DrawSphereShading(xc_b[band], band_yc[band], band);
    }
}

int main(void) {
    init_platform();
    ps7_post_config();
    Xil_DCacheDisable();
    InitDMA();
    SetBackground(RGB555(1, 1, 3));
    SwapBuffers();

    if (XGpio_Initialize(&FpsGpio, XPAR_AXI_GPIO_0_DEVICE_ID) != XST_SUCCESS) {
        xil_printf("ERRORE: Inizializzazione AXI GPIO FPS fallita!\r\n");
    }
    XGpio_SetDataDirection(&FpsGpio, 1, 0xFFFF);

    if (SetupInterruptSystem(&InterruptController, &FpsGpio) != XST_SUCCESS) {
        xil_printf("ERRORE: Inizializzazione GIC IRQ 61 fallita!\r\n");
    }

    xil_printf("\r\n========================================================================\r\n");
    xil_printf(" spGPU BENCHMARK 2: FILLED CIRCLES (5x Band-Parallelism Test)\r\n");
    xil_printf(" Carico: %d cerchi/frame (2000 r=%d + 30 shading) | %u px/frame\r\n",
               TOTAL_CIRCLES_FRAME, CIRCLE_RADIUS, (unsigned int)PIXELS_PER_FRAME);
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
        RenderCirclesFrame(anim_step++);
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
            uint32_t cir_per_s = (uint32_t)(((uint64_t)win_frames * (uint64_t)TOTAL_CIRCLES_FRAME * 1000000ULL) / win_us);
            uint32_t mpx_x10 = (uint32_t)(((uint64_t)win_frames * (uint64_t)PIXELS_PER_FRAME * 10ULL) / win_us);

            xil_printf("[B2-CIR t=%3us] FPS_HW:%3u | FPS_SW:%3u.%u | Frame:%3u.%02u ms (min %u.%02u / max %u.%02u) | %6u cir/s | %3u.%u Mpx/s\r\n",
                       (unsigned int)sec_idx,
                       (unsigned int)hw_fps,
                       (unsigned int)(fps_sw_x10 / 10u), (unsigned int)(fps_sw_x10 % 10u),
                       (unsigned int)(avg_us / 1000u), (unsigned int)((avg_us % 1000u) / 10u),
                       (unsigned int)(min_us / 1000u), (unsigned int)((min_us % 1000u) / 10u),
                       (unsigned int)(max_us / 1000u), (unsigned int)((max_us % 1000u) / 10u),
                       (unsigned int)cir_per_s,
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
                    uint32_t avg_cir_s   = (uint32_t)((sum_sw_frames * (uint64_t)TOTAL_CIRCLES_FRAME * 1000000ULL) / sum_elapsed_us);
                    uint32_t avg_mpx_x10 = (uint32_t)((sum_sw_frames * (uint64_t)PIXELS_PER_FRAME * 10ULL) / sum_elapsed_us);

                    xil_printf("------------------------------------------------------------------------\r\n");
                    xil_printf(" >>> 10s AVG [B2-CIR]: FPS_HW=%u.%u | FPS_SW=%u.%u | Frame=%u.%02u ms | %u cir/s | %u.%u Mpx/s\r\n",
                               (unsigned int)(avg_hw_x10 / 10u), (unsigned int)(avg_hw_x10 % 10u),
                               (unsigned int)(avg_sw_x10 / 10u), (unsigned int)(avg_sw_x10 % 10u),
                               (unsigned int)(avg_f_us / 1000u), (unsigned int)((avg_f_us % 1000u) / 10u),
                               (unsigned int)avg_cir_s,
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
