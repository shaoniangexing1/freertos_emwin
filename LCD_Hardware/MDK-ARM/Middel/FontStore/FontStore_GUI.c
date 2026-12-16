#include "FontStore_GUI.h"
#include "FontStore.h"
#include "FontData_XBF.h"
#include "Inf_W25Q128.h"
#include "FontStore_Config.h"
#include "GUI.h"
#include <string.h>

/*
 * emWin XBF 字体接入。
 *
 * 使用 GUI_XBF_TYPE_PROP（标准比例位图 XBF），字模数据通过 GetData 回调按需读取。
 *
 * 数据源由 FONT_STORE_EMBED_INTERNAL_IMAGE 决定：
 *   0（默认，省约 647KB 内部 Flash）：字库已存于 W25Q128，上电只校验标记，
 *     字体始终从外部 Flash 读取；外部失败则显示降级提示，不再片内回退。
 *   1：额外把完整 XBF 镜像编译进内部 Flash，上电可自动写入空白 W25Q128，
 *     并在外部失败时回退到片内镜像（换 Flash / 首次量产时用）。
 *
 * 回退/写库代码用编译开关隔离，关闭时整段不参与编译，内部 Flash 不占空间。
 * 界面可通过 FontStore_GUI_GetSource()/GetStep()/GetFlashID() 显示诊断信息。
 */

static GUI_FONT     s_xbfFont;
static GUI_XBF_DATA s_xbfData;
static int          s_fontCreated = 0;

/* 诊断状态 */
static int      s_step   = FONT_STORE_GUI_STEP_OK;
static int      s_source = FONT_STORE_GUI_SRC_NONE;
static uint32_t s_flashId = 0U;

#if FONT_STORE_EMBED_INTERNAL_IMAGE
static int FontStore_GUI_InitInternalFallback(void);
#endif

/* emWin 的 U32 在 AC6 上是 unsigned long，与 uint32_t(unsigned int) 类型不同，
 * 这里用一个签名严格匹配的包装函数，再调用中间层的通用回调。 */
static int _XBFGetData(U32 off, U16 numBytes, void *pVoid, void *pBuffer)
{
    return FontStore_XBF_GetData((uint32_t)off, (uint16_t)numBytes, pVoid, pBuffer);
}

#if FONT_STORE_EMBED_INTERNAL_IMAGE
/* 片内 Flash 镜像回退回调：XBF 的 off 就是 g_fontXbfImage 内偏移 */
static int _XBFGetDataInternal(U32 off, U16 numBytes, void *pVoid, void *pBuffer)
{
    uint32_t offset = (uint32_t)off;

    (void)pVoid;
    if ((pBuffer == NULL) || (numBytes == 0U) ||
        (offset > g_fontXbfImageSize) ||
        ((uint32_t)numBytes > (g_fontXbfImageSize - offset)))
    {
        return 1;
    }
    memcpy(pBuffer, (const void *)&g_fontXbfImage[offset], (size_t)numBytes);
    return 0;
}
#endif /* FONT_STORE_EMBED_INTERNAL_IMAGE */

int FontStore_GUI_InstallDemoFont(void)
{
#if FONT_STORE_EMBED_INTERNAL_IMAGE
    FontStore_Image image;

    image.pData = g_fontXbfImage;
    image.size  = g_fontXbfImageSize;

    return FontStore_EnsureFont(&image);
#else
    /* 不嵌镜像：只校验外部已写入的字库标记，不写库、不占内部 Flash */
    return FontStore_CheckFont(g_fontXbfImageSize);
#endif
}

int FontStore_GUI_Init(void)
{
    int ret;

    if (s_fontCreated)
    {
        return 0;
    }

    W25Q_DBG("[FONT] GUI_Init begin\r\n");

    /* 1. 初始化字库存储（OCTOSPI + W25Q128），顺便记录 JEDEC ID 供诊断 */
    s_step = FONT_STORE_GUI_STEP_INIT;
    ret = FontStore_Init();
    W25Q_DBG("[FONT] step1 FontStore_Init ret=%d\r\n", ret);
    s_flashId = FontStore_ReadID();   /* 失败时返回 0，界面可直接看出硬件是否通信 */
    W25Q_DBG("[FONT] step1 ID=0x%06X\r\n", (unsigned)s_flashId);
    if (ret != 0)
    {
        W25Q_DBG("[FONT] step1 FAIL\r\n");
#if FONT_STORE_EMBED_INTERNAL_IMAGE
        return FontStore_GUI_InitInternalFallback();
#else
        s_source = FONT_STORE_GUI_SRC_NONE;
        return -1;
#endif
    }

    /* 2. 确认字库可用：
     *    镜像模式 -> 必要时把字库写入 W25Q128 并回读校验；
     *    省空间模式 -> 只校验外部标记（字库须已预先写入）。 */
    s_step = FONT_STORE_GUI_STEP_ENSURE;
    ret = FontStore_GUI_InstallDemoFont();
    W25Q_DBG("[FONT] step2 EnsureFont ret=%d\r\n", ret);
    if (ret != 0)
    {
        W25Q_DBG("[FONT] step2 FAIL\r\n");
#if FONT_STORE_EMBED_INTERNAL_IMAGE
        return FontStore_GUI_InitInternalFallback();
#else
        s_source = FONT_STORE_GUI_SRC_NONE;
        return -1;
#endif
    }

    /* 3. 启用 UTF-8 字符串编码。
     *    XBF 字库按 Unicode 码点索引；开启后 emWin 会把 UTF-8 字节流
     *    解码成 Unicode 再查 XBF 索引表。必须在创建控件/设置文本之前调用。 */
    GUI_UC_SetEncodeUTF8();

    /* 4. 用外部字库创建 XBF 字体 */
    s_step = FONT_STORE_GUI_STEP_CREATE_EXT;
    ret = GUI_XBF_CreateFont(&s_xbfFont,
                             &s_xbfData,
                             GUI_XBF_TYPE_PROP,
                             _XBFGetData,
                             (void *)FontStore_GetBaseAddr());
    W25Q_DBG("[FONT] step3 XBF_CreateFont(external) ret=%d\r\n", ret);
    if (ret == 0)
    {
        s_step   = FONT_STORE_GUI_STEP_OK;
        s_source = FONT_STORE_GUI_SRC_EXTERNAL;
        s_fontCreated = 1;
        W25Q_DBG("[FONT] GUI_Init OK source=EXTERNAL\r\n");
        return 0;
    }

    W25Q_DBG("[FONT] step3 FAIL\r\n");
#if FONT_STORE_EMBED_INTERNAL_IMAGE
    /* 5. 外部字库数据异常（如旧镜像损坏）时回退片内镜像 */
    return FontStore_GUI_InitInternalFallback();
#else
    s_source = FONT_STORE_GUI_SRC_NONE;
    return -1;
#endif
}

#if FONT_STORE_EMBED_INTERNAL_IMAGE
/* 片内 Flash 镜像回退；外部任一环节失败时调用。
 * 单独成函数是为了保证 GUI_UC_SetEncodeUTF8() 在所有路径都被调用。 */
static int FontStore_GUI_InitInternalFallback(void)
{
    int ret;

    GUI_UC_SetEncodeUTF8();
    /* 注意：fallback 成功时保留调用前的 s_step（外部失败阶段），
     * 界面据此显示"外部字库在哪一步失败"，便于定位硬件问题。 */
    ret = GUI_XBF_CreateFont(&s_xbfFont,
                             &s_xbfData,
                             GUI_XBF_TYPE_PROP,
                             _XBFGetDataInternal,
                             NULL);
    if (ret == 0)
    {
        s_source = FONT_STORE_GUI_SRC_INTERNAL;
        s_fontCreated = 1;
        W25Q_DBG("[FONT] fallback XBF_CreateFont(internal) OK, source=INTERNAL\r\n");
        return 0;
    }

    s_step   = FONT_STORE_GUI_STEP_CREATE_INT;
    s_source = FONT_STORE_GUI_SRC_NONE;
    W25Q_DBG("[FONT] fallback XBF_CreateFont(internal) FAIL ret=%d\r\n", ret);
    return -1;
}
#endif /* FONT_STORE_EMBED_INTERNAL_IMAGE */

void *FontStore_GUI_GetFont(void)
{
    /*
     * 初始化失败时 s_xbfFont 仍是全零结构体，
     * 若直接返回给 TEXT_SetFont()，emWin 绘制时会拿到无效字体分发函数，
     * 轻则空白、重则 HardFault。只有真正创建成功才暴露句柄。
     */
    return s_fontCreated ? (void *)&s_xbfFont : NULL;
}

int FontStore_GUI_GetStep(void)
{
    return s_step;
}

int FontStore_GUI_GetSource(void)
{
    return s_source;
}

uint32_t FontStore_GUI_GetFlashID(void)
{
    return s_flashId;
}
