#include "app.h"
#include "stdlib.h"
#include "string.h"
#include "AppDisplay_Config.h"
#if (APP_FONT_STORE_ENABLE)
#include "FontStore_GUI.h"
#endif

/*===============================================================
 *  任务声明
 *===============================================================*/
void LCD_task(void *pvParameters);
TaskHandle_t LCD_Task_Handler;
#define LCD_TASK_STACK_SIZE 8194
#define LCD_TASK_PRIORITY 2

void Touch_task(void *pvParameters);
TaskHandle_t TOUCH_Task_Handler;
#define LTOUCH_TASK_STACK_SIZE 2048
#define TOUCH_TASK_PRIORITY 3
#define TOUCH_SAMPLE_INTERVAL_MS 10U

/*===============================================================
 *  全局变量
 *===============================================================*/
static AppDisplayHandle hPublicScreen = APP_DISPLAY_HANDLE_INVALID;
QueueHandle_t AppInputQueueHandle; // 与具体 UI 框架无关的输入事件队列

/*===============================================================
 *  页面链表 — 运行时节点池（循环双向链表）
 *===============================================================*/
#define APP_MAX_RUNTIME_NODES  8

static AppScreenNode *gpScreenListHead  = NULL;
static AppScreenNode *gpCurrentScreen   = NULL;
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
    { APP_SCREEN_ID_EDIT,    1U },  /* 编辑页保留但不参与常规翻页 */
    { APP_SCREEN_ID_CHINESE, 0U },  /* 中文显示页 */
};

/*===============================================================
 *  内部函数声明
 *===============================================================*/
static void OnGestureDetected(GestureType type, int x, int y);

static AppScreenNode *App_AllocNode(void);
static void App_FreeNode(AppScreenNode *pNode);
static void App_DestroyAllNodes(void);
static void App_RebuildIdIndex(void);
static void App_BuildCircularList(const uint32_t *pIds, uint32_t count);
static void App_ApplyFactoryScreenFlags(void);
static BaseType_t App_FindVisibleNeighbor(const AppScreenNode *pStart, int direction, AppScreenNode **ppNode);
static void App_BuildFromFlash(void);
static void App_WriteFlash(const AppScreenFlashData *pData, uint32_t dataSize);
static BaseType_t App_ReadFlash(AppScreenFlashData *pData, uint32_t bufSize);
static BaseType_t App_IsFlashDataValid(void);
static AppScreenNode *App_FindNodeById(uint32_t screenId);
static void App_ProcessScreenSwitch(uint32_t notifyValue, int *pGuiUpdated);
static void App_RegisterDefaultScreens(void);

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
 *  Flash 操作
 *
 *  地址范围: APP_FLASH_ADDR ~ APP_FLASH_ADDR + APP_FLASH_TOTAL_SIZE - 1
 *  扇区大小: 8192 bytes (STM32H5, sectors 0-11)
 *  编程粒度: 128-bit (16 bytes) quad-word
 *
 *  约束:
 *    - 目标地址必须 16 字节对齐（0x08040000 % 16 == 0，满足）
 *    - 源缓冲区必须 32 位对齐（临时栈缓冲区天然满足）
 *    - 扇区必须先擦除才能写入
 *    - 写入过程中 HAL 会短暂关中断，无需外部保护
 *===============================================================*/

/* HAL Flash 句柄（通常在 main.c / systemclock.c 中定义） */
extern FLASH_ProcessTypeDef FlashHandle;

/* 写 Flash 期间防止重入 */
static volatile uint8_t gFlashBusy = 0U;

/* 临时缓冲区：16 字节对齐，满足 quad-word 编程要求 */
static uint32_t gFlashTmpBuf[4] __attribute__((aligned(16)));

static void App_WriteFlash(const AppScreenFlashData *pData, uint32_t dataSize)
{
    FLASH_EraseInitTypeDef eraseInit;
    uint32_t sectorError = 0U;
    uint32_t flashAddr = APP_FLASH_ADDR;
    uint32_t index;

    if ((pData == NULL) || (dataSize == 0U))
    {
        return;
    }

    if (gFlashBusy != 0U)
    {
        return;
    }
    gFlashBusy = 1U;

    if (HAL_FLASH_Unlock() != HAL_OK)
    {
        gFlashBusy = 0U;
        return;
    }

    eraseInit.TypeErase = FLASH_TYPEERASE_SECTORS;
    eraseInit.Banks     = FLASH_BANK_1;
    eraseInit.Sector    = FLASH_SECTOR_6;
    eraseInit.NbSectors = 1U;

    if (HAL_FLASHEx_Erase(&eraseInit, &sectorError) != HAL_OK)
    {
        HAL_FLASH_Lock();
        gFlashBusy = 0U;
        return;
    }

    /*
     * 每次写 16 字节（1 个 quad-word），循环递增 flashAddr。
     * gFlashTmpBuf 是静态对齐缓冲区，HAL 会从它的地址读 4 个 uint32_t。
     */
    for (index = 0U; index < dataSize; index += 16U)
    {
        uint32_t chunk = dataSize - index;

        if (chunk > 16U)
        {
            chunk = 16U;
        }

        /* 填充 quad-word：尾部用 0xFF（Flash 擦除后默认值） */
        gFlashTmpBuf[0] = 0xFFFFFFFFU;
        gFlashTmpBuf[1] = 0xFFFFFFFFU;
        gFlashTmpBuf[2] = 0xFFFFFFFFU;
        gFlashTmpBuf[3] = 0xFFFFFFFFU;
        memcpy(gFlashTmpBuf, ((const uint8_t *)pData) + index, chunk);

        /*
         * HAL_FLASH_Program 的第三个参数是"源数据地址"（32 位对齐），
         * HAL 内部会把 gFlashTmpBuf[0..3] 这 16 字节写入 flashAddr。
         */
        if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_QUADWORD,
                              flashAddr + index,
                              (uint32_t)gFlashTmpBuf) != HAL_OK)
        {
            break;
        }
    }

    HAL_FLASH_Lock();
    gFlashBusy = 0U;
}

static BaseType_t App_ReadFlash(AppScreenFlashData *pData, uint32_t bufSize)
{
    const uint8_t *pFlash = (const uint8_t *)APP_FLASH_ADDR;
    uint32_t i;

    if ((pData == NULL) || (bufSize < sizeof(AppScreenFlashData)))
    {
        return pdFAIL;
    }

    for (i = 0; i < bufSize; i++)
    {
        ((uint8_t *)pData)[i] = pFlash[i];
    }

    return pdPASS;
}

/*
 * 逐字节读取 Flash 中第 index 个 screenId（小端）。
 * screenIds 数组从结构体偏移 8 开始。
 */
static uint32_t App_ReadFlashScreenId(const volatile uint8_t *pFlash, uint32_t index)
{
    const volatile uint8_t *p = pFlash + 8U + index * 4U;

    return ((uint32_t)p[3] << 24) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[1] << 8)  | ((uint32_t)p[0]);
}

/*
 * 校验 Flash 中的页面链表数据是否可用。
 *
 * 过去只看 magic + version + 数量范围，导致旧固件写入的 3 页数据
 * （FRAME/WINDOW/EDIT，EDIT 隐藏）在新固件里仍被当成有效，中文页
 * 因此永远不会被构进链表 —— 表现就是只能在前两个按钮页之间切换。
 *
 * 现在额外要求：
 *   1. 页面数量必须等于当前默认页面数；
 *   2. 每一个默认页面（含中文页）都必须在 Flash 数据中出现；
 * 任何一条不满足都判定为脏数据，回退到工厂默认链表。
 */
static BaseType_t App_IsFlashDataValid(void)
{
    AppScreenFlashData data;
    volatile const uint8_t *pFlash = (const uint8_t *)APP_FLASH_ADDR;
    uint32_t i;
    uint32_t j;
    uint32_t id;
    uint32_t foundMask = 0U;

    data.magic   = ((uint32_t)pFlash[3] << 24) | ((uint32_t)pFlash[2] << 16) |
                   ((uint32_t)pFlash[1] << 8)  | ((uint32_t)pFlash[0]);
    data.version = ((uint16_t)pFlash[5] << 8) | ((uint16_t)pFlash[4]);
    data.screenCount = ((uint16_t)pFlash[7] << 8) | ((uint16_t)pFlash[6]);

    if (data.magic != APP_FLASH_MAGIC)
    {
        return pdFAIL;
    }
    if (data.version != APP_FLASH_VERSION)
    {
        return pdFAIL;
    }
    /* 数量必须与工厂默认一致，缺页的旧数据一律失效 */
    if (data.screenCount != APP_SCREEN_COUNT_DEFAULT)
    {
        return pdFAIL;
    }

    /* 逐个核对：Flash 中出现的 ID 必须属于当前默认页面集合 */
    for (i = 0U; i < data.screenCount; i++)
    {
        id = App_ReadFlashScreenId(pFlash, i);
        for (j = 0U; j < APP_SCREEN_COUNT_DEFAULT; j++)
        {
            if (id == gFactoryScreens[j].screenId)
            {
                foundMask |= (1UL << j);
                break;
            }
        }
    }

    /* 每一个默认页面都必须出现（foundMask 低位全为 1） */
    if (foundMask != ((1UL << APP_SCREEN_COUNT_DEFAULT) - 1UL))
    {
        return pdFAIL;
    }

    return pdPASS;
}

/*===============================================================
 *  工厂数据写入
 *
 *  当 Flash 为空或数据损坏时，将工厂默认数据写入 Flash。
 *  注意：写入 Flash 只能在主任务启动前调用，或在中断外调用。
 *===============================================================*/
static void App_WriteFactoryToFlash(void)
{
    uint32_t dataSize;
    AppScreenFlashData *pData;

    dataSize = sizeof(AppScreenFlashData) + 4 * (APP_SCREEN_COUNT_DEFAULT - 1);

    /* 使用栈上临时缓冲区 */
    pData = (AppScreenFlashData *)malloc(dataSize);
    if (pData == NULL)
    {
        return;
    }

    pData->magic      = APP_FLASH_MAGIC;
    pData->version    = APP_FLASH_VERSION;
    pData->screenCount = APP_SCREEN_COUNT_DEFAULT;

    for (uint32_t i = 0; i < APP_SCREEN_COUNT_DEFAULT; i++)
    {
        pData->screenIds[i] = gFactoryScreens[i].screenId;
    }

    App_WriteFlash(pData, dataSize);
    free(pData);
}

/*===============================================================
 *  从 Flash 重建链表
 *
 *  启动时调用：尝试从 Flash 加载；若 Flash 无数据或校验失败，
 *  写入工厂默认值后再加载。
 *===============================================================*/
static void App_BuildFromFlash(void)
{
    uint32_t dataSize;
    AppScreenFlashData *pData;
    uint32_t screenIds[APP_MAX_RUNTIME_NODES];
    uint32_t count;

    dataSize = sizeof(AppScreenFlashData) + 4U * (APP_SCREEN_COUNT_DEFAULT - 1U);

    if (App_IsFlashDataValid() != pdPASS)
    {
        uint32_t factoryIds[APP_SCREEN_COUNT_DEFAULT];

        for (uint32_t i = 0U; i < APP_SCREEN_COUNT_DEFAULT; i++)
        {
            factoryIds[i] = gFactoryScreens[i].screenId;
        }

        App_BuildCircularList(factoryIds, APP_SCREEN_COUNT_DEFAULT);
        App_ApplyFactoryScreenFlags();
        return;
    }

    pData = (AppScreenFlashData *)malloc(dataSize);
    if (pData == NULL)
    {
        uint32_t factoryIds[APP_SCREEN_COUNT_DEFAULT];

        for (uint32_t i = 0U; i < APP_SCREEN_COUNT_DEFAULT; i++)
        {
            factoryIds[i] = gFactoryScreens[i].screenId;
        }

        App_BuildCircularList(factoryIds, APP_SCREEN_COUNT_DEFAULT);
        App_ApplyFactoryScreenFlags();
        return;
    }

    if (App_ReadFlash(pData, dataSize) != pdPASS)
    {
        uint32_t factoryIds[APP_SCREEN_COUNT_DEFAULT];

        free(pData);
        for (uint32_t i = 0U; i < APP_SCREEN_COUNT_DEFAULT; i++)
        {
            factoryIds[i] = gFactoryScreens[i].screenId;
        }

        App_BuildCircularList(factoryIds, APP_SCREEN_COUNT_DEFAULT);
        App_ApplyFactoryScreenFlags();
        return;
    }

    count = pData->screenCount;
    if ((count == 0U) || (count > APP_MAX_RUNTIME_NODES))
    {
        uint32_t factoryIds[APP_SCREEN_COUNT_DEFAULT];

        free(pData);
        for (uint32_t i = 0U; i < APP_SCREEN_COUNT_DEFAULT; i++)
        {
            factoryIds[i] = gFactoryScreens[i].screenId;
        }

        App_BuildCircularList(factoryIds, APP_SCREEN_COUNT_DEFAULT);
        App_ApplyFactoryScreenFlags();
        return;
    }

    for (uint32_t i = 0U; i < count; i++)
    {
        screenIds[i] = pData->screenIds[i];
    }

    free(pData);
    App_BuildCircularList(screenIds, count);
    App_ApplyFactoryScreenFlags();
}

/*===============================================================
 *  公共 API：保存当前链表到 Flash
 *
 *  调用时机：建议在页面切换完成后、且数据已稳定时调用。
 *  由于保存需要擦除扇区，调用频率不宜过高。
 *===============================================================*/
void App_SaveCurrentToFlash(void)
{
    uint32_t count = 0;
    uint32_t dataSize;
    AppScreenFlashData *pData;
    AppScreenNode *pNode;

    if (gpScreenListHead == NULL)
    {
        return;
    }

    /* 统计节点数量 */
    pNode = gpScreenListHead;
    do
    {
        count++;
        pNode = pNode->next;
    } while (pNode != gpScreenListHead);

    if (count == 0 || count > APP_MAX_RUNTIME_NODES)
    {
        return;
    }

    dataSize = sizeof(AppScreenFlashData) + 4 * (count - 1);
    pData = (AppScreenFlashData *)malloc(dataSize);
    if (pData == NULL)
    {
        return;
    }

    pData->magic      = APP_FLASH_MAGIC;
    pData->version    = APP_FLASH_VERSION;
    pData->screenCount = (uint16_t)count;

    pNode = gpScreenListHead;
    for (uint32_t i = 0; i < count; i++)
    {
        pData->screenIds[i] = pNode->screenId;
        pNode = pNode->next;
    }

    App_WriteFlash(pData, dataSize);
    free(pData);
}

uint32_t App_GetRegisteredCount(void)
{
    uint32_t count = 0;
    AppScreenNode *pNode;

    if (gpScreenListHead == NULL)
    {
        return 0;
    }

    pNode = gpScreenListHead;
    do
    {
        count++;
        pNode = pNode->next;
    } while (pNode != gpScreenListHead);

    return count;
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

static AppScreenNode *App_FindNodeById(uint32_t screenId)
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
 * 运行时保险：确认所有默认页面（尤其新增的中文页）都在链表中且可见。
 * 只要有一个缺失或被隐藏，就用工厂默认数据强制重建整条链。
 *
 * 这样即使 Flash 里残留了旧版本的页面顺序数据，或未来新增页面时漏改
 * 持久化数据，也不会出现"某个页面永远滑不到"的问题。
 */
static void App_EnsureDefaultScreensVisible(void)
{
    uint32_t factoryIds[APP_SCREEN_COUNT_DEFAULT];
    uint32_t i;
    BaseType_t needRebuild = pdFALSE;

    for (i = 0U; i < APP_SCREEN_COUNT_DEFAULT; i++)
    {
        AppScreenNode *pNode = App_FindNodeById(gFactoryScreens[i].screenId);

        /* 节点必须存在且有创建函数 */
        if ((pNode == NULL) || (pNode->create == NULL))
        {
            needRebuild = pdTRUE;
            break;
        }
        /* 设计上可见的页面（如中文页）必须真的可见；EDIT 这类
         * 设计上隐藏的页面不检查可见性，只要求节点存在即可。 */
        if ((gFactoryScreens[i].isHidden == 0U) && (pNode->isHidden != 0U))
        {
            needRebuild = pdTRUE;
            break;
        }
    }

    if (needRebuild != pdTRUE)
    {
        return;
    }

    for (i = 0U; i < APP_SCREEN_COUNT_DEFAULT; i++)
    {
        factoryIds[i] = gFactoryScreens[i].screenId;
    }
    App_BuildCircularList(factoryIds, APP_SCREEN_COUNT_DEFAULT);
    App_ApplyFactoryScreenFlags();
}

static BaseType_t App_FindVisibleNeighbor(const AppScreenNode *pStart, int direction, AppScreenNode **ppNode)
{
    AppScreenNode *pNode;

    if ((pStart == NULL) || (ppNode == NULL))
    {
        return pdFAIL;
    }

    pNode = (direction >= 0) ? pStart->next : pStart->prev;
    while ((pNode != NULL) && (pNode != pStart))
    {
        if (pNode->isHidden == 0U)
        {
            *ppNode = pNode;
            return pdPASS;
        }
        pNode = (direction >= 0) ? pNode->next : pNode->prev;
    }

    /*
     * 如果整条链上只有当前页面可见，则保持在当前页面。
     * 当前页面即便被隐藏，也不会在这里强行切换到空节点。
     */
    if (pStart->isHidden == 0U)
    {
        *ppNode = (AppScreenNode *)pStart;
        return pdPASS;
    }

    return pdFAIL;
}

BaseType_t App_SwitchToScreenById(uint32_t screenId)
{
    AppScreenNode *pNode = App_FindNodeById(screenId);

    if (pNode == NULL)
    {
        return pdFAIL;
    }

    gpCurrentScreen = pNode;
    return xTaskNotify(LCD_Task_Handler, screenId, eSetValueWithOverwrite);
}

BaseType_t App_SwitchToNextScreen(void)
{
    AppScreenNode *pNode;

    if ((gpCurrentScreen == NULL) || (gpCurrentScreen->next == NULL))
    {
        return pdFAIL;
    }

    if (App_FindVisibleNeighbor(gpCurrentScreen, 1, &pNode) != pdPASS)
    {
        return pdFAIL;
    }

    return App_SwitchToScreenById(pNode->screenId);
}

BaseType_t App_SwitchToPrevScreen(void)
{
    AppScreenNode *pNode;

    if ((gpCurrentScreen == NULL) || (gpCurrentScreen->prev == NULL))
    {
        return pdFAIL;
    }

    if (App_FindVisibleNeighbor(gpCurrentScreen, -1, &pNode) != pdPASS)
    {
        return pdFAIL;
    }

    return App_SwitchToScreenById(pNode->screenId);
}

/*===============================================================
 *  默认页面注册
 *
 *  将 Frame 和 Window 两个静态节点注册到链表。
 *  注意：这里不构建循环，仅注册节点；
 *  循环由 App_BuildFromFlash() 根据 Flash 数据构建。
 *===============================================================*/
static void App_RegisterDefaultScreens(void)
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
static void App_ProcessScreenSwitch(uint32_t notifyValue, int *pGuiUpdated)
{
    AppScreenNode *pTargetScreen;
    uint32_t targetScreenId = notifyValue;

    /* 兼容旧的通知值 */
    if (notifyValue == LCD_NOTIFY_SWITCH_TO_FRAME)
    {
        targetScreenId = APP_SCREEN_ID_FRAME;
    }
    else if (notifyValue == LCD_NOTIFY_SWITCH_TO_WINDOW)
    {
        targetScreenId = APP_SCREEN_ID_WINDOW;
    }

    pTargetScreen = App_FindNodeById(targetScreenId);
    if (pTargetScreen == NULL)
    {
        return;
    }

    gpCurrentScreen = pTargetScreen;

    AppDisplay_DeleteWindow(hPublicScreen);
    hPublicScreen = APP_DISPLAY_HANDLE_INVALID;
    (void)AppDisplay_Process(pGuiUpdated);

    hPublicScreen = gpCurrentScreen->create();
    AppDisplay_InvalidateWindow(hPublicScreen);
    (void)AppDisplay_Process(pGuiUpdated);
}

/*===============================================================
 *  任务入口
 *===============================================================*/
void app_start(void)
{
    AppInputQueueHandle = xQueueCreate(16, sizeof(AppDisplayEvent));
    configASSERT(AppInputQueueHandle != NULL);

    xTaskCreate(LCD_task,          "LCD_Task",   LCD_TASK_STACK_SIZE,
                NULL, LCD_TASK_PRIORITY,   &LCD_Task_Handler);
    xTaskCreate(Touch_task,        "Touch_Task", LTOUCH_TASK_STACK_SIZE,
                NULL, TOUCH_TASK_PRIORITY, &TOUCH_Task_Handler);

    vTaskStartScheduler();
}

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

    /* 2. 从 Flash 重建循环链表（包含节点注册 + 循环链接） */
    App_BuildFromFlash();

    /* 2b. 保险：确保新增的中文页等默认页面一定在链表中且可见，
     *     否则用工厂默认重建。防止旧 Flash 数据导致页面滑不到。 */
    App_EnsureDefaultScreensVisible();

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

        if (xTaskNotifyWait(0, 0xFFFFFFFF, &notifyValue, 0) == pdTRUE)
        {
            App_ProcessScreenSwitch(notifyValue, &guiUpdated);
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

static void OnGestureDetected(GestureType type, int x, int y)
{
    AppDisplayEvent outMsg;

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
