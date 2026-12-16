#include "FontStore.h"
#include "Inf_W25Q128.h"

/*
 * QSPI 回调后端（当前使用）
 *
 * emWin 的 GUI_XBF 通过 FontStore_XBF_GetData 回调请求字模数据，
 * 本后端把请求转成 W25Q128 的 Quad 读。字库不占 MCU 内存，
 * 每次只读 emWin 请求的字节数（通常几十字节），适合小 RAM 系统。
 */

int FontStore_QSPI_Init(void)
{
    /* 初始化 OCTOSPI + W25Q128（置 QE 位） */
    return W25Q128_Init();
}

int FontStore_QSPI_Read(uint32_t off, void *pBuffer, uint32_t len)
{
    return W25Q128_Read(FONT_STORE_FLASH_FONT_ADDR + off, (uint8_t *)pBuffer, len);
}

uint32_t FontStore_QSPI_GetBaseAddr(void)
{
    /* QSPI 后端下字库位于 W25Q128 内部，返回其片内偏移；
     * emWin 通过回调访问，不会直接使用这个值作为指针。 */
    return FONT_STORE_FLASH_FONT_ADDR;
}
