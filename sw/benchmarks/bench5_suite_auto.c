/*
 * ============================================================================
 * spGPU Benchmark 5: Automated Rotating Multi-Workload Stress Suite
 * ============================================================================
 * Target:      Xilinx Zynq-7000 (PYNQ-Z1) - Bare-metal C (Vitis)
 * Dipendenze:  sp_lib.h (con StartDMATransfer fix), BSP Xilinx (XScuGic, XGpio, XTime)
 *
 * Funzionamento:
 *   Esegue automaticamente 6 benchmark NUOVI e completamente diversi in sequenza,
 *   cambiando scena ogni BENCH_DURATION_SEC secondi (default: 10 s, configurabile
 *   sotto). Al termine di ogni fase stampa la media oggettiva (escluso il 1o
 *   secondo di warm-up/transizione), e al termine di ogni ciclo completo di 6 scene
 *   stampa una tabella riassuntiva comparativa su UART prima di ricominciare!
 *
 * Controllo VSYNC hardware (valido sia su Multicore spGPU3 sia su Single-Core spGPUs):
 *   - SW0 = UP   (LD0 ON)  -> VSYNC attivo (tetto 60 FPS, zero tearing)
 *   - SW0 = DOWN (LD0 OFF) -> VSYNC disabilitato (FPS massimi reali uncapped)
 *
 * Le 6 scene inedite (scala calibrata sotto 1023 FPS, animazioni leggibili):
 *   1. S1-STARFIELD : Warp starfield (480 DrawPixel + 180 linee + HUD) -> DMA/Issue-bound (~300-450 FPS)
 *   2. S2-RADAR     : 600 CIRCLE_ACC vuoti + 480 raggi LINE_ACC        -> Vector perimeter (~160-220 FPS)
 *   3. S3-ZDEPTH    : Nastri 3D intrecciati con Z=2..13 vs colonne Z=7 -> Z-Buffer BRAM    (~120-160 FPS)
 *   4. S4-KALEIDO   : Mosaico 10x tile-local (320 triangoli)           -> 10-core speedup  (~75-90 vs ~8 FPS)
 *   5. S5-SOLAR     : Sistema solare a sfere giganti (r=20..72)        -> Heavy F_CIRCLE   (~30-45 FPS)
 *   6. S6-MEGATRI   : 36 triangoli giganti full-screen (bbox ~60k px)  -> Worst-case Tri   (~10-12 FPS)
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

/* ============================================================================
 * PARAMETRI CONFIGURABILI DALL'UTENTE
 * ============================================================================ */
#define BENCH_DURATION_SEC   10u   /* Secondi per ciascun benchmark prima del cambio */
#define WARMUP_SEC            1u   /* Secondi iniziali esclusi dalla media di fase */

#define SCREEN_WIDTH        320
#define SCREEN_HEIGHT       240
#define NUM_TILES            10
#define TILE_HEIGHT          24

#define INTC_DEVICE_ID      XPAR_SCUGIC_0_DEVICE_ID
#define CORE0NIRQ_INT_ID    61

#define RGB555(r5, g5, b5) \
    ((unsigned int)((((r5) & 0x1F) << 10) | (((g5) & 0x1F) << 5) | ((b5) & 0x1F)))

static XScuGic InterruptController;
static XGpio FpsGpio;

static volatile int g_fps_ready = 0;
static volatile u32 g_fps_val = 0;

/* Tabella seno a 64 campioni in virgola fissa [-127 .. +127] (nessuna dipendenza da libm) */
static const int16_t g_sin64[64] = {
       0,   12,   25,   37,   49,   60,   71,   81,
      90,   98,  106,  112,  117,  122,  125,  126,
     127,  126,  125,  122,  117,  112,  106,   98,
      90,   81,   71,   60,   49,   37,   25,   12,
       0,  -12,  -25,  -37,  -49,  -60,  -71,  -81,
     -90,  -98, -106, -112, -117, -122, -125, -126,
    -127, -126, -125, -122, -117, -112, -106,  -98,
     -90,  -81,  -71,  -60,  -49,  -37,  -25,  -12
};

static inline int16_t fast_sin(uint32_t a) { return g_sin64[a & 63u]; }
static inline int16_t fast_cos(uint32_t a) { return g_sin64[(a + 16u) & 63u]; }

static inline uint32_t triangle_wave(uint32_t phase, uint32_t span) {
    uint32_t period = span << 1;
    uint32_t p = phase % period;
    return (p <= span) ? p : (period - p);
}

static inline int64_t clamp_i64(int64_t v, int64_t lo, int64_t hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static inline uint64_t ticks_to_us(uint64_t ticks) {
    return (ticks * 1000000ULL) / (uint64_t)COUNTS_PER_SECOND;
}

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

/* ============================================================================
 * SCENA 1: S1-STARFIELD (DMA / Issue-bound: 480 DrawPixel + 180 scie + HUD)
 *   Calibrato per restare ampiamente sotto 1023 FPS (~300-450 FPS MC)
 *   con velocita' di animazione rallentata e ben visibile su HDMI.
 * ============================================================================ */
#define S1_STARS        480u
#define S1_STREAKS      180u
#define S1_HUD           12u
#define S1_PRIMS        (S1_STARS + S1_STREAKS + S1_HUD) /* 672 prim/frame */
#define S1_PIXELS       9200u

static void RenderScene1_Starfield(uint32_t step) {
    uint32_t anim = step >> 3; /* Animazione fluida anche a 350+ FPS */

    /* Mirino centrale HUD (12 primitive) */
    DrawLine(144, 120, 176, 120, RGB555(0, 16, 28), 1);
    DrawLine(160, 104, 160, 136, RGB555(0, 16, 28), 1);
    DrawLine(12,   12,  42,  12, RGB555(0, 12, 24), 1);
    DrawLine(12,   12,  12,  42, RGB555(0, 12, 24), 1);
    DrawLine(307,  12, 277,  12, RGB555(0, 12, 24), 1);
    DrawLine(307,  12, 307,  42, RGB555(0, 12, 24), 1);
    DrawLine(12,  227,  42, 227, RGB555(0, 12, 24), 1);
    DrawLine(12,  227,  12, 197, RGB555(0, 12, 24), 1);
    DrawLine(307, 227, 277, 227, RGB555(0, 12, 24), 1);
    DrawLine(307, 227, 307, 197, RGB555(0, 12, 24), 1);
    DrawCircle(160, 120, 20, RGB555(4, 14, 26), 2);
    DrawCircle(160, 120, 42, RGB555(8, 16, 28), 2);

    /* 180 scie warp radiali dal centro verso i bordi */
    for (uint32_t i = 0; i < S1_STREAKS; i++) {
        uint32_t ang = (i * 5u + (anim >> 2)) & 63u;
        uint32_t d0  = 14u + ((i * 17u + anim * 2u) % 88u);
        uint32_t d1  = d0 + 12u + (d0 >> 2);
        int64_t x0 = clamp_i64(160 + ((int64_t)fast_cos(ang) * (int64_t)d0) / 100, 1, 318);
        int64_t y0 = clamp_i64(120 + ((int64_t)fast_sin(ang) * (int64_t)d0) / 135, 1, 238);
        int64_t x1 = clamp_i64(160 + ((int64_t)fast_cos(ang) * (int64_t)d1) / 100, 1, 318);
        int64_t y1 = clamp_i64(120 + ((int64_t)fast_sin(ang) * (int64_t)d1) / 135, 1, 238);
        unsigned int col = (d0 > 62u) ? RGB555(2, 4, 18) : RGB555(10, 14, 26);
        DrawLine(x0, y0, x1, y1, col, 3);
    }

    /* 480 stelle/particelle DrawPixel con profondita' Z variabile */
    for (uint32_t i = 0; i < S1_STARS; i++) {
        uint32_t ang = (i * 11u + (anim >> 3)) & 63u;
        uint32_t d   = 8u + ((i * 23u + anim) % 118u);
        int64_t px = clamp_i64(160 + ((int64_t)fast_cos(ang) * (int64_t)d) / 96, 1, 318);
        int64_t py = clamp_i64(120 + ((int64_t)fast_sin(ang) * (int64_t)d) / 128, 1, 238);
        unsigned int col = ((i & 3u) == 0u) ? RGB555(28, 4, 4) :
                           ((i & 3u) == 1u) ? RGB555(2, 20, 4) :
                                              RGB555(2, 6, 28);
        DrawPixel(px, py, col, (unsigned char)(1u + (i & 7u)));
    }
}

/* ============================================================================
 * SCENA 2: S2-RADAR (Stress CIRCLE_ACC vuoti + LINE_ACC wireframe mesh)
 * ============================================================================ */
#define S2_CIRCLES      600u
#define S2_LINES        480u
#define S2_PRIMS        (S2_CIRCLES + S2_LINES)        /* 1.080 prim/frame */
#define S2_PIXELS       192000u

static void RenderScene2_Radar(uint32_t step) {
    uint32_t anim = step >> 2;

    static const int64_t hub_x[5] = { 160,  72, 248,  72, 248 };
    static const int64_t hub_y[5] = { 120,  60,  60, 180, 180 };
    static const unsigned int hub_col[5] = {
        RGB555(0, 18, 6), RGB555(2, 10, 26), RGB555(22, 6, 18),
        RGB555(24, 12, 2), RGB555(4, 18, 22)
    };

    /* 600 cerchi vuoti (120 per hub, raggi 10..95) */
    for (uint32_t k = 0; k < 120u; k++) {
        for (uint32_t h = 0; h < 5u; h++) {
            uint32_t r = 10u + ((k * 7u + anim + h * 13u) % 86u);
            if (h > 0 && r > 55u) r = 10u + (r % 46u);
            DrawCircle(hub_x[h], hub_y[h], (int64_t)r, hub_col[h], (unsigned char)(2u + h));
        }
    }

    /* 480 raggi e corde wireframe rotanti (LINE_ACC) */
    for (uint32_t k = 0; k < S2_LINES; k++) {
        uint32_t a1 = (k * 3u + anim) & 63u;
        uint32_t a2 = (a1 + 19u + (k & 7u)) & 63u;
        int64_t x1 = 160 + ((int64_t)fast_cos(a1) * 138) / 127;
        int64_t y1 = 120 + ((int64_t)fast_sin(a1) * 108) / 127;
        int64_t x2 = 160 + ((int64_t)fast_cos(a2) * 138) / 127;
        int64_t y2 = 120 + ((int64_t)fast_sin(a2) * 108) / 127;
        unsigned int col = ((k & 1u) == 0u) ? RGB555(2, 16, 8) : RGB555(8, 12, 24);
        DrawLine(x1, y1, x2, y2, col, 4);
    }
}

/* ============================================================================
 * SCENA 3: S3-ZDEPTH (Stress Z-Buffer 16 livelli: nastri 3D davanti/dietro)
 * ============================================================================ */
#define S3_TRIS_TILE     16u
#define S3_PILLARS        8u
#define S3_BEADS_PILLAR  20u
#define S3_PRIMS        (S3_TRIS_TILE * NUM_TILES + S3_PILLARS * S3_BEADS_PILLAR) /* 320 prim/frame */
#define S3_PIXELS       340000u

static void RenderScene3_ZDepth(uint32_t step) {
    uint32_t anim = step >> 2;

    /* 1) Disegna PRIMA 8 colonne verticali di sfere piene a profondita' Z=7 */
    for (uint32_t p = 0; p < S3_PILLARS; p++) {
        int64_t px = (int64_t)(28 + p * 38);
        unsigned int col = ((p & 1u) == 0u) ? RGB555(6, 6, 8) : RGB555(10, 10, 14);
        for (uint32_t b = 0; b < S3_BEADS_PILLAR; b++) {
            int64_t py = (int64_t)(12 + b * 11);
            DrawCircleF(px, py, 9, col, 7); /* Z = 7 fisso */
        }
    }

    /* 2) Disegna DOPO 160 triangoli tile-local con Z oscillante tra 2 (DAVANTI) e 13 (DIETRO) */
    static const unsigned int z_front_col[NUM_TILES] = {
        RGB555(30, 6, 6), RGB555(30, 15, 4), RGB555(26, 24, 4), RGB555(10, 26, 6), RGB555(4, 26, 16),
        RGB555(4, 24, 28), RGB555(6, 14, 30), RGB555(14, 8, 30), RGB555(24, 6, 26), RGB555(30, 6, 16)
    };
    static const unsigned int z_back_col[NUM_TILES] = {
        RGB555(14, 3, 3), RGB555(14, 7, 2), RGB555(13, 12, 2), RGB555(5, 13, 3), RGB555(2, 13, 8),
        RGB555(2, 12, 14), RGB555(3, 7, 15), RGB555(7, 4, 15), RGB555(12, 3, 13), RGB555(15, 3, 8)
    };

    for (uint32_t k = 0; k < S3_TRIS_TILE; k++) {
        for (uint32_t t = 0; t < NUM_TILES; t++) {
            uint32_t wave = triangle_wave(anim * 2u + t * 18u + k * 15u, 130u);
            int64_t x0 = (int64_t)(10u + wave);
            int64_t x1 = x0 + 170; /* bbox 170x22 = 3.740 px */
            int64_t xm = x0 + 85;
            int64_t y_top = (int64_t)(t * TILE_HEIGHT + 1);
            int64_t y_bot = (int64_t)(t * TILE_HEIGHT + 22);

            unsigned char z_val = (unsigned char)(2u + ((t + k + (anim >> 2)) % 12u));
            unsigned int col = (z_val < 7u) ? z_front_col[t] : z_back_col[t];

            if ((k & 1u) == 0u) {
                DrawTriangleF(x0, y_bot, x1, y_bot, xm, y_top, col, z_val);
            } else {
                DrawTriangleF(x0, y_top, x1, y_top, xm, y_bot, col, z_val);
            }
        }
    }
}

/* ============================================================================
 * SCENA 4: S4-KALEIDO (10x Tile-Parallel Kaleidoscope — Massimo Speedup 10-Core)
 * ============================================================================ */
#define S4_TRIS_TILE     32u
#define S4_PRIMS        (S4_TRIS_TILE * NUM_TILES)     /* 320 prim/frame */
#define S4_PIXELS       915200u                        /* 320 * (260*22/2) */

static void RenderScene4_Kaleidoscope(uint32_t step) {
    uint32_t anim = step >> 1;

    static const unsigned int kal_a[NUM_TILES] = {
        RGB555(28, 4, 12), RGB555(30, 12, 4), RGB555(26, 26, 4), RGB555(8, 28, 6), RGB555(4, 28, 18),
        RGB555(4, 24, 30), RGB555(6, 12, 30), RGB555(16, 6, 30), RGB555(26, 4, 24), RGB555(30, 4, 16)
    };
    static const unsigned int kal_b[NUM_TILES] = {
        RGB555(16, 2, 6), RGB555(18, 6, 2), RGB555(14, 14, 2), RGB555(4, 16, 3), RGB555(2, 16, 10),
        RGB555(2, 14, 18), RGB555(3, 6, 18), RGB555(8, 3, 18), RGB555(14, 2, 14), RGB555(18, 2, 8)
    };

    for (uint32_t k = 0; k < S4_TRIS_TILE; k++) {
        for (uint32_t t = 0; t < NUM_TILES; t++) {
            uint32_t off = triangle_wave(anim * 2u + t * 22u + k * 9u, 48u);
            int64_t xl = (int64_t)(6u + off);
            int64_t xr = xl + 260;
            int64_t xapex = xl + (int64_t)triangle_wave(anim * 3u + t * 31u + k * 13u, 260u);
            int64_t y_top = (int64_t)(t * TILE_HEIGHT + 1);
            int64_t y_bot = (int64_t)(t * TILE_HEIGHT + 22);
            unsigned int col = ((k & 1u) == 0u) ? kal_a[t] : kal_b[t];

            if ((k & 1u) == 0u) {
                DrawTriangleF(xl, y_bot, xr, y_bot, xapex, y_top, col, (unsigned char)(14u - (k & 7u)));
            } else {
                DrawTriangleF(xl, y_top, xr, y_top, xapex, y_bot, col, (unsigned char)(14u - (k & 7u)));
            }
        }
    }
}

/* ============================================================================
 * SCENA 5: S5-SOLAR (Pianeti giganti F_CIRCLE_ACC — Stress grandi raggi cross-tile)
 * ============================================================================ */
#define S5_PASSES       110u
#define S5_PRIMS        (S5_PASSES * 5u + 12u)         /* 562 prim/frame */
#define S5_PIXELS       3575000u

static void RenderScene5_Solar(uint32_t step) {
    uint32_t anim = step >> 1;

    int64_t p1x = 160 + ((int64_t)fast_cos(anim) * 105) / 127;
    int64_t p1y = 120 + ((int64_t)fast_sin(anim) * 76) / 127;

    int64_t p2x = 160 + ((int64_t)fast_cos(anim * 2u + 20u) * 85) / 127;
    int64_t p2y = 120 + ((int64_t)fast_sin(anim * 2u + 20u) * 64) / 127;

    int64_t p3x = 160 + ((int64_t)fast_cos(64u - (anim & 63u) + 40u) * 112) / 127;
    int64_t p3y = 120 + ((int64_t)fast_sin(64u - (anim & 63u) + 40u) * 82) / 127;

    int64_t p4x = 160 + ((int64_t)fast_cos(anim + 48u) * 68) / 127;
    int64_t p4y = 120 + ((int64_t)fast_sin(anim + 48u) * 52) / 127;

    int64_t sun_r = 56 + (int64_t)triangle_wave(anim, 16u);

    DrawCircle(160, 120, 68, RGB555(18, 18, 22), 14);
    DrawCircle(160, 120, 88, RGB555(18, 18, 22), 14);
    DrawCircle(160, 120, 106, RGB555(18, 18, 22), 14);

    for (uint32_t pass = 0; pass < S5_PASSES; pass++) {
        DrawCircleF(160, 120, sun_r, RGB555(31, 18, 2), 6);
        DrawCircleF(p1x, p1y, 34,    RGB555(4, 14, 30), 4);
        DrawCircleF(p2x, p2y, 28,    RGB555(26, 6, 8),  3);
        DrawCircleF(p3x, p3y, 24,    RGB555(4, 24, 14), 5);
        DrawCircleF(p4x, p4y, 20,    RGB555(22, 8, 28), 2);
    }

    DrawCircleF(152, 112, sun_r - 16, RGB555(31, 27, 8),  5);
    DrawCircleF(146, 106, 16,         RGB555(31, 31, 22), 5);
    DrawCircleF(p1x - 7, p1y - 7, 12, RGB555(14, 24, 31), 3);
    DrawCircleF(p2x - 6, p2y - 6, 10, RGB555(31, 16, 16), 2);
    DrawCircleF(p3x - 5, p3y - 5,  8, RGB555(16, 31, 22), 4);
    DrawCircleF(p4x - 4, p4y - 4,  6, RGB555(30, 18, 31), 1);
    DrawCircle(p1x, p1y, 40, RGB555(24, 22, 14), 3);
    DrawCircle(p1x, p1y, 43, RGB555(18, 16, 10), 3);
    DrawCircle(p2x, p2y, 33, RGB555(28, 18, 12), 2);
}

/* ============================================================================
 * SCENA 6: S6-MEGATRI (36 triangoli giganti full-screen — Extreme BBox Stress)
 * ============================================================================ */
#define S6_TRIS          36u
#define S6_PRIMS        (S6_TRIS)                      /* 36 prim/frame */
#define S6_PIXELS       720000u                        /* 36 * ~20.000 px pieni */

static void RenderScene6_MegaTriangles(uint32_t step) {
    static const unsigned int mega_col[6] = {
        RGB555(28,  5,  9), RGB555(30, 15,  3), RGB555(20, 28,  4),
        RGB555( 4, 26, 20), RGB555( 4, 14, 30), RGB555(22,  5, 28)
    };

    /* 36 triangoli enormi rotanti (misti CW e CCW per testare entrambi gli avvolgimenti!) */
    for (uint32_t i = 0; i < S6_TRIS; i++) {
        uint32_t a1 = (step + i * 3u) & 63u;
        uint32_t a2 = (a1 + 21u) & 63u;
        uint32_t a3 = (a1 + 42u) & 63u;

        int64_t rx = 144 - (int64_t)((i % 6u) * 14u);
        int64_t ry = 108 - (int64_t)((i % 6u) * 10u);

        int64_t x1 = clamp_i64(160 + ((int64_t)fast_cos(a1) * rx) / 127, 4, 315);
        int64_t y1 = clamp_i64(120 + ((int64_t)fast_sin(a1) * ry) / 127, 4, 235);
        int64_t x2 = clamp_i64(160 + ((int64_t)fast_cos(a2) * rx) / 127, 4, 315);
        int64_t y2 = clamp_i64(120 + ((int64_t)fast_sin(a2) * ry) / 127, 4, 235);
        int64_t x3 = clamp_i64(160 + ((int64_t)fast_cos(a3) * rx) / 127, 4, 315);
        int64_t y3 = clamp_i64(120 + ((int64_t)fast_sin(a3) * ry) / 127, 4, 235);

        unsigned char z_val = (unsigned char)(14u - ((i % 6u) * 2u));
        if ((i & 1u) == 0u) {
            DrawTriangleF(x1, y1, x2, y2, x3, y3, mega_col[i % 6u], z_val);
        } else {
            DrawTriangleF(x1, y1, x3, y3, x2, y2, mega_col[i % 6u], z_val);
        }
    }
}

/* ============================================================================
 * DESCRITTORI DELLE 6 SCENE E TABELLA RISULTATI
 * ============================================================================ */
typedef void (*scene_fn_t)(uint32_t step);

typedef struct {
    const char  *tag;
    const char  *desc;
    scene_fn_t   render;
    uint32_t     prims_per_frame;
    uint32_t     pixels_per_frame;
    unsigned int bg_color;
} SceneSpec;

#define NUM_SCENES 6u

static const SceneSpec g_scenes[NUM_SCENES] = {
    { "S1-STARFIELD", "DMA/Issue-bound (480 DrawPixel + 180 scie warp + HUD)", RenderScene1_Starfield,     S1_PRIMS, S1_PIXELS, RGB555(0, 0, 2) },
    { "S2-RADAR",     "Vector perimeter (600 CIRCLE_ACC + 480 LINE_ACC)",    RenderScene2_Radar,         S2_PRIMS, S2_PIXELS, RGB555(0, 2, 1) },
    { "S3-ZDEPTH",    "Z-Buffer 16-level occlusion (nastri 3D Z=2..13)",     RenderScene3_ZDepth,        S3_PRIMS, S3_PIXELS, RGB555(1, 1, 3) },
    { "S4-KALEIDO",   "10x Tile-Parallel Kaleidoscope (320 Tri tile-local)", RenderScene4_Kaleidoscope,  S4_PRIMS, S4_PIXELS, RGB555(2, 1, 4) },
    { "S5-SOLAR",     "Giant F_CIRCLE_ACC Planets (r=20..72 cross-tile)",    RenderScene5_Solar,         S5_PRIMS, S5_PIXELS, RGB555(0, 0, 1) },
    { "S6-MEGATRI",   "Full-Screen Mega-Triangles (36 Tri CW/CCW rotanti)",  RenderScene6_MegaTriangles, S6_PRIMS, S6_PIXELS, RGB555(3, 3, 4) }
};

typedef struct {
    uint32_t hw_x10;
    uint32_t sw_x10;
    uint32_t frame_us;
    uint32_t prim_s;
    uint32_t mpx_x10;
} SceneResult;

static SceneResult g_results[NUM_SCENES];

static void PrintSceneBanner(uint32_t idx, uint32_t cycle) {
    const SceneSpec *s = &g_scenes[idx];
    xil_printf("\r\n========================================================================\r\n");
    xil_printf(" [CICLO %u | FASE %u/%u] %s  (durata: %us)\r\n",
               (unsigned int)cycle, (unsigned int)(idx + 1u), (unsigned int)NUM_SCENES,
               s->tag, (unsigned int)BENCH_DURATION_SEC);
    xil_printf(" Carico: %s | %u prim/f | %u px/f | BG=0x%04X\r\n",
               s->desc, (unsigned int)s->prims_per_frame, (unsigned int)s->pixels_per_frame,
               (unsigned int)(s->bg_color & 0x7FFFu));
    xil_printf("========================================================================\r\n");
}

static void PrintCycleSummary(uint32_t cycle) {
    xil_printf("\r\n########################################################################\r\n");
    xil_printf(" RIEPILOGO COMPLETO CICLO %u (medie per fase su %us, warm-up %us)\r\n",
               (unsigned int)cycle, (unsigned int)BENCH_DURATION_SEC, (unsigned int)WARMUP_SEC);
    xil_printf("------------------------------------------------------------------------\r\n");
    xil_printf(" %-12s | %7s | %7s | %9s | %9s | %7s\r\n",
               "SCENA", "FPS_HW", "FPS_SW", "FRAME ms", "PRIM/s", "Mpx/s");
    xil_printf("------------------------------------------------------------------------\r\n");
    for (uint32_t i = 0; i < NUM_SCENES; i++) {
        SceneResult *r = &g_results[i];
        xil_printf(" %-12s | %5u.%u | %5u.%u | %6u.%02u | %9u | %5u.%u\r\n",
                   g_scenes[i].tag,
                   (unsigned int)(r->hw_x10 / 10u), (unsigned int)(r->hw_x10 % 10u),
                   (unsigned int)(r->sw_x10 / 10u), (unsigned int)(r->sw_x10 % 10u),
                   (unsigned int)(r->frame_us / 1000u), (unsigned int)((r->frame_us % 1000u) / 10u),
                   (unsigned int)r->prim_s,
                   (unsigned int)(r->mpx_x10 / 10u), (unsigned int)(r->mpx_x10 % 10u));
    }
    xil_printf("########################################################################\r\n");
}

int main(void) {
    init_platform();
    ps7_post_config();
    Xil_DCacheDisable();
    InitDMA();

    if (XGpio_Initialize(&FpsGpio, XPAR_AXI_GPIO_0_DEVICE_ID) != XST_SUCCESS) {
        xil_printf("ERRORE: Inizializzazione AXI GPIO FPS fallita!\r\n");
    }
    XGpio_SetDataDirection(&FpsGpio, 1, 0xFFFF);

    if (SetupInterruptSystem(&InterruptController, &FpsGpio) != XST_SUCCESS) {
        xil_printf("ERRORE: Inizializzazione GIC IRQ 61 fallita!\r\n");
    }

    xil_printf("\r\n************************************************************************\r\n");
    xil_printf(" spGPU BENCHMARK 5: AUTOMATED ROTATING 6-WORKLOAD STRESS SUITE\r\n");
    xil_printf(" Cambio automatico ogni %u secondi (configurabile via BENCH_DURATION_SEC)\r\n",
               (unsigned int)BENCH_DURATION_SEC);
    xil_printf(" SW0=UP (LD0 ON): VSYNC 60Hz | SW0=DOWN (LD0 OFF): UNCAPPED MAX FPS\r\n");
    xil_printf("************************************************************************\r\n");

    uint32_t cycle = 1u;
    uint32_t scene_idx = 0u;
    uint32_t anim_step = 0u;
    uint32_t phase_sec = 0u;

    XTime win_start, t_frame_start, t_frame_end;
    uint32_t win_frames = 0u;
    uint64_t win_frame_us_sum = 0ULL;
    uint64_t win_frame_us_min = 0xFFFFFFFFULL;
    uint64_t win_frame_us_max = 0ULL;

    uint32_t sum_secs = 0u;
    uint64_t sum_hw_fps = 0ULL;
    uint64_t sum_sw_frames = 0ULL;
    uint64_t sum_elapsed_us = 0ULL;

    SetBackground(g_scenes[scene_idx].bg_color);
    SwapBuffers();
    PrintSceneBanner(scene_idx, cycle);
    XTime_GetTime(&win_start);

    while (1) {
        const SceneSpec *cur = &g_scenes[scene_idx];

        XTime_GetTime(&t_frame_start);
        cur->render(anim_step++);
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
            phase_sec++;

            if (win_us == 0ULL) win_us = 1ULL;
            uint32_t fps_sw_x10 = (uint32_t)(((uint64_t)win_frames * 10000000ULL) / win_us);
            uint32_t avg_us     = (win_frames > 0u) ? (uint32_t)(win_frame_us_sum / win_frames) : 0u;
            uint32_t min_us     = (win_frames > 0u) ? (uint32_t)win_frame_us_min : 0u;
            uint32_t max_us     = (win_frames > 0u) ? (uint32_t)win_frame_us_max : 0u;
            uint32_t prim_per_s = (uint32_t)(((uint64_t)win_frames * (uint64_t)cur->prims_per_frame * 1000000ULL) / win_us);
            uint32_t mpx_x10    = (uint32_t)(((uint64_t)win_frames * (uint64_t)cur->pixels_per_frame * 10ULL) / win_us);

            xil_printf("[%-12s %2u/%2us] FPS_HW:%3u | FPS_SW:%3u.%u | Frame:%3u.%02u ms (min %u.%02u / max %u.%02u) | %6u prm/s | %3u.%u Mpx/s\r\n",
                       cur->tag,
                       (unsigned int)phase_sec, (unsigned int)BENCH_DURATION_SEC,
                       (unsigned int)hw_fps,
                       (unsigned int)(fps_sw_x10 / 10u), (unsigned int)(fps_sw_x10 % 10u),
                       (unsigned int)(avg_us / 1000u), (unsigned int)((avg_us % 1000u) / 10u),
                       (unsigned int)(min_us / 1000u), (unsigned int)((min_us % 1000u) / 10u),
                       (unsigned int)(max_us / 1000u), (unsigned int)((max_us % 1000u) / 10u),
                       (unsigned int)prim_per_s,
                       (unsigned int)(mpx_x10 / 10u), (unsigned int)(mpx_x10 % 10u));

            if ((BENCH_DURATION_SEC <= WARMUP_SEC) || (phase_sec > WARMUP_SEC)) {
                sum_secs++;
                sum_hw_fps += hw_fps;
                sum_sw_frames += win_frames;
                sum_elapsed_us += win_us;
            }

            if (phase_sec >= BENCH_DURATION_SEC) {
                if (sum_secs == 0u) sum_secs = 1u;
                if (sum_elapsed_us == 0ULL) sum_elapsed_us = 1ULL;

                SceneResult *res = &g_results[scene_idx];
                res->hw_x10   = (uint32_t)((sum_hw_fps * 10ULL) / sum_secs);
                res->sw_x10   = (uint32_t)((sum_sw_frames * 10000000ULL) / sum_elapsed_us);
                res->frame_us = (sum_sw_frames > 0ULL) ? (uint32_t)(sum_elapsed_us / sum_sw_frames) : 0u;
                res->prim_s   = (uint32_t)((sum_sw_frames * (uint64_t)cur->prims_per_frame * 1000000ULL) / sum_elapsed_us);
                res->mpx_x10  = (uint32_t)((sum_sw_frames * (uint64_t)cur->pixels_per_frame * 10ULL) / sum_elapsed_us);

                xil_printf("------------------------------------------------------------------------\r\n");
                xil_printf(" >>> PHASE AVG [%-12s]: FPS_HW=%u.%u | FPS_SW=%u.%u | Frame=%u.%02u ms | %u prm/s | %u.%u Mpx/s\r\n",
                           cur->tag,
                           (unsigned int)(res->hw_x10 / 10u), (unsigned int)(res->hw_x10 % 10u),
                           (unsigned int)(res->sw_x10 / 10u), (unsigned int)(res->sw_x10 % 10u),
                           (unsigned int)(res->frame_us / 1000u), (unsigned int)((res->frame_us % 1000u) / 10u),
                           (unsigned int)res->prim_s,
                           (unsigned int)(res->mpx_x10 / 10u), (unsigned int)(res->mpx_x10 % 10u));
                xil_printf("------------------------------------------------------------------------\r\n");

                scene_idx++;
                if (scene_idx >= NUM_SCENES) {
                    PrintCycleSummary(cycle);
                    scene_idx = 0u;
                    cycle++;
                }

                phase_sec = 0u;
                anim_step = 0u;
                sum_secs = 0u;
                sum_hw_fps = 0ULL;
                sum_sw_frames = 0ULL;
                sum_elapsed_us = 0ULL;

                SetBackground(g_scenes[scene_idx].bg_color);
                SwapBuffers();
                PrintSceneBanner(scene_idx, cycle);
                XTime_GetTime(&t_frame_end);
            }

            win_start = t_frame_end;
            win_frames = 0u;
            win_frame_us_sum = 0ULL;
            win_frame_us_min = 0xFFFFFFFFULL;
            win_frame_us_max = 0ULL;
        }
    }

    cleanup_platform();
    return 0;
}
