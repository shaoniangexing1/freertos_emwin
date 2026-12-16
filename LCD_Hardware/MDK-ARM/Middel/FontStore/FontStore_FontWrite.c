#include "FontStore.h"
#include "FontData_XBF.h"
#include "Inf_W25Q128.h"
#include <string.h>

/*
 * 程序自写入字库（这一版使用，仅首次写入）
 *
 * 策略：
 *   1. 读取 W25Q128 标记扇区（字库区之后的独立 4KB 扇区）；
 *   2. 若 magic 正确且 imageSize 与内部镜像一致 -> 字库已就绪，直接返回；
 *   3. 否则擦除字库区所需扇区，把内部 Flash 中的 XBF 镜像写入，
 *      最后写标记扇区。下次上电不再重写。
 *
 * 说明：字库数据从 FONT_STORE_FLASH_FONT_ADDR 原样写入，
 *       emWin XBF 回调收到的 offset 直接对应文件内偏移，无需额外偏移换算。
 */

/* 标记结构（8 字节，位于标记扇区起始） */
typedef struct
{
    uint32_t magic;
    uint32_t imageSize;
} FontStore_Mark;

int FontStore_EnsureFont(const FontStore_Image *pImage)
{
    FontStore_Mark mark = {0U, 0U};
    uint32_t written;

    if (FontStore_Init() != 0)
    {
        return -1;
    }
    if ((pImage == NULL) || (pImage->pData == NULL) || (pImage->size == 0U))
    {
        return -1;
    }

    /* 1. 读取已有标记 */
    if (W25Q128_Read(FONT_STORE_MAGIC_ADDR, (uint8_t *)&mark, sizeof(mark)) != 0)
    {
        return -1;
    }

    /* 2. 首次写入判断：magic + 长度都匹配则跳过 */
    if ((mark.magic == FONT_STORE_MAGIC_VALUE) && (mark.imageSize == pImage->size))
    {
        return 0;  /* 已写入，直接返回 */
    }

    /* 3. 写入字库镜像 */
    if (W25Q128_Write(FONT_STORE_FLASH_FONT_ADDR,
                      pImage->pData, pImage->size) != 0)
    {
        return -1;
    }

    /* 4. 回读校验 */
    {
        uint8_t buf[64];
        uint32_t offset = 0U;
        uint32_t chunk;

        while (offset < pImage->size)
        {
            chunk = (pImage->size - offset) > sizeof(buf) ? sizeof(buf) : (pImage->size - offset);
            if (W25Q128_Read(FONT_STORE_FLASH_FONT_ADDR + offset, buf, chunk) != 0)
            {
                return -1;
            }
            if (memcmp(buf, pImage->pData + offset, chunk) != 0)
            {
                return -1;
            }
            offset += chunk;
        }
    }

    /* 5. 写标记（先擦标记扇区） */
    mark.magic = FONT_STORE_MAGIC_VALUE;
    mark.imageSize = pImage->size;
    if (W25Q128_Write(FONT_STORE_MAGIC_ADDR, (const uint8_t *)&mark, sizeof(mark)) != 0)
    {
        return -1;
    }

    written = pImage->size;
    (void)written;
    return 0;
}
