#include "sp_lib.h"
#include <stdio.h>
#include "xparameters.h"
#include <xil_io.h>

static volatile uint64_t g_dma_instr __attribute__((aligned(8)));

// This function initialize the DMA
void InitDMA(void)
{
	Xil_Out32(XPAR_AXIDMA_0_BASEADDR + 0x00, 0x0004);
	while (Xil_In32(XPAR_AXIDMA_0_BASEADDR + 0x00) & 0x0004) {}

	Xil_Out32(XPAR_AXIDMA_0_BASEADDR + 0x04, 0x7000);
	Xil_Out32(XPAR_AXIDMA_0_BASEADDR + 0x00, 0x1001);
}

// This function uses the DMA to send the instructions.
void __attribute__((noinline)) StartDMATransfer(unsigned int *src, unsigned int len_bytes)
{
	__asm__ volatile("dsb sy" ::: "memory");
	Xil_Out32(XPAR_AXIDMA_0_BASEADDR + 0x04, 0x1000);
	Xil_Out32(XPAR_AXIDMA_0_BASEADDR + 0x18, (UINTPTR)src);
	Xil_Out32(XPAR_AXIDMA_0_BASEADDR + 0x28, len_bytes);
	while ((Xil_In32(XPAR_AXIDMA_0_BASEADDR + 0x04) & 0x1002) != 0x1002) {}
	Xil_Out32(XPAR_AXIDMA_0_BASEADDR + 0x04, 0x1000);
}

static inline void SendInstr64(uint64_t word)
{
	g_dma_instr = word;
	StartDMATransfer((unsigned int *)(uintptr_t)&g_dma_instr, sizeof(uint64_t));
}

int SetColor(unsigned int color)
{
	SetColor_t instr = {0};
	instr.opcode = 7;
	instr.color = color & 0x7FFF;
	SendInstr64(instr.instr);
	return 0;
}

int DrawLine(int64_t x1, int64_t y1, int64_t x2, int64_t y2, unsigned int color, unsigned char z)
{
	DrawLine_t instr = {0};
	if (x1 < 0) x1 = 0; else if (x1 >= VIDEO_X) x1 = VIDEO_X - 1;
	if (x2 < 0) x2 = 0; else if (x2 >= VIDEO_X) x2 = VIDEO_X - 1;
	if (y1 < 0) y1 = 0; else if (y1 >= VIDEO_Y) y1 = VIDEO_Y - 1;
	if (y2 < 0) y2 = 0; else if (y2 >= VIDEO_Y) y2 = VIDEO_Y - 1;

	instr.opcode = 2; // DRAWLINE
	instr.x1 = (uint64_t)x1 & 0x1FF;
	instr.y1 = (uint64_t)y1 & 0x1FF;
	instr.x2 = (uint64_t)x2 & 0x1FF;
	instr.y2 = (uint64_t)y2 & 0x1FF;
	instr.z = z & 0x0F;

	if (SetColor(color)) return 1;
	SendInstr64(instr.instr);
	return 0;
}

int DrawCircle(int64_t xc, int64_t yc, int64_t r, unsigned int color, unsigned char z)
{
	DrawCircle_t instr = {0};
	if (xc < 0) xc = 0; else if (xc >= VIDEO_X) xc = VIDEO_X - 1;
	if (yc < 0) yc = 0; else if (yc >= VIDEO_Y) yc = VIDEO_Y - 1;
	if (r < 0) r = 0; else if (r >= VIDEO_X) r = VIDEO_X - 1;

	instr.opcode = 5; // DRAWCIRCLE
	instr.xc = (uint64_t)xc & 0x1FF;
	instr.yc = (uint64_t)yc & 0x1FF;
	instr.r = (uint64_t)r & 0x1FF;
	instr.z = z & 0x0F;

	if (SetColor(color)) return 1;
	SendInstr64(instr.instr);
	return 0;
}

int DrawCircleF(int64_t xc, int64_t yc, int64_t r, unsigned int color, unsigned char z)
{
	DrawCircle_t instr = {0};
	if (xc < 0) xc = 0; else if (xc >= VIDEO_X) xc = VIDEO_X - 1;
	if (yc < 0) yc = 0; else if (yc >= VIDEO_Y) yc = VIDEO_Y - 1;
	if (r < 0) r = 0; else if (r >= VIDEO_X) r = VIDEO_X - 1;

	instr.opcode = 6; // DRAWCIRCLE_F
	instr.xc = (uint64_t)xc & 0x1FF;
	instr.yc = (uint64_t)yc & 0x1FF;
	instr.r = (uint64_t)r & 0x1FF;
	instr.z = z & 0x0F;

	if (SetColor(color)) return 1;
	SendInstr64(instr.instr);
	return 0;
}

int DrawTriangle(int64_t x1, int64_t y1, int64_t x2, int64_t y2, int64_t x3, int64_t y3, unsigned int color, unsigned char z)
{
	DrawLine(x1, y1, x2, y2, color, z);
	DrawLine(x2, y2, x3, y3, color, z);
	DrawLine(x3, y3, x1, y1, color, z);
	return 0;
}

int DrawTriangleF(int64_t x1, int64_t y1, int64_t x2, int64_t y2, int64_t x3, int64_t y3, unsigned int color, unsigned char z)
{
	if (x1 < 0) x1 = 0; else if (x1 >= VIDEO_X) x1 = VIDEO_X - 1;
	if (x2 < 0) x2 = 0; else if (x2 >= VIDEO_X) x2 = VIDEO_X - 1;
	if (x3 < 0) x3 = 0; else if (x3 >= VIDEO_X) x3 = VIDEO_X - 1;
	if (y1 < 0) y1 = 0; else if (y1 >= VIDEO_Y) y1 = VIDEO_Y - 1;
	if (y2 < 0) y2 = 0; else if (y2 >= VIDEO_Y) y2 = VIDEO_Y - 1;
	if (y3 < 0) y3 = 0; else if (y3 >= VIDEO_Y) y3 = VIDEO_Y - 1;

	int64_t area2 = (x2 - x1) * (y3 - y1) - (y2 - y1) * (x3 - x1);
	if (area2 < 0) area2 = -area2;
	if (area2 <= 2) {
		return 0; 
	}

	DrawTriangle_t instr = {0};
	instr.opcode = 4; // DRAWTRIANGLE_F
	instr.z = z & 0x0F;
	instr.x1 = (uint64_t)x1 & 0x1FF;
	instr.y1 = (uint64_t)y1 & 0x1FF;
	instr.x2 = (uint64_t)x2 & 0x1FF;
	instr.y2 = (uint64_t)y2 & 0x1FF;
	instr.x3 = (uint64_t)x3 & 0x1FF;
	instr.y3 = (uint64_t)y3 & 0x1FF;

	if (SetColor(color)) return 1;
	SendInstr64(instr.instr);
	return 0;
}

void SwapBuffers(void)
{
	SendInstr64(8ULL); //SwapBuffers
}

int DrawPixel(int64_t x1, int64_t y1, unsigned int color, unsigned char z)
{
	DrawPixel_t instr = {0};
	if (x1 < 0) x1 = 0; else if (x1 >= VIDEO_X) x1 = VIDEO_X - 1;
	if (y1 < 0) y1 = 0; else if (y1 >= VIDEO_Y) y1 = VIDEO_Y - 1;

	instr.opcode = 1; // DRAWPIXEL
	instr.x1 = (uint64_t)x1 & 0x1FF;
	instr.y1 = (uint64_t)y1 & 0x1FF;
	instr.z = z & 0x0F;

	if (SetColor(color)) return 1;
	SendInstr64(instr.instr);
	return 0;
}
