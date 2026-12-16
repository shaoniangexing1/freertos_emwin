/*********************************************************************
 *                                                                    *
 *                中文显示页面（使用 FontStore XBF 字库）              *
 *                                                                    *
 *********************************************************************/
/*
 * 页面通过 FontStore 中间层获取 XBF 字体，不直接依赖 W25Q128/QSPI 后端。
 * 中文字符串用 \x 转义写 UTF-8 字节，避免源文件编码/编译器设置导致乱码：
 *   "杨凯凯" 的 UTF-8 编码：
 *     杨 E6 9D A8  凯 E5 87 AF  凯 E5 87 AF
 * emWin 已在 FontStore_GUI_Init() 中调用 GUI_UC_SetEncodeUTF8()，
 * 会把这些字节解码成 Unicode 码点，再经 XBF 回调从 W25Q128 取字模。
 */

#include "ComGlobal.h"
#include "TEXT.h"
#include "app.h"
#include "FontStore_GUI.h"
#include <stdio.h>

/* 诊断/标题文本缓冲：TEXT_SetText 只保存指针，必须用静态存储 */
static char s_titleBuf[48];
static char s_errBuf[48];
static char s_idBuf[48];

/*------------------------------ 控件 ID ------------------------------*/
#define ID_CHINESE_WIN     (GUI_ID_USER + 0x00)
#define ID_CHINESE_TITLE   (GUI_ID_USER + 0x01)
#define ID_CHINESE_TEXT    (GUI_ID_USER + 0x02)
#define ID_CHINESE_SUBTITLE (GUI_ID_USER + 0x03)
#define ID_CHINESE_HINT    (GUI_ID_USER + 0x04)

/* 屏幕尺寸统一取显示配置 */
#define WIN_WIDTH  DISPLAY_WIDTH
#define WIN_HEIGHT DISPLAY_HEIGHT

/*------------------------------ 中文文本（UTF-8 转义） --------------*/
/* "杨凯凯" */
#define CN_GREETING  "\xE6\x9D\xA8\xE5\x87\xAF\xE5\x87\xAF"
/* "字库已扩充，支持任意汉字"（含全角逗号，验证完整 GB2312 字符集） */
#define CN_SUBTITLE  "\xE5\xAD\x97\xE5\xBA\x93\xE5\xB7\xB2\xE6\x89\xA9\xE5\x85\x85\xEF\xBC\x8C\xE6\x94\xAF\xE6\x8C\x81\xE4\xBB\xBB\xE6\x84\x8F\xE6\xB1\x89\xE5\xAD\x97"

/*------------------------------ 控件创建表 --------------------------*/
static const GUI_WIDGET_CREATE_INFO _aChineseCreate[] = {
    {WINDOW_CreateIndirect, "Chinese", ID_CHINESE_WIN,
     0, 0, WIN_WIDTH, WIN_HEIGHT, 0, 0x0, 0},
    {TEXT_CreateIndirect, "title", ID_CHINESE_TITLE,
     0, 12, WIN_WIDTH, 24, 0, 0x64, 0},
    {TEXT_CreateIndirect, "greeting", ID_CHINESE_TEXT,
     0, 80, WIN_WIDTH, 40, 0, 0x64, 0},
    {TEXT_CreateIndirect, "subtitle", ID_CHINESE_SUBTITLE,
     0, 130, WIN_WIDTH, 30, 0, 0x64, 0},
    {TEXT_CreateIndirect, "hint", ID_CHINESE_HINT,
     0, 200, WIN_WIDTH, 20, 0, 0x64, 0},
};

/*------------------------------ 回调 --------------------------------*/
static void _cbChinese(WM_MESSAGE *pMsg)
{
    WM_HWIN hItem;
    const GUI_FONT *pXbfFont;
    GestureType gesture_type;

    switch (pMsg->MsgId)
    {
    /*
     * 桌面窗口回调（EditModule.c 的 _cbfatherDialog）在 WM_PAINT 里把整屏
     * 刷成黑色，而本页原先所有 TEXT 文字色也是黑色、且没有任何背景/图片
     * 控件，结果是"黑底黑字"——整页看起来是纯黑屏，很容易被误认为
     * 没有切到中文页。这里自己画白色背景 + 醒目的深蓝标题条和边框，
     * 与前两个图片页形成明显区分，即使 XBF 字库完全不可用也能看出
     * 页面确实已经切换过来。
     */
    case WM_PAINT:
        GUI_SetBkColor(GUI_WHITE);
        GUI_Clear();
        GUI_SetColor(GUI_DARKBLUE);
        GUI_FillRect(0, 0, WIN_WIDTH - 1, 38);
        GUI_SetColor(GUI_LIGHTGRAY);
        GUI_FillRect(0, WIN_HEIGHT - 26, WIN_WIDTH - 1, WIN_HEIGHT - 1);
        GUI_SetColor(GUI_DARKBLUE);
        GUI_DrawRect(20, 72, WIN_WIDTH - 21, 168);
        break;

    case WM_INIT_DIALOG:
        pXbfFont = (const GUI_FONT *)FontStore_GUI_GetFont();

        /* 页面标题：白字显示在深蓝标题条上，不依赖 XBF 字库。
         * 顺带标出字库来源，方便确认是否落到了片内回退。 */
        hItem = WM_GetDialogItem(pMsg->hWin, ID_CHINESE_TITLE);
        TEXT_SetFont(hItem, GUI_FONT_16_1);
        if (FontStore_GUI_GetSource() == FONT_STORE_GUI_SRC_EXTERNAL)
        {
            snprintf(s_titleBuf, sizeof(s_titleBuf), "XBF Demo - W25Q128");
        }
        else
        {
            snprintf(s_titleBuf, sizeof(s_titleBuf), "XBF Demo - INTERNAL step=%d",
                     FontStore_GUI_GetStep());
        }
        TEXT_SetText(hItem, s_titleBuf);
        TEXT_SetTextAlign(hItem, GUI_TA_HCENTER | GUI_TA_VCENTER);
        TEXT_SetTextColor(hItem, GUI_WHITE);

        /* 中文主文本：杨凯凯；字库不可用时降级为可见的 ASCII 提示 */
        hItem = WM_GetDialogItem(pMsg->hWin, ID_CHINESE_TEXT);
        if (pXbfFont != NULL)
        {
            TEXT_SetFont(hItem, pXbfFont);
            TEXT_SetText(hItem, CN_GREETING);
        }
        else
        {
            TEXT_SetFont(hItem, GUI_FONT_16_1);
            snprintf(s_errBuf, sizeof(s_errBuf), "XBF FAIL step=%d src=%d",
                     FontStore_GUI_GetStep(), FontStore_GUI_GetSource());
            TEXT_SetText(hItem, s_errBuf);
        }
        TEXT_SetTextAlign(hItem, GUI_TA_HCENTER | GUI_TA_VCENTER);
        TEXT_SetTextColor(hItem, GUI_DARKBLUE);

        /* 中文副标题：中文显示测试 */
        hItem = WM_GetDialogItem(pMsg->hWin, ID_CHINESE_SUBTITLE);
        if (pXbfFont != NULL)
        {
            TEXT_SetFont(hItem, pXbfFont);
            TEXT_SetText(hItem, CN_SUBTITLE);
        }
        else
        {
            TEXT_SetFont(hItem, GUI_FONT_13_1);
            snprintf(s_idBuf, sizeof(s_idBuf), "W25Q128 ID=0x%06X",
                     FontStore_GUI_GetFlashID());
            TEXT_SetText(hItem, s_idBuf);
        }
        TEXT_SetTextAlign(hItem, GUI_TA_HCENTER | GUI_TA_VCENTER);
        TEXT_SetTextColor(hItem, GUI_BLACK);

        /* 操作提示：底部浅灰条上用深灰字 */
        hItem = WM_GetDialogItem(pMsg->hWin, ID_CHINESE_HINT);
        TEXT_SetFont(hItem, GUI_FONT_13_1);
        TEXT_SetText(hItem, "Swipe left/right to switch");
        TEXT_SetTextAlign(hItem, GUI_TA_HCENTER | GUI_TA_VCENTER);
        TEXT_SetTextColor(hItem, GUI_DARKGRAY);
        break;

    case APP_DISPLAY_KEY_MESSAGE_ID:
        gesture_type = (GestureType)((pMsg->Data.v >> 16) & 0xFF);

        switch (gesture_type)
        {
        case GESTURE_SWIPE_LEFT:
        case GESTURE_SWIPE_RIGHT:
            /* 左右滑由手势回调 OnGestureDetected 直接驱动切页，窗口回调不再重复处理 */
            goto ret;
        default:
            break;
        }
        break;

    default:
        WM_DefaultProc(pMsg);
        break;
    }

ret:
    return;
}

/*------------------------------ 创建页面 ----------------------------*/
WM_HWIN emwin_CreateChineseDisplay(void)
{
    return GUI_CreateDialogBox(_aChineseCreate, GUI_COUNTOF(_aChineseCreate),
                               _cbChinese, WM_HBKWIN, 0, 0);
}
