#ifndef DISPLAY_PORT_H
#define DISPLAY_PORT_H

#include <stdint.h>

/*
 * 显示抽象层：上层只依赖这一组接口，不直接调用任何具体屏幕驱动。
 */

void  DISPLAY_Init(void);
void *DISPLAY_GetFrameBuffer(void);
uint16_t DISPLAY_GetWidth(void);
uint16_t DISPLAY_GetHeight(void);

void DISPLAY_FlushFrame(void);
void DISPLAY_FlushRect(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1);
void DISPLAY_DisplayOff(void);

/* 屏幕适配层需要实现的接口 */
void DISPLAY_Drv_Init(void);
void DISPLAY_Drv_FlushFrame(const void *pFrame, uint16_t width, uint16_t height);
void DISPLAY_Drv_FlushRect(const void *pFrame, uint16_t width, uint16_t height,
                           uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1);
void DISPLAY_Drv_DisplayOff(void);

#endif /* DISPLAY_PORT_H */
