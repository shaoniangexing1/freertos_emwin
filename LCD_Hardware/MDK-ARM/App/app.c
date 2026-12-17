#include "app.h"
#include "stdlib.h"
#include "string.h"
#include "AppDisplay_Config.h"
#if (APP_FONT_STORE_ENABLE)
#include "FontStore_GUI.h"
#endif
#include "Inf_Beep.h"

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
    xTaskCreate(App_Beep_Task,     "App_Beep",   APP_BEEP_TASK_STACK_SIZE,
                NULL, APP_BEEP_TASK_PRIORITY, NULL);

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
