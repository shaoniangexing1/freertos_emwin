#ifndef __FREERTOS_H__
#define __FREERTOS_H__

#include "Inf_ST7785_LCD.h"
#include "queue.h"
#include "ComGlobal.h"
#include "GUI.h"
#include "IWDG.h"
#include "stdio.h"
#include "WM.h"
#include "Inf_Touch_gesture.h"
#include "DIALOG.h"


extern void SPI2_Init_Set_Prescaler(uint32_t prescaler);

void app_start(void);
void GUI_RefreshWidgetRect(WM_HWIN hItem, int padding);
void GUI_RefreshMultiWidgetRect(const WM_HWIN *pItems, int count, int padding);

extern TaskHandle_t LCD_Task_Handler;

#define LCD_NOTIFY_SWITCH_TO_FRAME   1U
#define LCD_NOTIFY_SWITCH_TO_WINDOW  2U


#endif /* __FREERTOS_H__ */
