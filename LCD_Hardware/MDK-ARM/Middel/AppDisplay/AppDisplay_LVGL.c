#include "AppDisplay.h"

#if (APP_DISPLAY_SELECT == APP_DISPLAY_LVGL)

#include "Display_Port.h"

/*
 * LVGL 预留适配层。
 *
 * 当前不引入 LVGL 源码，只提供一组“可编译、可运行但不绘制控件”的空实现，
 * 用于验证切换宏后 app.c / 页面管理器不依赖 emWin。
 *
 * 后续接入 LVGL 时需要补充：
 *   - lv_init() / lv_display_create() / lv_tick_inc() / lv_timer_handler()
 *   - 把 AppDisplay_SendKeyEvent() 映射为 lv_event_send()
 *   - 在页面创建函数中返回 lv_obj_t*（强转为 AppDisplayHandle）
 */

static AppDisplayHandle AppDisplay_LVGL_DummyScreen(void)
{
    /* 非 0 表示创建成功；LVGL 接入后改为返回 lv_obj_t* */
    return (AppDisplayHandle)1;
}

void AppDisplay_Init(void)
{
    /* 物理屏幕仍然由 Display 层初始化 */
    DISPLAY_Init();
}

void AppDisplay_OnReady(void)
{
    /* 预留：LVGL 输入设备/显示设备注册 */
}

AppDisplayCreateFunc AppDisplay_GetScreenCreateFunc(uint32_t screenId)
{
    (void)screenId;
    return AppDisplay_LVGL_DummyScreen;
}

int AppDisplay_Process(int *pUpdated)
{
    /* 预留：lv_timer_handler() */
    (void)pUpdated;
    return 0;
}

void AppDisplay_Flush(void)
{
    /* LVGL 若使用自己的绘制缓冲，可在此处刷新到 DISPLAY 层 */
    DISPLAY_FlushFrame();
}

void AppDisplay_DeleteWindow(AppDisplayHandle hWindow)
{
    (void)hWindow;
    /* 预留：lv_obj_delete((lv_obj_t *)hWindow) */
}

void AppDisplay_InvalidateWindow(AppDisplayHandle hWindow)
{
    (void)hWindow;
    /* 预留：lv_obj_invalidate((lv_obj_t *)hWindow) */
}

void AppDisplay_SendKeyEvent(AppDisplayHandle hWindow, uint8_t event, int x, int y)
{
    (void)hWindow;
    (void)event;
    (void)x;
    (void)y;
    /* 预留：转换为 LVGL 的点击/手势事件 */
}

void AppDisplay_RefreshWidgetRect(AppDisplayHandle hItem, int padding)
{
    (void)hItem;
    (void)padding;
    /* LVGL 自带局部无效化，预留 */
}

void AppDisplay_RefreshMultiWidgetRect(const AppDisplayHandle *pItems, int count, int padding)
{
    (void)pItems;
    (void)count;
    (void)padding;
}

#endif /* (APP_DISPLAY_SELECT == APP_DISPLAY_LVGL) */
