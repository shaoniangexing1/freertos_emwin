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

    W25Q_DBG("[FONT] EnsureFont size=%u pData=0x%08X\r\n",
             (unsigned)pImage->size, (unsigned)(uintptr_t)pImage->pData);

    /* 1. 读取已有标记 */
    if (W25Q128_Read(FONT_STORE_MAGIC_ADDR, (uint8_t *)&mark, sizeof(mark)) != 0)
    {
        W25Q_DBG("[FONT] read MARK FAILED\r\n");
        return -1;
    }
    W25Q_DBG("[FONT] MARK magic=0x%08X size=%u (want magic=0x%08X size=%u)\r\n",
             (unsigned)mark.magic, (unsigned)mark.imageSize,
             (unsigned)FONT_STORE_MAGIC_VALUE, (unsigned)pImage->size);

    /* 2. 首次写入判断：magic + 长度都匹配则跳过 */
    if ((mark.magic == FONT_STORE_MAGIC_VALUE) && (mark.imageSize == pImage->size))
    {
        W25Q_DBG("[FONT] MARK match -> skip write\r\n");
        return 0;  /* 已写入，直接返回 */
    }

    /* 3. 写入字库镜像 */
    W25Q_DBG("[FONT] writing font image...\r\n");
    if (W25Q128_Write(FONT_STORE_FLASH_FONT_ADDR,
                      pImage->pData, pImage->size) != 0)
    {
        W25Q_DBG("[FONT] WRITE image FAILED\r\n");
        return -1;
    }

    /* 4. 回读校验 */
    W25Q_DBG("[FONT] verify start\r\n");
    {
        uint8_t buf[64];
        uint32_t offset = 0U;
        uint32_t chunk;

        while (offset < pImage->size)
        {
            chunk = (pImage->size - offset) > sizeof(buf) ? sizeof(buf) : (pImage->size - offset);
            if (W25Q128_Read(FONT_STORE_FLASH_FONT_ADDR + offset, buf, chunk) != 0)
            {
                W25Q_DBG("[FONT] VERIFY READ FAIL offset=%u len=%u\r\n",
                         (unsigned)offset, (unsigned)chunk);
                return -1;
            }
            if (memcmp(buf, pImage->pData + offset, chunk) != 0)
            {
                /* 找到第一个不一致字节并打印，定位是"整块乱"还是"个别位错" */
                uint32_t k;
                uint32_t badOff = offset;
                for (k = 0U; k < chunk; k++)
                {
                    if (buf[k] != pImage->pData[offset + k])
                    {
                        badOff = offset + k;
                        break;
                    }
                }
                W25Q_DBG("[FONT] VERIFY MISMATCH at offset=%u (chunk=%u): flash=0x%02X want=0x%02X\r\n",
                         (unsigned)badOff, (unsigned)chunk,
                         buf[badOff - offset], pImage->pData[badOff]);
                W25Q_DBG("[FONT]   buf[0..3]=%02X %02X %02X %02X  want[0..3]=%02X %02X %02X %02X\r\n",
                         buf[0], buf[1], buf[2], buf[3],
                         pImage->pData[offset], pImage->pData[offset + 1],
                         pImage->pData[offset + 2], pImage->pData[offset + 3]);
                return -1;
            }
            /* 回读校验同样是长循环，给应用层喂狗机会 */
            W25Q128_Yield();
            offset += chunk;
            if ((offset & 0x3FU) == 0U)   /* 每 4KB 报一次进度 */
            {
                W25Q_DBG("[FONT] verified %u/%u\r\n", (unsigned)offset, (unsigned)pImage->size);
            }
        }
        W25Q_DBG("[FONT] verify DONE\r\n");
    }

    /* 5. 写标记（先擦标记扇区） */
    mark.magic = FONT_STORE_MAGIC_VALUE;
    mark.imageSize = pImage->size;
    W25Q_DBG("[FONT] writing MARK...\r\n");
    if (W25Q128_Write(FONT_STORE_MAGIC_ADDR, (const uint8_t *)&mark, sizeof(mark)) != 0)
    {
        W25Q_DBG("[FONT] WRITE MARK FAILED\r\n");
        return -1;
    }

    written = pImage->size;
    (void)written;
    W25Q_DBG("[FONT] EnsureFont OK\r\n");
    return 0;
}

int FontStore_CheckFont(uint32_t expectedSize)
{
    FontStore_Mark mark = {0U, 0U};

    if (FontStore_Init() != 0)
    {
        W25Q_DBG("[FONT] CheckFont: Init FAILED\r\n");
        return -1;
    }

    if (W25Q128_Read(FONT_STORE_MAGIC_ADDR, (uint8_t *)&mark, sizeof(mark)) != 0)
    {
        W25Q_DBG("[FONT] CheckFont: read MARK FAILED\r\n");
        return -1;
    }

    W25Q_DBG("[FONT] CheckFont MARK magic=0x%08X size=%u (want 0x%08X size=%u)\r\n",
             (unsigned)mark.magic, (unsigned)mark.imageSize,
             (unsigned)FONT_STORE_MAGIC_VALUE, (unsigned)expectedSize);

    if ((mark.magic == FONT_STORE_MAGIC_VALUE) && (mark.imageSize == expectedSize))
    {
        W25Q_DBG("[FONT] CheckFont OK (external font ready)\r\n");
        return 0;
    }

    W25Q_DBG("[FONT] CheckFont FAIL: external font NOT written or size mismatch\r\n");
    return -1;
}
