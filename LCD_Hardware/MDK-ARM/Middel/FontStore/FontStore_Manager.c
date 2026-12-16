#include "FontStore.h"
#include "Inf_W25Q128.h"
#include <stddef.h>

/*
 * 字库存储统一入口。
 *
 * 后端选择由 FontStore_Config.h 的 FONT_STORE_BACKEND_SELECT 决定：
 *   - FONT_STORE_BACKEND_QSPI_CB : emWin 通过 GetData 回调读 W25Q128
 *   - FONT_STORE_BACKEND_XIP     : W25Q128 映射到 0x90000000，按地址取字
 *
 * 切换只改宏，两个后端文件都参与编译（与 AppDisplay 的分层风格一致）。
 * 写/擦除始终走 W25Q128 驱动，与后端无关。
 */

/* 后端内部函数（各后端文件实现） */
int FontStore_QSPI_Init(void);
int FontStore_QSPI_Read(uint32_t off, void *pBuffer, uint32_t len);
uint32_t FontStore_QSPI_GetBaseAddr(void);

int FontStore_XIP_Init(void);
int FontStore_XIP_Read(uint32_t off, void *pBuffer, uint32_t len);
uint32_t FontStore_XIP_GetBaseAddr(void);

static int s_fontstore_ready = 0;

int FontStore_Init(void)
{
    if (s_fontstore_ready)
    {
        return 0;
    }

#if (FONT_STORE_BACKEND_SELECT == FONT_STORE_BACKEND_QSPI_CB)
    if (FontStore_QSPI_Init() != 0)
#elif (FONT_STORE_BACKEND_SELECT == FONT_STORE_BACKEND_XIP)
    if (FontStore_XIP_Init() != 0)
#endif
    {
        return -1;
    }

    s_fontstore_ready = 1;
    return 0;
}

int FontStore_Read(uint32_t off, void *pBuffer, uint32_t len)
{
    if (!s_fontstore_ready || (pBuffer == NULL) || (len == 0U))
    {
        return -1;
    }

#if (FONT_STORE_BACKEND_SELECT == FONT_STORE_BACKEND_QSPI_CB)
    return FontStore_QSPI_Read(off, pBuffer, len);
#elif (FONT_STORE_BACKEND_SELECT == FONT_STORE_BACKEND_XIP)
    return FontStore_XIP_Read(off, pBuffer, len);
#endif
}

int FontStore_Write(uint32_t off, const void *pData, uint32_t len)
{
    if (!s_fontstore_ready || (pData == NULL) || (len == 0U))
    {
        return -1;
    }
    /* 写入与后端无关，始终走 W25Q128 驱动 */
    return W25Q128_Write(FONT_STORE_FLASH_FONT_ADDR + off, (const uint8_t *)pData, len);
}

uint32_t FontStore_GetBaseAddr(void)
{
#if (FONT_STORE_BACKEND_SELECT == FONT_STORE_BACKEND_QSPI_CB)
    return FontStore_QSPI_GetBaseAddr();
#elif (FONT_STORE_BACKEND_SELECT == FONT_STORE_BACKEND_XIP)
    return FontStore_XIP_GetBaseAddr();
#endif
}

int FontStore_IsXIP(void)
{
#if (FONT_STORE_BACKEND_SELECT == FONT_STORE_BACKEND_XIP)
    return 1;
#else
    return 0;
#endif
}

int FontStore_XBF_GetData(uint32_t off, uint16_t numBytes, void *pVoid, void *pBuffer)
{
    (void)pVoid;  /* QSPI 后端忽略；XIP 后端可将其作为基址参数 */

    if ((pBuffer == NULL) || (numBytes == 0U))
    {
        return 1;
    }
    return (FontStore_Read(off, pBuffer, numBytes) == 0) ? 0 : 1;
}

uint32_t FontStore_ReadID(void)
{
    if (FontStore_Init() != 0)
    {
        return 0U;
    }
    return W25Q128_ReadID();
}
