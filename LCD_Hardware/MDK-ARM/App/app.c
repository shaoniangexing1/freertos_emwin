#include "app.h"
#include "stdlib.h"
#include "string.h"
#include "AppDisplay_Config.h"
#if (APP_FONT_STORE_ENABLE)
#include "FontStore_GUI.h"
#endif
#include "Inf_Beep.h"
#include "Inf_ES8388.h"
#include "ES8388_Debug.h"

/*
 * 应用主文件（App 层）。
 *
 * 本文件集中放所有 FreeRTOS 任务（LCD / Touch / Beep）的实现，以及页面
 * 管理器（页面链表、工厂默认数据、切页处理）与 app_start。任务宏、栈大小、
 * 优先级、句柄与入口声明集中在 app.h。
 * 供任务层调用的接口在 app.h 中声明，对应符号在本文件内为非 static。
 */

/*===============================================================
 *  全局变量（extern 声明在 app.h）
 *===============================================================*/
TaskHandle_t LCD_Task_Handler;
TaskHandle_t TOUCH_Task_Handler;
TaskHandle_t App_Beep_Task_Handler = NULL;
TaskHandle_t App_Music_Task_Handler = NULL;

AppDisplayHandle hPublicScreen = APP_DISPLAY_HANDLE_INVALID;
QueueHandle_t AppInputQueueHandle; // 与具体 UI 框架无关的输入事件队列

/*
 * 切页请求队列：每次滑动投递一个"目标节点指针"，LCD 任务逐条处理。
 * 之前用 xTaskNotify(eSetValueWithOverwrite) 只有一个值槽，连续快速滑动时
 * 后一条通知会覆盖前一条，中间的切页被整段吞掉（表现为"好几下无响应，
 * 然后突然切一次"）。队列保证每一滑都对应一次切页。
 */
QueueHandle_t gSwitchQueueHandle;

/*===============================================================
 *  页面链表 — 运行时节点池（循环双向链表）
 *===============================================================*/
#define APP_MAX_RUNTIME_NODES  8

static AppScreenNode *gpScreenListHead  = NULL;
AppScreenNode *gpCurrentScreen          = NULL;
/*
 * 按 screenId 升序保存节点指针，用于二分查找。
 * 链表负责页面顺序，索引负责按 ID 快速定位。
 */
static AppScreenNode *gScreenIndexById[APP_MAX_RUNTIME_NODES];
static uint32_t gScreenIndexCount = 0U;

/* 静态节点池：编译时确定数量，避免动态分配 */
static AppScreenNode gRuntimeNodes[APP_MAX_RUNTIME_NODES];
static uint8_t gNodeUsedBitmap = 0;

/* 预注册的静态节点（由 App_RegisterDefaultScreens 使用） */
static AppScreenNode gFrameScreenNode;
static AppScreenNode gWindowScreenNode;
static AppScreenNode gEditScreenNode;
static AppScreenNode gChineseScreenNode;

/*===============================================================
 *  工厂默认数据（决定默认顺序与默认隐藏状态）
 *===============================================================*/
const AppScreenFactoryItem gFactoryScreens[APP_SCREEN_COUNT_DEFAULT] = {
    { APP_SCREEN_ID_FRAME,   0U },
    { APP_SCREEN_ID_WINDOW,  0U },
    { APP_SCREEN_ID_CHINESE, 0U },  /* 文字/中文页，ID=3，参与左右滑 */
    { APP_SCREEN_ID_EDIT,    1U },  /* 编辑页 ID=4，隐藏，不参与左右滑 */
};

/*===============================================================
 *  左右滑动的页面顺序（显式列表）
 *
 *  手势层只产生 GESTURE_SWIPE_LEFT / RIGHT，页面切换由本表决定：
 *  左滑取下一项、右滑取上一项，到末尾/开头后循环。
 *  新增页面时只需把 ID 与节点一起加进下面两张表，就一定会出现
 *  在左右滑序列中，不再依赖循环链表 + isHidden 的间接判断。
 *
 *  当前顺序（与界面 ID 编号一致）：
 *    1 = FRAME(图片页1) -> 2 = WINDOW(图片页2) -> 3 = CHINESE(文字页) -> 回到 1
 *  EDIT 页（ID=4）设计上隐藏，不列入滑动序列。
 *===============================================================*/
static const uint32_t gSwipeScreenOrder[] = {
    APP_SCREEN_ID_FRAME,
    APP_SCREEN_ID_WINDOW,
    APP_SCREEN_ID_CHINESE,
};
#define APP_SWIPE_SCREEN_COUNT  (sizeof(gSwipeScreenOrder) / sizeof(gSwipeScreenOrder[0]))

/*
 * 与 gSwipeScreenOrder 一一对应的节点指针表。
 * 滑动切换直接用节点指针，不再"表里的 ID -> App_FindNodeById 二次查找"，
 * 从根上消除 ID 值/索引不一致导致切页被静默丢弃的问题。
 */
static AppScreenNode * const gSwipeNodeOrder[APP_SWIPE_SCREEN_COUNT] = {
    &gFrameScreenNode,
    &gWindowScreenNode,
    &gChineseScreenNode,
};

/*
 * 独立的滑动游标：显式记录"当前在滑动序列中的位置"。
 * 切页不读取 gpCurrentScreen 反推位置，也不经过 screenId / ID 索引 / 链表。
 */
static uint32_t s_swipeIndex = 0U;

/* 允许通过通知值（节点指针）切换的合法节点集合，用于校验通知值不是野指针 */
static AppScreenNode * const gKnownScreenNodes[APP_SCREEN_COUNT_DEFAULT] = {
    &gFrameScreenNode,
    &gWindowScreenNode,
    &gChineseScreenNode,
    &gEditScreenNode,
};

/*===============================================================
 *  函数声明
 *  供任务层调用的接口（见 app.h）为非 static；其余为页面管理内部函数。
 *===============================================================*/
void OnGestureDetected(GestureType type, int x, int y);

static AppScreenNode *App_AllocNode(void);
static void App_FreeNode(AppScreenNode *pNode);
static void App_DestroyAllNodes(void);
static void App_RebuildIdIndex(void);
static void App_BuildCircularList(const uint32_t *pIds, uint32_t count);
static void App_ApplyFactoryScreenFlags(void);
AppScreenNode *App_FindNodeById(uint32_t screenId);
void App_ProcessScreenSwitch(uint32_t notifyValue);
void App_RegisterDefaultScreens(void);
void App_BuildFactoryDefaultList(void);
BaseType_t App_SwitchBySwipe(int direction);
static AppScreenNode *App_FindKnownNodeByPointer(uint32_t value);
void App_SyncSwipeIndex(const AppScreenNode *pNode);
static BaseType_t App_PostSwitchRequest(const AppScreenNode *pNode);

/* GUI 局部刷新接口已迁移到 AppDisplay 抽象层，见 AppDisplay.h */

/*===============================================================
 *  节点池管理
 *===============================================================*/
static AppScreenNode *App_AllocNode(void)
{
    uint8_t i;
    for (i = 0; i < APP_MAX_RUNTIME_NODES; i++)
    {
        if ((gNodeUsedBitmap & (1U << i)) == 0)
        {
            gNodeUsedBitmap |= (1U << i);
            return &gRuntimeNodes[i];
        }
    }
    return NULL;
}

static void App_FreeNode(AppScreenNode *pNode)
{
    uint8_t i;
    for (i = 0; i < APP_MAX_RUNTIME_NODES; i++)
    {
        if (&gRuntimeNodes[i] == pNode)
        {
            gNodeUsedBitmap &= ~(1U << i);
            return;
        }
    }
}

static void App_DestroyAllNodes(void)
{
    gNodeUsedBitmap = 0;
    gpScreenListHead = NULL;
    gpCurrentScreen = NULL;
    gScreenIndexCount = 0U;
}

static void App_RebuildIdIndex(void)
{
    AppScreenNode *pNode;
    uint32_t count = 0U;
    uint32_t i;
    uint32_t j;

    gScreenIndexCount = 0U;

    if (gpScreenListHead == NULL)
    {
        return;
    }

    pNode = gpScreenListHead;
    do
    {
        if (count >= APP_MAX_RUNTIME_NODES)
        {
            break;
        }
        gScreenIndexById[count] = pNode;
        count++;
        pNode = pNode->next;
    } while (pNode != gpScreenListHead);

    for (i = 1U; i < count; i++)
    {
        AppScreenNode *pKey = gScreenIndexById[i];
        j = i;
        while ((j > 0U) && (gScreenIndexById[j - 1U]->screenId > pKey->screenId))
        {
            gScreenIndexById[j] = gScreenIndexById[j - 1U];
            j--;
        }
        gScreenIndexById[j] = pKey;
    }

    gScreenIndexCount = count;
}

static void App_ApplyFactoryScreenFlags(void)
{
    uint32_t i;

    for (i = 0U; i < APP_SCREEN_COUNT_DEFAULT; i++)
    {
        AppScreenNode *pNode = App_FindNodeById(gFactoryScreens[i].screenId);
        if (pNode != NULL)
        {
            pNode->isHidden = gFactoryScreens[i].isHidden;
        }
    }
}

/*===============================================================
 *  循环链表构建
 *
 *  pIds: screenId 数组
 *  count: 数组长度（不超过 APP_MAX_RUNTIME_NODES）
 *
 *  构建顺序: gFrameScreenNode -> 新节点或 gWindowScreenNode
 *===============================================================*/
static void App_BuildCircularList(const uint32_t *pIds, uint32_t count)
{
    AppScreenNode *pFirst = NULL;
    AppScreenNode *pPrev = NULL;
    uint32_t i;

    App_DestroyAllNodes();

    for (i = 0; i < count; i++)
    {
        AppScreenNode *pNode = NULL;

        if (pIds[i] == APP_SCREEN_ID_FRAME)
        {
            pNode = &gFrameScreenNode;
        }
        else if (pIds[i] == APP_SCREEN_ID_WINDOW)
        {
            pNode = &gWindowScreenNode;
        }
        else if (pIds[i] == APP_SCREEN_ID_EDIT)
        {
            pNode = &gEditScreenNode;
        }
        else if (pIds[i] == APP_SCREEN_ID_CHINESE)
        {
            pNode = &gChineseScreenNode;
        }
        else
        {
            continue;
        }

        /*
         * 这里只重建链表关系，不改动节点的业务属性。
         * 例如 isHidden 由注册阶段决定，构链阶段应保持原值。
         */
        pNode->prev = NULL;
        pNode->next = NULL;

        if (pFirst == NULL)
        {
            pFirst = pNode;
        }
        if (pPrev != NULL)
        {
            pPrev->next = pNode;
            pNode->prev = pPrev;
        }
        pPrev = pNode;
    }

    if ((pPrev != NULL) && (pFirst != NULL))
    {
        pPrev->next = pFirst;
        pFirst->prev = pPrev;
    }

    gpScreenListHead = pFirst;
    gpCurrentScreen = pFirst;
    App_RebuildIdIndex();
}

/*===============================================================
 *  页面注册（供启动时注册 Frame/Window 节点使用）
 *===============================================================*/
BaseType_t App_RegisterScreen(AppScreenNode *pNode, uint32_t screenId, AppDisplayCreateFunc create)
{
    if (pNode == NULL || create == NULL)
    {
        return pdFAIL;
    }

    /*
     * isHidden 默认清零。
     * 某些页面（如调试/编辑页）可以在注册后单独改成 1，
     * 这样它仍然存在于链表和 ID 索引里，但前后翻页会自动跳过。
     */
    pNode->screenId = screenId;
    pNode->create   = create;
    pNode->isHidden = 0U;
    pNode->prev     = NULL;
    pNode->next     = NULL;

    return pdPASS;
}

AppScreenNode *App_FindNodeById(uint32_t screenId)
{
    int32_t left = 0;
    int32_t right = (int32_t)gScreenIndexCount - 1;

    /*
     * 二分查找只依赖 gScreenIndexById[]，
     * 不依赖链表物理位置，因此查找复杂度为 O(logN)。
     */
    while (left <= right)
    {
        int32_t mid = left + ((right - left) / 2);
        uint32_t midId = gScreenIndexById[mid]->screenId;

        if (midId == screenId)
        {
            return gScreenIndexById[mid];
        }
        if (midId < screenId)
        {
            left = mid + 1;
        }
        else
        {
            right = mid - 1;
        }
    }

    return NULL;
}


/*
 * 无条件按工厂默认数据构建 4 页循环链，不依赖 Flash 持久化内容。
 * 工厂默认数据是编译期常量，构链结果确定：
 *   FRAME -> WINDOW -> CHINESE -> EDIT(隐藏) -> 回到 FRAME
 */
void App_BuildFactoryDefaultList(void)
{
    uint32_t factoryIds[APP_SCREEN_COUNT_DEFAULT];
    uint32_t i;

    for (i = 0U; i < APP_SCREEN_COUNT_DEFAULT; i++)
    {
        factoryIds[i] = gFactoryScreens[i].screenId;
    }
    App_BuildCircularList(factoryIds, APP_SCREEN_COUNT_DEFAULT);
    App_ApplyFactoryScreenFlags();
}


/*
 * 校验通知值是否是某个合法节点指针。
 * 旧通知值（1/2 这类小整数 ID）与野指针都会被排除，不会解引用。
 */
static AppScreenNode *App_FindKnownNodeByPointer(uint32_t value)
{
    uint32_t i;

    if (value < (uint32_t)APP_SCREEN_COUNT_DEFAULT)
    {
        return NULL;
    }
    for (i = 0U; i < APP_SCREEN_COUNT_DEFAULT; i++)
    {
        if ((uint32_t)(uintptr_t)gKnownScreenNodes[i] == value)
        {
            return gKnownScreenNodes[i];
        }
    }
    return NULL;
}

/* 把滑动游标同步到指定节点，保证随后左右滑从该页接续 */
void App_SyncSwipeIndex(const AppScreenNode *pNode)
{
    uint32_t i;

    for (i = 0U; i < APP_SWIPE_SCREEN_COUNT; i++)
    {
        if (gSwipeNodeOrder[i] == pNode)
        {
            s_swipeIndex = i;
            return;
        }
    }
    /* 节点不在滑动序列（如 EDIT 编辑页）：下次左滑从序列首项之后接续 */
    s_swipeIndex = 0U;
}

/*
 * 投递一次切页请求（目标节点指针）。
 * 队列满时丢弃最旧一条再投递，保证"最新一次滑动"一定生效，
 * 也不会像单槽任务通知那样把整段连滑合并成一次切页。
 */
static BaseType_t App_PostSwitchRequest(const AppScreenNode *pNode)
{
    uint32_t target;

    if ((pNode == NULL) || (gSwitchQueueHandle == NULL))
    {
        return pdFAIL;
    }

    target = (uint32_t)(uintptr_t)pNode;
    if (xQueueSend(gSwitchQueueHandle, &target, 0U) != pdPASS)
    {
        uint32_t dropped;
        if (xQueueReceive(gSwitchQueueHandle, &dropped, 0U) == pdPASS)
        {
            (void)xQueueSend(gSwitchQueueHandle, &target, 0U);
        }
    }
    return pdPASS;
}

/*
 * 按显式滑动顺序表切换：direction >= 0 为左滑（下一项），< 0 为右滑（上一项）。
 *
 * 用独立的 s_swipeIndex 游标推进位置，直接取 gSwipeNodeOrder[] 里的目标节点；
 * 不读取 gpCurrentScreen 反推位置，不经过 screenId / ID 索引 / 循环链表。
 * 通知值直接携带目标节点指针，LCD 任务据此创建页面。
 */
BaseType_t App_SwitchBySwipe(int direction)
{
    AppScreenNode *pTarget;

    /*
     * 本函数现在由手势回调（触摸任务上下文）直接调用，因此只做两件事：
     * 推进游标、把目标节点指针投递到切页队列。
     * 不再读写 gpCurrentScreen（那是 LCD 任务的职责），也不再调用
     * App_BuildFactoryDefaultList() 重建链表（节点均为静态注册，启动后
     * create 必然有效），保证跨任务调用安全。
     */
    if (direction >= 0)
    {
        s_swipeIndex = (s_swipeIndex + 1U) % APP_SWIPE_SCREEN_COUNT;
    }
    else
    {
        s_swipeIndex = (s_swipeIndex + APP_SWIPE_SCREEN_COUNT - 1U)
                       % APP_SWIPE_SCREEN_COUNT;
    }

    pTarget = gSwipeNodeOrder[s_swipeIndex];
    if ((pTarget == NULL) || (pTarget->create == NULL))
    {
        return pdFAIL;
    }

    return App_PostSwitchRequest(pTarget);
}


/*===============================================================
 *  默认页面注册
 *
 *  将四个静态页面节点注册到链表。
 *  注意：这里不构建循环，仅注册节点；
 *  循环由 App_BuildFactoryDefaultList() 按工厂默认数据构建。
 *===============================================================*/
void App_RegisterDefaultScreens(void)
{
    /*
     * 页面创建函数由应用显示中间层提供：
     *   emWin 配置下返回 emwin_CreateXXX；
     *   LVGL  配置下返回 LVGL 页面创建函数（当前为预留空实现）。
     */
    App_RegisterScreen(&gFrameScreenNode, APP_SCREEN_ID_FRAME,
                       AppDisplay_GetScreenCreateFunc(APP_SCREEN_ID_FRAME));
    App_RegisterScreen(&gWindowScreenNode, APP_SCREEN_ID_WINDOW,
                       AppDisplay_GetScreenCreateFunc(APP_SCREEN_ID_WINDOW));
    App_RegisterScreen(&gEditScreenNode, APP_SCREEN_ID_EDIT,
                       AppDisplay_GetScreenCreateFunc(APP_SCREEN_ID_EDIT));
    App_RegisterScreen(&gChineseScreenNode, APP_SCREEN_ID_CHINESE,
                       AppDisplay_GetScreenCreateFunc(APP_SCREEN_ID_CHINESE));

    /* 编辑框页面保留在链表里，允许按 ID 打开，但常规前后翻页时跳过。 */
    gEditScreenNode.isHidden = 1U;
}

/*===============================================================
 *  页面切换统一处理
 *===============================================================*/
void App_ProcessScreenSwitch(uint32_t notifyValue)
{
    AppScreenNode *pTargetScreen;

    /*
     * 主路径：通知值就是目标节点指针。
     * 用合法节点集合校验，绝不解引用野指针，也完全不经过 screenId / ID 索引。
     */
    pTargetScreen = App_FindKnownNodeByPointer(notifyValue);


    /* 最后兜底：用切换方已设好的 gpCurrentScreen */
    if ((pTargetScreen == NULL) || (pTargetScreen->create == NULL))
    {
        pTargetScreen = gpCurrentScreen;
    }
    if ((pTargetScreen == NULL) || (pTargetScreen->create == NULL))
    {
        return;
    }

    /* 游标只由手势回调（App_SwitchBySwipe）推进，此处不回写，
     * 保证跨任务共享状态单一写者。 */
    gpCurrentScreen = pTargetScreen;

    AppDisplay_DeleteWindow(hPublicScreen);
    hPublicScreen = APP_DISPLAY_HANDLE_INVALID;
    (void)AppDisplay_Process(NULL);

    hPublicScreen = gpCurrentScreen->create();
    AppDisplay_InvalidateWindow(hPublicScreen);
    (void)AppDisplay_Process(NULL);

    /*
     * 切页是整屏变更，绘制完成后由本函数直接提交帧，不再把刷新时机
     * 外泄给主循环的 guiUpdated 推断标志。
     *
     * 本项目用自定义 LIN 类驱动（GUIDRV_ST7789_API）：GUI_Exec() 只把
     * 窗口画进 RAM 显存 s_frameBuffer，不碰 SPI；emWin 的标准帧提交通道
     * （LCD_X_SHOWBUFFER / GUI_MULTIBUF / GUI_X_ExecIdle）都未启用，
     * 所以"显存 -> 屏幕"这一步必须由应用层显式完成。
     * GUI_Exec() 的返回值只表示"本轮执行过 WM 任务"，并非显存脏标记，
     * 不能用来推断切页后该不该刷屏。
     */
    AppDisplay_Flush();
}

/*===============================================================
 *  FreeRTOS 任务实现（全部集中在 app.c）
 *
 *  LCD_task       —— 显示/页面调度：UI 与字库初始化、首屏、切页队列、
 *                     输入事件分发、GUI 刷新与喂狗。
 *  Touch_task     —— FT6236 周期采样 + INT 加速，驱动手势状态机。
 *  App_Beep_Task  —— 有源蜂鸣器生日歌节奏播放（低优先级，全 vTaskDelay 让出）。
 *
 *  栈大小/优先级/句柄/入口声明见 app.h，业务分层仍遵循
 *  App（本文件）→ Inf → BSP，本文件不直接操作硬件寄存器。
 *===============================================================*/

/*---------------------------------------------------------------
 *  LCD 显示任务
 *---------------------------------------------------------------*/
void LCD_task(void *pvParameters)
{
    uint32_t notifyValue = 0;
    AppDisplayEvent guiMsg = {0};
    BaseType_t queueResult = pdFALSE;

    (void)pvParameters;

    /*
     * UI 框架相关初始化全部交给 AppDisplay 抽象层：
     *   emWin 下会执行 LCD_X_Config + GUI_Init；
     *   LVGL  下会执行 DISPLAY_Init（LVGL 本体初始化在预留适配层中补充）。
     */
    AppDisplay_Init();

#if (APP_FONT_STORE_ENABLE)
    /* 外部字库：初始化 W25Q128 + 首次写入 XBF 字库 + 创建 emWin 字体。
     * 必须在 GUI_Init（由 AppDisplay_Init 完成）之后调用。 */
    (void)FontStore_GUI_Init();
#endif

    Gesture_Init(OnGestureDetected);
    AppDisplay_OnReady();

    /* 1. 先注册 Frame/Window 两个已知节点 */
    App_RegisterDefaultScreens();

    /* 2. 无条件按工厂默认构建 4 页循环链（不再读 Flash 持久化数据） */
    App_BuildFactoryDefaultList();

    /* 2c. 启动首屏直接显示中文文字页：上电即可确认该页能正常绘制。
     *     之后左右滑仍在 FRAME / WINDOW / CHINESE 之间循环（EDIT 隐藏跳过）。 */
    {
        AppScreenNode *pStartup = App_FindNodeById(APP_SCREEN_ID_CHINESE);
        if (pStartup != NULL)
        {
            gpCurrentScreen = pStartup;
            /* 首屏是文字页，游标必须同步到它，否则第一次滑动会从 1/2 起步 */
            App_SyncSwipeIndex(pStartup);
        }
    }

    /* 3. 显示第一个页面 */
    if (gpCurrentScreen != NULL)
    {
        hPublicScreen = gpCurrentScreen->create();
        AppDisplay_InvalidateWindow(hPublicScreen);
    }

    (void)AppDisplay_Process(NULL);
    AppDisplay_Flush();

    while (1)
    {
        int guiUpdated = 0;

        /* 逐条处理本轮所有切页请求：每滑一次就切一页，不合并、不覆盖。
         * 单槽任务通知会让连续滑动的中间几次静默丢失。 */
        while (xQueueReceive(gSwitchQueueHandle, &notifyValue, 0U) == pdTRUE)
        {
            App_ProcessScreenSwitch(notifyValue);
        }

        queueResult = xQueueReceive(AppInputQueueHandle, &guiMsg, pdMS_TO_TICKS(2));
        if (queueResult == pdTRUE)
        {
            switch (guiMsg.type)
            {
            case APP_DISPLAY_EVENT_KEY:
                AppDisplay_SendKeyEvent(hPublicScreen, guiMsg.event, guiMsg.x, guiMsg.y);
                break;
            case APP_DISPLAY_EVENT_MODBUS:
                break;
            default:
                break;
            }
        }

        (void)AppDisplay_Process(&guiUpdated);

        if (guiUpdated)
        {
            AppDisplay_Flush();
        }

        HAL_IWDG_Refresh(&hiwdg);
        /* 有事件时只让出 CPU，不再固定延时；空闲时才短延时降低功耗。
         * 原来固定 10ms 延时会在切页后白白拖慢下一帧的响应。 */
        if ((guiUpdated == 0) && (queueResult != pdTRUE))
        {
            vTaskDelay(pdMS_TO_TICKS(1));
        }
        else
        {
            taskYIELD();
        }
    }
}

/*---------------------------------------------------------------
 *  触摸采样任务
 *---------------------------------------------------------------*/
/* 读取一次触摸并驱动手势状态机。
 * 采样由 Touch_task 周期性调用（INT 只用于提前唤醒），保证按下沿与释放沿
 * 一定会被捕获，不依赖某一次中断唤醒时的采样时机。 */
static void Touch_SampleAndDispatch(void)
{
    /* 消费中断标志（可能已被清，清一次即可，无副作用） */
    TPR_Structure.TouchSta &= (uint8_t)~TP_COORD_UD;

    FT6236_Scan();
    Gesture_Update((TPR_Structure.TouchSta & TP_PRES_DOWN) != 0U,
                   (int)TPR_Structure.x[0], (int)TPR_Structure.y[0]);
}

void Touch_task(void *pvParameters)
{
    (void)pvParameters;

    /*
     * 固定周期采样 + INT 加速唤醒。
     *
     * 旧实现：ulTaskNotifyTake(pdTRUE, portMAX_DELAY) 无限阻塞，每次通知只采样一次。
     * FT6236 的 INT 是边沿触发，按下瞬间若这一次采样恰好落在芯片尚未稳定的
     * 空闲帧（触点数=0），状态机收到 (false,...) 不动作，而通知已被 pdTRUE 消费；
     * 随后 while(PRES_DOWN) 因读到 0 直接退出，整个按下沿被吞掉 —— 表现就是
     * 点某个按钮没反应，点另一个按钮后又"恢复"的交叉现象。
     *
     * 新实现：无论有没有通知，每 TOUCH_SAMPLE_INTERVAL_MS 都采样一次；
     * INT 通知只把下一次采样提前，提升跟手性。这样沿的捕获不再依赖单次时机。
     */
    while (1)
    {
        Touch_SampleAndDispatch();

        /* 有通知则立即进入下一轮采样（加速响应），否则等到采样周期到。
         * pdTRUE 清空累计通知，避免多次通知造成空转。 */
        (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(TOUCH_SAMPLE_INTERVAL_MS));
    }
}

/*---------------------------------------------------------------
 *  蜂鸣器播放任务 —— 生日歌节奏版（有源蜂鸣器）
 *
 *  有源蜂鸣器频率固定、不可变调，只能用"响/停时长"表达节奏。
 *  播放任务是全 vTaskDelay 让出的低优先级任务，不抢占 LCD(2)/Touch(3)。
 *---------------------------------------------------------------*/
typedef struct
{
    uint16_t onMs;   /* 本音符响的时长 */
    uint16_t offMs;  /* 本音符之后停顿的时长（句尾更长） */
} BeepNote;

/* 一拍的时长（毫秒）。想唱快一点调小、慢一点调大。
 * 当前 4ms/拍（用户 2026-12-17 上板调试值）。
 * 提示：4ms 太短、音符几乎连成一片；正常生日歌节奏建议 300~500ms/拍。 */
#define BEEP_BEAT_MS   4U

/*
 * 《祝你生日快乐》节奏表（4 句，每句 6 个音）
 *   每句音符时值：0.5 0.5 1 1 1 2（拍）
 *   有源蜂鸣器所有音高相同，仅靠长短区分。
 */
static const BeepNote s_birthdayNotes[] =
{
    /* 第 1 句：祝你生日快乐 */
    {BEEP_BEAT_MS / 2U, 40U}, {BEEP_BEAT_MS / 2U, 40U},
    {BEEP_BEAT_MS,      40U}, {BEEP_BEAT_MS,      40U},
    {BEEP_BEAT_MS,      40U}, {BEEP_BEAT_MS * 2U, 200U},

    /* 第 2 句：祝你生日快乐 */
    {BEEP_BEAT_MS / 2U, 40U}, {BEEP_BEAT_MS / 2U, 40U},
    {BEEP_BEAT_MS,      40U}, {BEEP_BEAT_MS,      40U},
    {BEEP_BEAT_MS,      40U}, {BEEP_BEAT_MS * 2U, 200U},

    /* 第 3 句：祝你生日快乐 */
    {BEEP_BEAT_MS / 2U, 40U}, {BEEP_BEAT_MS / 2U, 40U},
    {BEEP_BEAT_MS,      40U}, {BEEP_BEAT_MS,      40U},
    {BEEP_BEAT_MS,      40U}, {BEEP_BEAT_MS * 2U, 200U},

    /* 第 4 句：祝你生日快乐（结尾音略长，表示结束） */
    {BEEP_BEAT_MS / 2U, 40U}, {BEEP_BEAT_MS / 2U, 40U},
    {BEEP_BEAT_MS,      40U}, {BEEP_BEAT_MS,      40U},
    {BEEP_BEAT_MS,      40U}, {BEEP_BEAT_MS * 3U, 400U},
};

#define BEEP_NOTE_COUNT  (sizeof(s_birthdayNotes) / sizeof(s_birthdayNotes[0]))

void App_Beep_PlayBirthday(void)
{
    uint32_t i;

    for (i = 0U; i < BEEP_NOTE_COUNT; i++)
    {
        BEEP_On();
        vTaskDelay(pdMS_TO_TICKS(s_birthdayNotes[i].onMs));

        BEEP_Off();
        if (s_birthdayNotes[i].offMs > 0U)
        {
            vTaskDelay(pdMS_TO_TICKS(s_birthdayNotes[i].offMs));
        }
    }

    /* 收尾确保关断（防止中途被打断留下长响） */
    BEEP_Off();
}

void App_Beep_RequestPlay(void)
{
    if (App_Beep_Task_Handler != NULL)
    {
        (void)xTaskNotifyGive(App_Beep_Task_Handler);
    }
}

void App_Beep_Task(void *pvParameters)
{
    (void)pvParameters;

    BEEP_Init();
    App_Beep_Task_Handler = xTaskGetCurrentTaskHandle();

#if APP_BEEP_AUTO_PLAY_ON_BOOT
    /* 稍等系统稳定（字库初始化等）后再播放一遍，避免上电阶段抢资源 */
    vTaskDelay(pdMS_TO_TICKS(1500U));
    App_Beep_PlayBirthday();
#endif

    for (;;)
    {
        /* 等待其他任务请求重播；播放过程本身不占用 CPU */
        (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        App_Beep_PlayBirthday();
    }
}

/*---------------------------------------------------------------
 *  ES8388 音乐播放 —— 生日歌真旋律（无源喇叭）
 *
 *  与上面有源蜂鸣器的"节奏版"不同：这里通过 ES8388 DAC + SAI 输出
 *  真正的正弦波音符，音高准确，能听出 Do/Re/Mi 旋律。
 *  App 层只负责音符表、节拍和 PCM 生成，硬件配置全在 Inf/BSP 层。
 *---------------------------------------------------------------*/

/* 音符频率（Hz，C4 中音区）。0 表示休止符 */
#define NOTE_G4   392.00F
#define NOTE_A4   440.00F
#define NOTE_B4   493.88F
#define NOTE_C5   523.25F
#define NOTE_D5   587.33F
#define NOTE_F5   698.46F
#define NOTE_G5   783.99F

/* 《祝你生日快乐》音符 + 时值（单位：拍）。
 * 4 句：5 5 6 5 1' 7 | 5 5 6 5 2' 1' | 5 5 5' 1' 7 6 | 4' 4' 1' 7 2' 1'
 * 时值：0.5 0.5 1 1 1 2（每句）；末句最后一音 3 拍收尾。 */
typedef struct
{
    float  freq;    /* 0 = 休止符 */
    float  beats;   /* 时值（拍） */
} MusicNote;

static const MusicNote s_birthdayMelody[] =
{
    /* 第1句：祝你生日快乐 */
    {NOTE_G4, 0.5F}, {NOTE_G4, 0.5F}, {NOTE_A4, 1.0F}, {NOTE_G4, 1.0F},
    {NOTE_C5, 1.0F}, {NOTE_B4, 2.0F},
    /* 第2句 */
    {NOTE_G4, 0.5F}, {NOTE_G4, 0.5F}, {NOTE_A4, 1.0F}, {NOTE_G4, 1.0F},
    {NOTE_D5, 1.0F}, {NOTE_C5, 2.0F},
    /* 第3句 */
    {NOTE_G4, 0.5F}, {NOTE_G4, 0.5F}, {NOTE_G5, 1.0F}, {NOTE_C5, 1.0F},
    {NOTE_B4, 1.0F}, {NOTE_A4, 2.0F},
    /* 第4句 */
    {NOTE_F5, 0.5F}, {NOTE_F5, 0.5F}, {NOTE_C5, 1.0F}, {NOTE_B4, 1.0F},
    {NOTE_D5, 1.0F}, {NOTE_C5, 3.0F},
    /* 结束休止，避免尾音突断 */
    {0.0F, 1.0F},
};
#define MELODY_NOTE_COUNT  (sizeof(s_birthdayMelody) / sizeof(s_birthdayMelody[0]))
#define MUSIC_BEAT_MS      400U    /* 一拍时长：400ms → 约 150 BPM 偏慢，旋律清晰 */

/* 每块的立体声采样点数。ES8388_SAMPLE_RATE=48000，
 * 每点 4 字节(L+R)，单块 512 点=2KB，栈内分配可接受。 */
#define MUSIC_CHUNK_SAMPLES  512U

/* 【已停用：阻塞轮询播放，改用下方 DMA 双缓冲】保留源码供对照，#if 0 不编译。
 * 原方案每 512 帧阻塞 HAL_SAI_Transmit，打日志/被抢占即 FIFO underrun → 滋滋声。 */
#if 0
/* 生成并发送一个音符：按 beats 时长，分块生成正弦 PCM 送 SAI。
 * 用相位累加器（phase/freq 递推）保证频率准确，避免查表量化误差。 */
static void App_Music_PlayNote(float freq, float beats)
{
    uint16_t pcm[MUSIC_CHUNK_SAMPLES * 2U];   /* 立体声交错 L,R */
    uint32_t remainSamples;
    uint32_t totalSamples;
    uint32_t chunk;
    uint32_t i;
    uint32_t txFail = 0U;
    float phase = 0.0F;
    float phaseStep;
    float amplitude;

    /* 本音符总采样点数 = 采样率 × 秒数 */
    remainSamples = (uint32_t)((float)ES8388_SAMPLE_RATE *
                              (beats * (float)MUSIC_BEAT_MS) / 1000.0F);
    if (remainSamples == 0U)
    {
        return;
    }
    totalSamples = remainSamples;

    /* 每个采样点的相位增量 = 2π × freq / fs */
    phaseStep = 6.2831853F * freq / (float)ES8388_SAMPLE_RATE;
    /* 幅度取 0~12000，留出余量避免削顶（16bit 满量程 32767） */
    amplitude = (freq > 0.0F) ? 12000.0F : 0.0F;

    while (remainSamples > 0U)
    {
        chunk = (remainSamples > MUSIC_CHUNK_SAMPLES) ?
                MUSIC_CHUNK_SAMPLES : remainSamples;

        for (i = 0U; i < chunk; i++)
        {
            int32_t sample;

            if (freq > 0.0F)
            {
                /* sin 值域 [-1,1] → [-amplitude, amplitude]（AC6 硬件 FPU） */
                extern float sinf(float);
                sample = (int32_t)(sinf(phase) * amplitude);
                phase += phaseStep;
                if (phase >= 6.2831853F)
                {
                    phase -= 6.2831853F;
                }
            }
            else
            {
                sample = 0;   /* 休止符：静音 */
            }

            pcm[i * 2U]     = (uint16_t)(int16_t)sample;  /* 左 */
            pcm[i * 2U + 1U] = (uint16_t)(int16_t)sample; /* 右 */
        }

        /* 发送返回值不再丢弃：统计失败，便于日志定位 SAI 送数问题 */
        if (ES8388_PlayPCM(pcm, chunk, 1000U) != 0U)
        {
            txFail++;
        }
        remainSamples -= chunk;
    }

    ES_PLAY_DBG("[ES][PLAY] note f=%luHz beats=%.2f samples=%lu txFail=%lu",
                (unsigned long)freq, beats, (unsigned long)totalSamples, (unsigned long)txFail);
}
#endif /* 阻塞轮询播放已停用 */

/* 诊断用持续单音：直接构造满幅正弦 PCM 连续发送，绕开音符表/相位递推，
 * 用于一锤定音判定"硬件链路 vs 旋律数据"。
 *   mode=1：1kHz 正弦；mode=2：方波（每半周期正负满幅跳变）。
 * 若能听到持续音 → CODEC/功放/时钟/数据通路全正常，问题在生日歌数据生成；
 * 若仍只有 pop → 锁定硬件输出级或 MCLK。 */
static void App_Music_DiagTone(uint8_t mode)
{
    uint16_t pcm[MUSIC_CHUNK_SAMPLES * 2U];
    uint32_t i;
    uint32_t blk;
    float phase = 0.0F;
    const float freq = 1000.0F;
    const float phaseStep = 6.2831853F * freq / (float)ES8388_SAMPLE_RATE;
    const uint32_t totalBlks = (uint32_t)((float)ES8388_SAMPLE_RATE * 5.0F /
                                          (float)MUSIC_CHUNK_SAMPLES);  /* 5 秒 */

    ES_DBG("[ES][DIAG] === DIAG TONE mode=%u (%s) start, %lu blocks ===",
           mode, (mode == 2U) ? "SQUARE" : "1kHz SINE", (unsigned long)totalBlks);

    for (blk = 0U; blk < totalBlks; blk++)
    {
        for (i = 0U; i < MUSIC_CHUNK_SAMPLES; i++)
        {
            int16_t v;
            if (mode == 2U)
            {
                v = (phase < 3.14159265F) ? 20000 : -20000;  /* 方波 */
            }
            else
            {
                extern float sinf(float);
                v = (int16_t)(sinf(phase) * 20000.0F);        /* 满幅正弦 */
            }
            phase += phaseStep;
            if (phase >= 6.2831853F)
            {
                phase -= 6.2831853F;
            }
            pcm[i * 2U]     = (uint16_t)v;  /* L */
            pcm[i * 2U + 1U] = (uint16_t)v; /* R */
        }
        (void)ES8388_PlayPCM(pcm, MUSIC_CHUNK_SAMPLES, 1000U);
        /* 每 1 秒打一次快照，观察播放中寄存器/SAI 状态是否变化。
         * 注意：快照本身含多次 I2C 读+串口打印，会阻塞送数，验证 underrun 时
         * 用 ES8388_PLAY_LOG 静默；若要看中间状态请临时设 ES8388_PLAY_LOG=1。 */
#if ES8388_PLAY_LOG
        if ((blk % (ES8388_SAMPLE_RATE / MUSIC_CHUNK_SAMPLES)) == 0U)
        {
            ES8388_DumpRegs("TONE");
        }
#endif
    }
    ES_DBG("[ES][DIAG] === DIAG TONE end ===");
}

/*===============================================================
 *  高可闻度音阶判定（APP_MUSIC_BEEP_TEST）
 *
 *  用户 14:42 反馈"300ms 完全听不出来"。此前日志已证明数字链路全通
 *  （SR 全 0 错误、FLVL=2、DMA 中断与 50ms refill 稳定），手册核对
 *  REG17(16bit I2S)/REG27/2A(LD2LO=1)/REG04/REG19 全对，SAI
 *  FrameLength=64 与手册 "LRCK/SCLK ratio normally 64" 一致。
 *  故软件配置已到底，剩下只可能是"输出可闻度"，本版一次测掉：
 *    ① 前置 1kHz 连续长音 2s —— 复刻此前唯一明确出声过的内容，
 *       作为链路/听感校准基准；
 *    ② C 大调 1~7 音阶，每音 300→600ms、间隔 200→100ms；
 *    ③ 波形由纯正弦改带限方波（sin + 0.3·sin3 + 0.15·sin5），
 *       谐波丰富，无源小喇叭 + 耦合电容下比纯正弦响得多、音高更可辨；
 *    ④ 音量 20→30(0dB)、幅度 25000→30000，做上限判定。
 *  仍走 GPDMA 双缓冲，流程不变。
 *===============================================================*/
#if APP_MUSIC_BEEP_TEST
/* C 大调 1~7（高八度，便于无源小喇叭播放音高） */
static const float s_scaleFreq[7] =
{
    523.25F, 587.33F, 659.25F, 698.46F, 783.99F, 880.00F, 987.77F
};
#define BEEP_SCALE_COUNT    7U
#define BEEP_HZ             s_scaleFreq[0]   /* 阻塞对照路径用的固定音 */
#define BEEP_BASE_HZ        1000.0F          /* 前置基准长音 */
#define BEEP_BASE_MS        2000U
#define BEEP_AMPLITUDE      30000.0F
#define BEEP_ON_MS          600U             /* 每个音节 600ms */
#define BEEP_ATTACK_MS      5U
#define BEEP_RELEASE_MS     10U
#define BEEP_GAP_MS         100U             /* 音间隔 */
#define BEEP_PERIOD_MS      (BEEP_ON_MS + BEEP_GAP_MS)
#define BEEP_COUNT          BEEP_SCALE_COUNT
#define BEEP_ON_FRAMES      (ES8388_SAMPLE_RATE * BEEP_ON_MS / 1000U)
#define BEEP_ATTACK_FRAMES  (ES8388_SAMPLE_RATE * BEEP_ATTACK_MS / 1000U)
#define BEEP_RELEASE_FRAMES (ES8388_SAMPLE_RATE * BEEP_RELEASE_MS / 1000U)
#define BEEP_PERIOD_FRAMES  (ES8388_SAMPLE_RATE * BEEP_PERIOD_MS / 1000U)
#define BEEP_BASE_FRAMES    (ES8388_SAMPLE_RATE * BEEP_BASE_MS / 1000U)
#define BEEP_TOTAL_FRAMES   (BEEP_BASE_FRAMES + BEEP_PERIOD_FRAMES * BEEP_COUNT)

#if APP_MUSIC_BEEP_BLOCKING
/* 对照路径：阻塞送数（A/B 对照已完成，默认关闭）。
 * 热路径严格无 printf（printf 单行 5~7ms 会让 SAI FIFO 83us 排空）。 */
static void App_Music_PlayBeepBlocking(void)
{
    uint16_t pcm[MUSIC_CHUNK_SAMPLES * 2U];
    uint32_t frame = 0U;
    uint32_t totalFrames = BEEP_PERIOD_FRAMES * BEEP_COUNT;
    float phase = 0.0F;
    const float phaseStep = 6.2831853F * BEEP_HZ / (float)ES8388_SAMPLE_RATE;

    ES8388_ClearSAIFlags();
    ES_DBG("[ES][BEEP] === BLOCKING path: %uHz %ums on / %ums period x%u amp=%u ===",
           (unsigned)BEEP_HZ, (unsigned)BEEP_ON_MS, (unsigned)BEEP_PERIOD_MS,
           (unsigned)BEEP_COUNT, (unsigned)BEEP_AMPLITUDE);

    while (frame < totalFrames)
    {
        uint32_t chunk = totalFrames - frame;
        uint32_t i;
        if (chunk > MUSIC_CHUNK_SAMPLES)
        {
            chunk = MUSIC_CHUNK_SAMPLES;
        }
        for (i = 0U; i < chunk; i++)
        {
            uint32_t pos = (frame + i) % BEEP_PERIOD_FRAMES;
            int16_t v = 0;
            if (pos < BEEP_ON_FRAMES)
            {
                extern float sinf(float);
                v = (int16_t)(sinf(phase) * BEEP_AMPLITUDE);
                phase += phaseStep;
                if (phase >= 6.2831853F)
                {
                    phase -= 6.2831853F;
                }
            }
            pcm[i * 2U]      = (uint16_t)v;   /* L */
            pcm[i * 2U + 1U] = (uint16_t)v;   /* R */
        }
        (void)ES8388_PlayPCM(pcm, chunk, 1000U);
        frame += chunk;
    }
    ES_DBG("[ES][BEEP] === BLOCKING path END ===");
    ES8388_DumpRegs("BEEP-BLOCKING-END");
}
#endif /* APP_MUSIC_BEEP_BLOCKING */

#endif /* APP_MUSIC_BEEP_TEST */

/*---------------------------------------------------------------
 *  DMA 双缓冲播放器（根治阻塞轮询 FIFO underrun）
 *
 *  原理：GPDMA1 循环链表把 s_dmaBuf[0]/[1] 交替送往 SAI，DMA 自主取数，
 *  不再依赖 CPU 每 512 帧阻塞调用 HAL_SAI_Transmit。每播完一块触发中断，
 *  回调只发任务通知；App 任务被唤醒后生成下一块 PCM 填入刚播完的 buffer。
 *  只要单块时长(50ms) >> 任务响应延迟，FIFO 永不 underrun。
 *---------------------------------------------------------------*/
#define ES_DMA_FRAMES_PER_BUF   2400U    /* 每块帧数：2400/48000=50ms，两块共 100ms 缓冲 */
#define ES_DMA_TAIL_BUFS        2U       /* 收尾静音块数：确保尾音播完再停 DMA */

static uint16_t s_dmaBuf[2][ES_DMA_FRAMES_PER_BUF * 2U];  /* 立体声交错 L,R */

/* 通知位：统一用一个 32bit 通知，位区分 DMA buffer 完成与重播请求 */
#define MUSIC_NOTIFY_REPLAY   (1UL << 0)   /* App_Music_RequestPlay 置位 */
#define MUSIC_NOTIFY_BUF0     (1UL << 1)   /* DMA 播完 buf0 */
#define MUSIC_NOTIFY_BUF1     (1UL << 2)   /* DMA 播完 buf1 */
#define MUSIC_NOTIFY_BUF_MASK (MUSIC_NOTIFY_BUF0 | MUSIC_NOTIFY_BUF1)

/* 曲目生成状态机：跨 buffer 连续推进音符与相位，避免每块从头开始导致断音 */
typedef struct
{
    uint32_t noteIndex;       /* 当前音符序号 */
    uint32_t noteSamplePos;   /* 当前音符已生成采样数 */
    uint32_t noteTotalSamples;/* 当前音符总采样数 */
    float    phase;           /* 相位累加器 */
    float    freq;            /* 当前音符频率（0=休止）*/
    float    phaseStep;       /* 每采样相位增量 */
    float    amplitude;       /* 幅度 */
    uint32_t silentBufs;      /* 曲目结束后已填的静音块数 */
    uint8_t  finished;        /* 整曲（含收尾静音）已生成完 */
} MusicGen;
static MusicGen g_gen;

/* 计算某音符总采样点数 */
static uint32_t App_Music_NoteSamples(float beats)
{
    return (uint32_t)((float)ES8388_SAMPLE_RATE *
                      (beats * (float)MUSIC_BEAT_MS) / 1000.0F);
}

/* 切换到一个新音符：重置采样计数与相位 */
static void App_Music_GenSelectNote(MusicGen *g, uint32_t index)
{
    g->noteIndex = index;
    g->noteSamplePos = 0U;
    g->noteTotalSamples = App_Music_NoteSamples(s_birthdayMelody[index].beats);
    /* 整体移调：原曲 392~784Hz 偏低沉，实测可听清区间为 523~988Hz，
     * 用 app.h 的 APP_MUSIC_FREQ_SCALE 抬到该区间（等比移调，音程不变）。 */
    g->freq = s_birthdayMelody[index].freq * APP_MUSIC_FREQ_SCALE;
    g->phaseStep = 6.2831853F * g->freq / (float)ES8388_SAMPLE_RATE;
    /* PCM 幅度：模拟端音量 ES8388_SetVolume(30) 已是本板上限（33 无声），
     * 19:13 定版取满幅 32767（硬方波无余量问题，RMS 提升 +2.2dB）。 */
    g->amplitude = (g->freq > 0.0F) ? APP_MUSIC_PCM_AMPLITUDE : 0.0F;
    g->phase = 0.0F;
}

/* 波形取样：由 app.h 的 APP_MUSIC_WAVE_SHAPE 选择。
 *   WaveShape=1 满幅硬削顶方波：sign(sin(p))，RMS≈1.0，比带限方波响 +2.2dB，
 *               是 19:13 定版；无峰值/削顶余量问题，振幅直接取满幅。
 *   WaveShape=0 带限方波：sin(p) + H3·sin(3p) + H5·sin(5p)，峰值归一；
 *               H3/H5/NORM 集中在 app.h，必须成对修改（否则 int16 回绕）。
 * 两者都只调一次 sinf/帧；生日歌与音阶判定共用本函数。 */
static int32_t App_Music_WaveSample(float phase, float amplitude)
{
    extern float sinf(float);
    float s = sinf(phase);
#if APP_MUSIC_WAVE_SHAPE
    /* 满幅硬削顶方波：零交叉处翻转，占空比 50% */
    return (int32_t)((s >= 0.0F ? amplitude : -amplitude));
#else
    float s3 = s * s * s;
    float s5 = s3 * s * s;
    float wave = s + APP_MUSIC_WAVE_H3 * (3.0F * s - 4.0F * s3)
                   + APP_MUSIC_WAVE_H5 * (16.0F * s5 - 20.0F * s3 + 5.0F * s);
    wave *= APP_MUSIC_WAVE_NORM;   /* 与 app.h 的 H3/H5 成对，峰值归一 ≈1 */
    return (int32_t)(wave * amplitude);
#endif
}

#if APP_MUSIC_BEEP_TEST
/* DMA 生成器：跨 buffer 连续推进全局帧计数，避免每块从头开始。
 * 波形 = 带限方波 sin(p) + 0.30·sin(3p) + 0.15·sin(5p)，用倍角公式
 * 由 sin(p) 直接算 sin(3p)/sin(5p)，每帧只调一次 sinf。
 * 谐波让无源小喇叭/耦合电容下能量与音高辨识度显著高于纯正弦。
 * 前 BEEP_BASE_FRAMES 帧是无包络的 1kHz 连续基准长音（校准链路/听感）；
 * 之后是 7 个音阶，5ms 起音 + 10ms 收尾梯形包络消除 click。 */
static void App_Music_GenFillBeep(MusicGen *g, uint16_t *buf, uint32_t frames)
{
    uint32_t i;
    extern float sinf(float);

    for (i = 0U; i < frames; i++)
    {
        int32_t sample = 0;
        if (g->finished == 0U)
        {
            uint32_t p = g->noteSamplePos;
            float freq = 0.0F;
            float env  = 1.0F;

            if (p < BEEP_BASE_FRAMES)
            {
                /* ① 基准段：1kHz 连续长音，不做包络（复刻已出声参考内容） */
                freq = BEEP_BASE_HZ;
            }
            else
            {
                /* ② 音阶段：由帧计数推导第几个音/音内位置 */
                uint32_t q       = p - BEEP_BASE_FRAMES;
                uint32_t noteIdx = q / BEEP_PERIOD_FRAMES;
                uint32_t pos     = q % BEEP_PERIOD_FRAMES;
                if ((noteIdx < BEEP_SCALE_COUNT) && (pos < BEEP_ON_FRAMES))
                {
                    freq = s_scaleFreq[noteIdx];
                    if (pos < BEEP_ATTACK_FRAMES)
                    {
                        env = (float)pos / (float)BEEP_ATTACK_FRAMES;
                    }
                    else if (pos >= (BEEP_ON_FRAMES - BEEP_RELEASE_FRAMES))
                    {
                        env = (float)(BEEP_ON_FRAMES - pos) /
                              (float)BEEP_RELEASE_FRAMES;
                    }
                }
            }

            if (freq > 0.0F)
            {
                sample = App_Music_WaveSample(g->phase, BEEP_AMPLITUDE * env);
                g->phase += 6.2831853F * freq / (float)ES8388_SAMPLE_RATE;
                if (g->phase >= 6.2831853F)
                {
                    g->phase -= 6.2831853F;
                }
            }
            else
            {
                g->phase = 0.0F;  /* 音间隔相位归零，换音不产生相位跳变 click */
            }
            g->noteSamplePos++;
            if (g->noteSamplePos >= BEEP_TOTAL_FRAMES)
            {
                g->finished = 1U;
            }
        }
        buf[i * 2U]      = (uint16_t)(int16_t)sample;  /* L */
        buf[i * 2U + 1U] = (uint16_t)(int16_t)sample; /* R */
    }
    if (g->finished != 0U)
    {
        g->silentBufs++;
    }
}
#endif

static void App_Music_GenReset(MusicGen *g)
{
    g->silentBufs = 0U;
    g->finished = 0U;
#if APP_MUSIC_BEEP_TEST
    g->noteIndex = 0U;
    g->noteSamplePos = 0U;
    g->noteTotalSamples = 0U;
    g->freq = BEEP_HZ;
    g->phaseStep = 6.2831853F * BEEP_HZ / (float)ES8388_SAMPLE_RATE;
    g->amplitude = BEEP_AMPLITUDE;
    g->phase = 0.0F;
#else
    App_Music_GenSelectNote(g, 0U);
#endif
}

/* 填充一块 PCM（frames 帧立体声）。跨音符自动推进；曲目结束后填静音，
 * 累计 ES_DMA_TAIL_BUFS 块后置 finished。纯计算，无阻塞、无 printf。 */
static void App_Music_GenFill(MusicGen *g, uint16_t *buf, uint32_t frames)
{
#if APP_MUSIC_BEEP_TEST
    /* 滴滴对照模式：改用 1kHz 断续音生成器，其余 DMA 流程完全不变 */
    App_Music_GenFillBeep(g, buf, frames);
    return;
#else
    uint32_t i;
    extern float sinf(float);

    for (i = 0U; i < frames; i++)
    {
        int32_t sample = 0;

        if (g->finished != 0U)
        {
            sample = 0;   /* 收尾静音 */
        }
        else if (g->noteSamplePos >= g->noteTotalSamples)
        {
            /* 本音符生成完，切下一音符；到末尾则进入静音收尾 */
            if ((g->noteIndex + 1U) < MELODY_NOTE_COUNT)
            {
                App_Music_GenSelectNote(g, g->noteIndex + 1U);
            }
            else
            {
                g->finished = 1U;
                sample = 0;
            }
        }

        if ((g->finished == 0U) && (g->freq > 0.0F))
        {
            /* 音符末段线性淡出（19:31）：让每个音符起音更"脆"、音符间有颗粒感，
             * 在数字域 RMS 已顶满（硬方波 1.0）后提升主观响度/清晰度。
             * NOTE_GAP_MS=0 时 env 恒为 1，行为与 19:13 定版完全一致。 */
            uint32_t remain = g->noteTotalSamples - g->noteSamplePos;
            uint32_t fade   = (uint32_t)((ES8388_SAMPLE_RATE *
                                          (uint32_t)APP_MUSIC_NOTE_GAP_MS) / 1000U);
            float env = 1.0F;
            if ((fade > 0U) && (remain < fade))
            {
                env = (float)remain / (float)fade;
            }
            sample = App_Music_WaveSample(g->phase, g->amplitude * env);
            g->phase += g->phaseStep;
            if (g->phase >= 6.2831853F)
            {
                g->phase -= 6.2831853F;
            }
        }
        if (g->finished == 0U)
        {
            g->noteSamplePos++;
        }

        buf[i * 2U]     = (uint16_t)(int16_t)sample;  /* L */
        buf[i * 2U + 1U] = (uint16_t)(int16_t)sample; /* R */
    }

    if (g->finished != 0U)
    {
        g->silentBufs++;
    }
#endif /* APP_MUSIC_BEEP_TEST */
}

/* DMA 传输完成回调（中断上下文）：只发任务通知，不做 sin/printf。
 * NVIC 优先级=5（FreeRTOS 可管理），可用 xTaskNotifyFromISR。 */
static void App_ES8388_DMA_Cb(uint8_t bufIndex)
{
    BaseType_t xHigherPriorityTaskWoken = pdFALSE;

    if (App_Music_Task_Handler != NULL)
    {
        (void)xTaskNotifyFromISR(App_Music_Task_Handler,
                                 (bufIndex == 0U) ? MUSIC_NOTIFY_BUF0 : MUSIC_NOTIFY_BUF1,
                                 eSetBits, &xHigherPriorityTaskWoken);
        portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
    }
}

/* DMA 版生日歌播放：填满两 buffer→启动 DMA→循环等待"播完"通知并重填
 * →生成完且尾巴播够后停 DMA。整个播放期间不阻塞串口、不怕被抢占。 */
static void App_Music_PlayBirthdayDMA(void)
{
    uint32_t notified;
    uint32_t tailWaits = 0U;
    uint32_t refillCount = 0U;

#if APP_MUSIC_BEEP_TEST
    ES_DBG("[ES][BEEP] === DMA path: BASE %uHz %ums + scale 1-7 (%u~%uHz) "
           "%ums/note %ums period amp=%u square-harmonic ===",
           (unsigned)BEEP_BASE_HZ, (unsigned)BEEP_BASE_MS,
           (unsigned)s_scaleFreq[0], (unsigned)s_scaleFreq[BEEP_SCALE_COUNT - 1U],
           (unsigned)BEEP_ON_MS, (unsigned)BEEP_PERIOD_MS,
           (unsigned)BEEP_AMPLITUDE);
#endif
    ES8388_ClearSAIFlags();

    App_Music_GenReset(&g_gen);
    App_Music_GenFill(&g_gen, s_dmaBuf[0], ES_DMA_FRAMES_PER_BUF);
    App_Music_GenFill(&g_gen, s_dmaBuf[1], ES_DMA_FRAMES_PER_BUF);

    /* 判定：首块 PCM 是否有非 0 数据（生成器状态机是否正常） */
    ES_DBG("[ES][PLAY] first DMA buf: frames=%u L0=%u R0=%u L1=%d L2=%d",
           (unsigned)ES_DMA_FRAMES_PER_BUF,
           (unsigned)s_dmaBuf[0][0], (unsigned)s_dmaBuf[0][1],
           (int)(int16_t)s_dmaBuf[0][2], (int)(int16_t)s_dmaBuf[0][4]);

#if !APP_MUSIC_BEEP_TEST
    /* 生日歌路径判定：打印首音符参数与首块 PCM 的非零点数/峰值。
     * nonzero=0 或 peak=0 → 生成器没出数据（与 DMA/硬件无关）；
     * nonzero 接近 4800 且 peak 上万 → PCM 正常，问题在送数/模拟端。
     * 用整数打印，避免 microlib 不链接 printf 浮点格式化。 */
    {
        uint32_t k;
        uint32_t nz = 0U;
        int32_t  peak = 0;
        /* 本版波形/音调/响度参数（整数化打印，确认新值确实编译进固件） */
        ES_DBG("[ES][PLAY] tune: shape=%u scaleX100=%lu amp=%lu h3X100=%lu h5X100=%lu normX1000=%lu",
               (unsigned)APP_MUSIC_WAVE_SHAPE,
               (unsigned long)(APP_MUSIC_FREQ_SCALE * 100.0F),
               (unsigned long)APP_MUSIC_PCM_AMPLITUDE,
               (unsigned long)(APP_MUSIC_WAVE_H3 * 100.0F),
               (unsigned long)(APP_MUSIC_WAVE_H5 * 100.0F),
               (unsigned long)(APP_MUSIC_WAVE_NORM * 1000.0F));
        for (k = 0U; k < (ES_DMA_FRAMES_PER_BUF * 2U); k++)
        {
            int32_t v = (int32_t)(int16_t)s_dmaBuf[0][k];
            if (v != 0)
            {
                nz++;
            }
            if (v > peak)  { peak = v; }
            if (-v > peak) { peak = -v; }
        }
        ES_DBG("[ES][PLAY] note0: freqHz=%lu amp=%lu totalFrames=%lu "
               "| buf0 nonzero=%lu peak=%ld",
               (unsigned long)g_gen.freq, (unsigned long)g_gen.amplitude,
               (unsigned long)g_gen.noteTotalSamples,
               (unsigned long)nz, (long)peak);
    }
#endif

    if (ES8388_PlayDMA_Start(s_dmaBuf[0], s_dmaBuf[1],
                             ES_DMA_FRAMES_PER_BUF, App_ES8388_DMA_Cb) != 0U)
    {
        ES_DBG("[ES][PLAY] DMA start FAIL, play aborted");
        ES8388_DumpDMAStatus("DMA-FAIL");
        return;
    }
    ES_DBG("[ES][PLAY] DMA birthday START (%u frames/buf)",
           (unsigned)ES_DMA_FRAMES_PER_BUF);

    /* 让出 CPU 100ms：DMA 应自主送数（不依赖本任务），之后观察中断计数与
     * GPDMA 当前源地址/剩余字节是否推进 —— 一锤定音判定 DMA 是否在跑。 */
    vTaskDelay(pdMS_TO_TICKS(100U));
    ES8388_DumpDMAStatus("DMA-AFTER-100MS");
    /* 播放中寄存器快照：含 SAI SR(OVRUDR/MUTEDET/WCKCFG/FREQ/FLVL)，
     * 一锤定音判定"数据是否真被 SAI 送出 / 寄存器是否被意外改写"。 */
    ES8388_DumpRegs("DMA-AFTER-100MS");

    /* 循环重填：finished 前持续生成；finished 后静音已填入两块，
     * 再等 tailWaits 拍（每拍一块播完）确保静音真正送出，避免尾音突断。
     * 注意每拍通知通常只有 BUF0/BUF1 其中一位（DMA 交替播），不能用
     * "两位同时置位"做结束条件，否则永远等不到、DMA 空转。 */
    for (;;)
    {
        (void)xTaskNotifyWait(0U, MUSIC_NOTIFY_BUF_MASK, &notified, portMAX_DELAY);

        if ((notified & MUSIC_NOTIFY_BUF0) != 0U)
        {
            App_Music_GenFill(&g_gen, s_dmaBuf[0], ES_DMA_FRAMES_PER_BUF);
        }
        if ((notified & MUSIC_NOTIFY_BUF1) != 0U)
        {
            App_Music_GenFill(&g_gen, s_dmaBuf[1], ES_DMA_FRAMES_PER_BUF);
        }
        /* 前 10 拍每拍打，之后每 20 拍(1s)打一次：既拿到 50ms 节奏证据又不刷屏 */
        refillCount++;
        if ((refillCount <= 10U) || ((refillCount % 20U) == 0U))
        {
            ES_PLAY_DBG("[ES][PLAY] refill #%lu notified=0x%lX silentBufs=%lu finished=%u",
                        (unsigned long)refillCount, (unsigned long)notified,
                        (unsigned long)g_gen.silentBufs, (unsigned)g_gen.finished);
        }

        /* 静音块已填满，再等与收尾块数相同的拍数，让静音播出去 */
        if (g_gen.silentBufs >= ES_DMA_TAIL_BUFS)
        {
            tailWaits++;
            if (tailWaits >= ES_DMA_TAIL_BUFS)
            {
                break;
            }
        }
    }

    ES8388_DumpDMAStatus("DMA-BEFORE-STOP");
    ES8388_DumpRegs("DMA-BEFORE-STOP");
    ES8388_PlayDMA_Stop();
    ES_DBG("[ES][PLAY] DMA birthday END");
}

void App_Music_PlayBirthday(void)
{
#if (APP_MUSIC_DIAG_MODE != 0)
    /* 诊断模式：沿用阻塞单音，一锤定音判定硬件链路（不改 DMA 流程） */
    ES8388_ClearSAIFlags();
    App_Music_DiagTone((uint8_t)APP_MUSIC_DIAG_MODE);
#elif APP_MUSIC_BEEP_TEST
#if APP_MUSIC_BEEP_BLOCKING
    /* 可选：先走已验证能出声的阻塞路径做对照（默认关闭） */
    App_Music_PlayBeepBlocking();
#endif
    App_Music_PlayBirthdayDMA();
#else
    App_Music_PlayBirthdayDMA();
#endif
}

void App_Music_RequestPlay(void)
{
    if (App_Music_Task_Handler != NULL)
    {
        (void)xTaskNotify(App_Music_Task_Handler, MUSIC_NOTIFY_REPLAY, eSetBits);
    }
}

void App_Music_Task(void *pvParameters)
{
    uint8_t initRet;
    uint8_t playEnabled;

    (void)pvParameters;

    /* 稍等系统稳定（字库初始化、蜂鸣器节奏版播放）后再播放，避免抢资源 */
    vTaskDelay(pdMS_TO_TICKS(2500U));

    ES_DBG("[ES][APP] Music task started, init ES8388...");
    App_Music_Task_Handler = xTaskGetCurrentTaskHandle();

    /* 检查初始化返回值：此前 (void) 丢弃，I2C/SAI 失败时静默无声 */
    initRet = ES8388_Init();
    playEnabled = (initRet == 0U) ? 1U : 0U;
    ES_DBG("[ES][APP] ES8388_Init ret=%u -> play %s",
           initRet, playEnabled ? "ENABLED" : "DISABLED (check log above)");

#if APP_MUSIC_AUTO_PLAY_ON_BOOT
    if (playEnabled != 0U)
    {
        ES_DBG("[ES][APP] === PLAY birth song START ===");
        App_Music_PlayBirthday();
        ES_DBG("[ES][APP] === PLAY birth song END ===");
    }
#endif

    /* 清掉进入主循环前可能残留的 DMA buffer 通知位（初始化阶段不会播放） */
    (void)xTaskNotifyWait(0U, MUSIC_NOTIFY_BUF_MASK, NULL, 0U);

    for (;;)
    {
        uint32_t notifyBits;

        /* 等待重播请求（位通知，与 DMA buffer 通知共用 32bit 通知值） */
        (void)xTaskNotifyWait(0U, MUSIC_NOTIFY_REPLAY, &notifyBits, portMAX_DELAY);
        if (playEnabled != 0U)
        {
            ES_DBG("[ES][APP] replay requested, PLAY START");
            App_Music_PlayBirthday();
            ES_DBG("[ES][APP] replay END");
        }
        else
        {
            ES_DBG("[ES][APP] replay requested but ES8388 init failed, skipped");
        }
    }
}

/*===============================================================
 *  应用启动：创建任务（任务宏集中在 app.h，任务实现都在本文件）
 *===============================================================*/
void app_start(void)
{
    AppInputQueueHandle = xQueueCreate(16, sizeof(AppDisplayEvent));
    configASSERT(AppInputQueueHandle != NULL);

    gSwitchQueueHandle = xQueueCreate(APP_SWITCH_QUEUE_LENGTH, sizeof(uint32_t));
    configASSERT(gSwitchQueueHandle != NULL);

    xTaskCreate(LCD_task,          "LCD_Task",   LCD_TASK_STACK_SIZE,
                NULL, LCD_TASK_PRIORITY,   &LCD_Task_Handler);
    xTaskCreate(Touch_task,        "Touch_Task", TOUCH_TASK_STACK_SIZE,
                NULL, TOUCH_TASK_PRIORITY, &TOUCH_Task_Handler);

    /* 蜂鸣器播放任务（本文件内实现）：低优先级，上电自动播放
     * 一遍生日歌节奏（可由 APP_BEEP_AUTO_PLAY_ON_BOOT 关闭）。播放全程
     * vTaskDelay 让出 CPU，不影响显示刷新与触摸响应。 */
    //xTaskCreate(App_Beep_Task,     "App_Beep",   APP_BEEP_TASK_STACK_SIZE,NULL, APP_BEEP_TASK_PRIORITY, NULL);

    /* ES8388 音乐播放任务（本文件内实现）：低优先级，上电自动播放一遍
     * 生日歌真旋律（可由 APP_MUSIC_AUTO_PLAY_ON_BOOT 关闭）。 */
    xTaskCreate(App_Music_Task,    "App_Music",  APP_MUSIC_TASK_STACK_SIZE,
                NULL, APP_MUSIC_TASK_PRIORITY, &App_Music_Task_Handler);

    vTaskStartScheduler();
}

/*===============================================================
 *  字库首次写入的看门狗钩子（覆盖 Inf_W25Q128.c 的弱符号）
 *
 *  完整 GB2312 字库约 647KB，首次擦除 + 页写 + 回读校验耗时较长，
 *  可能超过 IWDG 约 16s 的超时。W25Q128 驱动在每次扇区擦除、
 *  页写和回读校验块后调用 W25Q128_Yield()，这里负责喂狗。
 *===============================================================*/
void W25Q128_Yield(void)
{
    HAL_IWDG_Refresh(&hiwdg);
}

/*===============================================================
 *  手势回调：把左右滑转成切页请求，其余事件投递输入队列
 *===============================================================*/
void OnGestureDetected(GestureType type, int x, int y)
{
    AppDisplayEvent outMsg;

    /*
     * 左右滑在手势产生处直接推进游标并投递切页请求，不经过
     * "输入队列 -> AppDisplay_SendKeyEvent -> 页面窗口回调"的转发链路，
     * 减少中间环节；短按/长按/上下滑仍走输入队列交页面回调处理按钮计数。
     */
    if ((type == GESTURE_SWIPE_LEFT) || (type == GESTURE_SWIPE_RIGHT))
    {
        (void)App_SwitchBySwipe((type == GESTURE_SWIPE_LEFT) ? 1 : -1);
        return;
    }

    outMsg.event_status = 1;
    outMsg.type = APP_DISPLAY_EVENT_KEY;
    outMsg.event = (uint8_t)type;
    outMsg.x = (uint8_t)x;
    outMsg.y = (uint8_t)y;
    outMsg.data_v = 0;

    /* 串口打印会阻塞 LCD 任务，默认关闭以提升切页响应；调试时可打开 */
#if 0
    printf("Gesture: %d, %d, %d\n", (int)type, x, y);
#endif

    if (AppInputQueueHandle == NULL)
    {
        return;
    }

    /* 手势是瞬时事件，投递不阻塞触摸任务；队列满时丢弃最旧的一条 */
    if (xQueueSend(AppInputQueueHandle, &outMsg, 0U) != pdPASS)
    {
        AppDisplayEvent dropped;
        if (xQueueReceive(AppInputQueueHandle, &dropped, 0U) == pdPASS)
        {
            (void)xQueueSend(AppInputQueueHandle, &outMsg, 0U);
        }
    }
}
