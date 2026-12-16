#include "FontStore_GUI.h"
#include "FontStore.h"
#include "FontData_XBF.h"
#include "GUI.h"

/*
 * emWin XBF 字体接入。
 *
 * 使用 GUI_XBF_TYPE_PROP（标准比例位图 XBF），字模数据通过
 * FontStore_XBF_GetData 回调按需从后端读取（当前为 W25Q128）。
 * GUI_FONT 与 GUI_XBF_DATA 结构体需在整个字体使用期间保持有效，
 * 因此定义为 static。
 */

static GUI_FONT     s_xbfFont;
static GUI_XBF_DATA s_xbfData;
static int          s_fontCreated = 0;

/* emWin 的 U32 在 AC6 上是 unsigned long，与 uint32_t(unsigned int) 类型不同，
 * 这里用一个签名严格匹配的包装函数，再调用中间层的通用回调。 */
static int _XBFGetData(U32 off, U16 numBytes, void *pVoid, void *pBuffer)
{
    return FontStore_XBF_GetData((uint32_t)off, (uint16_t)numBytes, pVoid, pBuffer);
}

int FontStore_GUI_InstallDemoFont(void)
{
    FontStore_Image image;

    image.pData = g_fontXbfImage;
    image.size  = g_fontXbfImageSize;

    return FontStore_EnsureFont(&image);
}

int FontStore_GUI_Init(void)
{
    int ret;

    if (s_fontCreated)
    {
        return 0;
    }

    /* 1. 初始化字库存储（OCTOSPI + W25Q128） */
    if (FontStore_Init() != 0)
    {
        return -1;
    }

    /* 2. 这一版：确保示例字库已写入 W25Q128（仅首次） */
    ret = FontStore_GUI_InstallDemoFont();
    if (ret != 0)
    {
        return -1;
    }

    /* 3. 启用 UTF-8 字符串编码。
     *    XBF 字库按 Unicode 码点索引；MDK/Keil 中源文件字符串为 UTF-8，
     *    开启后 emWin 会把 UTF-8 字节流解码成 Unicode 再查 XBF 索引表。
     *    必须在创建控件、设置中文文本之前调用。 */
    GUI_UC_SetEncodeUTF8();

    /* 4. 创建 XBF 字体：字库基址作为 pVoid 传给回调
     *    回调内部通过 FontStore_Read 读取，pVoid 当前忽略。 */
    ret = GUI_XBF_CreateFont(&s_xbfFont,
                             &s_xbfData,
                             GUI_XBF_TYPE_PROP,
                             _XBFGetData,
                             (void *)FontStore_GetBaseAddr());
    if (ret != 0)
    {
        return -1;
    }

    s_fontCreated = 1;
    return 0;
}

void *FontStore_GUI_GetFont(void)
{
    /*
     * FontStore_GUI_Init() 失败时 s_xbfFont 仍是全零结构体，
     * 若直接返回给 TEXT_SetFont()，emWin 绘制时会拿到无效的
     * 字体分发函数，轻则空白、重则 HardFault。
     * 只有字体真正创建成功才暴露句柄，页面据此降级为系统 ASCII 字体。
     */
    return s_fontCreated ? (void *)&s_xbfFont : NULL;
}
