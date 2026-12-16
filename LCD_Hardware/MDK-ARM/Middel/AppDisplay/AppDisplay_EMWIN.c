#include "AppDisplay.h"

#if (APP_DISPLAY_SELECT == APP_DISPLAY_EMWIN)

#include "GUI.h"
#include "LCD_X.h"
#include "WM.h"
#include "ComGlobal.h"
#include "Display_Port.h"
#include <stdio.h>

/*
 * emWin 适配器。
 *
 * 本文件是 AppDisplay 抽象层与 emWin 之间唯一的胶水层：
 *   - app.c 不再直接调用 GUI_Init/GUI_Exec/WM_*；
 *   - 页面创建函数的 emWin 命名（emwin_CreateXXX）只在本文件出现；
 *   - 局部刷新仍然走 Display 层的 DISPLAY_FlushRect。
 */

/*===============================================================
 *  内部辅助
 *===============================================================*/

static void FlushWidgetRect(WM_HWIN hItem, int padding)
{
    GUI_RECT rect;
    int x0, y0, x1, y1;

    if ((hItem == 0) || !WM_IsWindow(hItem))
    {
        return;
    }

    WM_GetWindowRectEx(hItem, &rect);
    x0 = rect.x0 - padding;
    y0 = rect.y0 - padding;
    x1 = rect.x1 + padding;
    y1 = rect.y1 + padding;

    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;

    DISPLAY_FlushRect((uint16_t)x0, (uint16_t)y0,
                      (uint16_t)x1, (uint16_t)y1);
}

/* 把 emWin 的 WM_HWIN 页面创建函数包装成统一的 AppDisplayCreateFunc */
static AppDisplayHandle AppDisplay_EMWIN_CreateFrameScreen(void)
{
    return (AppDisplayHandle)emwin_CreateFramewin_Button();
}

static AppDisplayHandle AppDisplay_EMWIN_CreateWindowScreen(void)
{
    return (AppDisplayHandle)emwin_CreateWindow_Button();
}

static AppDisplayHandle AppDisplay_EMWIN_CreateEditScreen(void)
{
    return (AppDisplayHandle)EditModule_Create();
}

static AppDisplayHandle AppDisplay_EMWIN_CreateChineseScreen(void)
{
    return (AppDisplayHandle)emwin_CreateChineseDisplay();
}

/*===============================================================
 *  生命周期接口
 *===============================================================*/

void AppDisplay_Init(void)
{
    int ret;

    LCD_X_Config();
    ret = GUI_Init();
    if (ret != 0)
    {
        printf("GUI_Init failed: %d\n", ret);
    }
}

void AppDisplay_OnReady(void)
{
    set_fatherwin();
}

AppDisplayCreateFunc AppDisplay_GetScreenCreateFunc(uint32_t screenId)
{
    switch (screenId)
    {
    case APP_SCREEN_ID_FRAME:
        return AppDisplay_EMWIN_CreateFrameScreen;
    case APP_SCREEN_ID_WINDOW:
        return AppDisplay_EMWIN_CreateWindowScreen;
    case APP_SCREEN_ID_EDIT:
        return AppDisplay_EMWIN_CreateEditScreen;
    case APP_SCREEN_ID_CHINESE:
        return AppDisplay_EMWIN_CreateChineseScreen;
    default:
        return NULL;
    }
}

int AppDisplay_Process(int *pUpdated)
{
    int updated = 0;

    while (GUI_Exec())
    {
        updated = 1;
    }

    if ((pUpdated != NULL) && (updated != 0))
    {
        *pUpdated = 1;
    }

    return updated;
}

void AppDisplay_Flush(void)
{
    DISPLAY_FlushFrame();
}

/*===============================================================
 *  窗口/事件接口
 *===============================================================*/

void AppDisplay_DeleteWindow(AppDisplayHandle hWindow)
{
    WM_HWIN hWin = (WM_HWIN)hWindow;

    if ((hWin != 0) && WM_IsWindow(hWin))
    {
        WM_DeleteWindow(hWin);
    }
}

void AppDisplay_InvalidateWindow(AppDisplayHandle hWindow)
{
    WM_HWIN hWin = (WM_HWIN)hWindow;

    if ((hWin != 0) && WM_IsWindow(hWin))
    {
        WM_InvalidateWindow(hWin);
    }
}

void AppDisplay_SendKeyEvent(AppDisplayHandle hWindow, uint8_t event, int x, int y)
{
    WM_HWIN hClient;
    WM_MESSAGE wm_message;

    if (hWindow == APP_DISPLAY_HANDLE_INVALID)
    {
        return;
    }

    hClient = WM_GetClientWindow((WM_HWIN)hWindow);
    if ((hClient == 0) || !WM_IsWindow(hClient))
    {
        return;
    }

    wm_message.MsgId = APP_DISPLAY_KEY_MESSAGE_ID;
    wm_message.Data.v = ((uint32_t)event << 16) |
                        ((uint32_t)x << 8) |
                        (uint32_t)y;
    WM_SendMessage(hClient, &wm_message);
}

void AppDisplay_RefreshWidgetRect(AppDisplayHandle hItem, int padding)
{
    FlushWidgetRect((WM_HWIN)hItem, padding);
}

void AppDisplay_RefreshMultiWidgetRect(const AppDisplayHandle *pItems, int count, int padding)
{
    GUI_RECT rect;
    GUI_RECT total;
    int i;
    int valid = 0;

    if ((pItems == NULL) || (count <= 0))
    {
        return;
    }

    /* 合并成一个外接矩形，只下发一次地址窗口，避免局部刷新变成多次 SPI 事务 */
    for (i = 0; i < count; i++)
    {
        WM_HWIN hWin = (WM_HWIN)pItems[i];

        if ((hWin == 0) || !WM_IsWindow(hWin))
        {
            continue;
        }

        WM_GetWindowRectEx(hWin, &rect);
        if (!valid)
        {
            total = rect;
            valid = 1;
        }
        else
        {
            if (rect.x0 < total.x0) total.x0 = rect.x0;
            if (rect.y0 < total.y0) total.y0 = rect.y0;
            if (rect.x1 > total.x1) total.x1 = rect.x1;
            if (rect.y1 > total.y1) total.y1 = rect.y1;
        }
    }

    if (!valid)
    {
        return;
    }

    {
        int x0 = total.x0 - padding;
        int y0 = total.y0 - padding;
        int x1 = total.x1 + padding;
        int y1 = total.y1 + padding;

        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;

        DISPLAY_FlushRect((uint16_t)x0, (uint16_t)y0,
                          (uint16_t)x1, (uint16_t)y1);
    }
}

#endif /* (APP_DISPLAY_SELECT == APP_DISPLAY_EMWIN) */
