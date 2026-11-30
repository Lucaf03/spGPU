#ifndef SP_LIB_H
#define SP_LIB_H

#define VIDEO_X 320
#define VIDEO_Y 240
#include <stdint.h>

typedef struct {
    short x:9;
    short y:9;
} Point_t;

typedef union
{
    struct __attribute__((packed)) {
        uint64_t opcode  : 8;  // 8 bit (Bit 0-7) = 7
        uint64_t color   : 15; // 15 bit (Bit 8-22)
        uint64_t padding : 41; // 41 bit (Bit 23-63)
    };
    uint64_t instr;
} SetColor_t;

typedef union
{
    struct __attribute__((packed)) {
        uint64_t opcode  : 8;  // 8 bit (Bit 0-7) = 9 (SETBACKGROUND)
        uint64_t color   : 15; // 15 bit (Bit 8-22) RGB555
        uint64_t padding : 41; // 41 bit (Bit 23-63)
    };
    uint64_t instr;
} SetBackground_t;


typedef union
{
    struct __attribute__((packed)) {
        uint64_t opcode  : 4;  // 4 bit  (Bit 0-3)
        uint64_t z       : 4;  // 4 bit  (Bit 4-7)
        uint64_t x1      : 9;  // 9 bit  (Bit 8-16)
        uint64_t y1      : 9;  // 9 bit  (Bit 17-25)
        uint64_t padding : 38; // 38 bit (Bit 26-63)
    };
    uint64_t instr;
} DrawPixel_t;

typedef union
{
    struct __attribute__((packed)) {
        uint64_t opcode  : 4;  // 4 bit  (Bit 0-3)
        uint64_t z       : 4;  // 4 bit  (Bit 4-7)
        uint64_t x1      : 9;  // 9 bit  (Bit 8-16)
        uint64_t y1      : 9;  // 9 bit  (Bit 17-25)
        uint64_t x2      : 9;  // 9 bit  (Bit 26-34)
        uint64_t y2      : 9;  // 9 bit  (Bit 35-43)
        uint64_t padding : 20; // 20 bit (Bit 44-63)
    };
    uint64_t instr;
} DrawLine_t;

typedef union
{
    struct __attribute__((packed)) {
        uint64_t opcode  : 4;  // 4 bit  (Bit 0-3)
        uint64_t z       : 4;  // 4 bit  (Bit 4-7)
        uint64_t xc      : 9;  // 9 bit  (Bit 8-16)
        uint64_t yc      : 9;  // 9 bit  (Bit 17-25)
        uint64_t r       : 9;  // 9 bit  (Bit 26-34)
        uint64_t padding : 29; // 29 bit (Bit 35-63)
    };
    uint64_t instr;
} DrawCircle_t;

typedef union
{
    struct __attribute__((packed)) {
        uint64_t opcode  : 4;  // 4 bit  (Bit 0-3)
        uint64_t z       : 4;  // 4 bit  (Bit 4-7)
        uint64_t x1      : 9;  // 9 bit  (Bit 8-16)
        uint64_t y1      : 9;  // 9 bit  (Bit 17-25)
        uint64_t x2      : 9;  // 9 bit  (Bit 26-34)
        uint64_t y2      : 9;  // 9 bit  (Bit 35-43)
        uint64_t x3      : 9;  // 9 bit  (Bit 44-52)
        uint64_t y3      : 9;  // 9 bit  (Bit 53-61)
        uint64_t padding : 2;  // 2 bit  (Bit 62-63)
    };
    uint64_t instr;
} DrawTriangle_t;

int SetColor(unsigned int color);
int SetBackground(unsigned int color);
int DrawLine(int64_t x1, int64_t y1, int64_t x2, int64_t y2, unsigned int color, unsigned char z);
int DrawCircle(int64_t xc, int64_t yc, int64_t r, unsigned int color, unsigned char z);
int DrawCircleF(int64_t xc, int64_t yc, int64_t r, unsigned int color, unsigned char z);
int DrawTriangle(int64_t x1, int64_t y1, int64_t x2, int64_t y2, int64_t x3, int64_t y3, unsigned int color, unsigned char z);
int DrawTriangleF(int64_t x1, int64_t y1, int64_t x2, int64_t y2, int64_t x3, int64_t y3, unsigned int color, unsigned char z);
void SwapBuffers(void);
void InitDMA(void);
void StartDMATransfer(unsigned int *src, unsigned int len_bytes);
int DrawPixel(int64_t x1, int64_t y1, unsigned int color, unsigned char z);

#endif
