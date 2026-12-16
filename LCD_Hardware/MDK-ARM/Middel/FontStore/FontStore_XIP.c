#include "FontStore.h"
#include "Inf_W25Q128.h"
#include "stm32h5xx_hal.h"
#include <string.h>

/*
 * XIP 内存映射后端（预留扩展）
 *
 * 与 QSPI 回调后端的区别：
 *   - 回调后端：emWin 每次要字模都调用 GetData，软件发起一次 QSPI 读；
 *   - XIP 后端：初始化时把 W25Q128 配置成内存映射模式，映射到 0x90000000，
 *     emWin 用普通指针即可读字模，硬件自动发 QSPI 命令，速度更快。
 *
 * 如何启用：
 *   1. 在 FontStore_Config.h 把 FONT_STORE_BACKEND_SELECT 改为 FONT_STORE_BACKEND_XIP；
 *   2. 补全本文件中 XIP 读命令配置（Instruction/Address/Data 四线 + DummyCycles）；
 *   3. emWin 侧调用 GUI_XBF 时，把 GetData 回调换成直接内存拷贝（见文件末尾说明）。
 *
 * 当前为可编译的预留实现：Read 仍退回 W25Q128_Read，保证切换宏后系统可用，
 * 后续接 XIP 时只需替换 FontStore_XIP_Read 内部为指针拷贝。
 */

/* OCTOSPI 内存映射起始地址（见 stm32h5xx.h: OCTOSPI1_BASE） */
#define FONT_STORE_XIP_BASE  0x90000000UL

/* XSPI 句柄（与 W25Q128 驱动共用同一个外设实例） */
extern XSPI_HandleTypeDef g_hxspi;

int FontStore_XIP_Init(void)
{
    /* 先完成基础初始化（GPIO + 时钟 + QE） */
    if (W25Q128_Init() != 0)
    {
        return -1;
    }

    /*
     * TODO(XIP): 配置内存映射模式
     * XSPI_RegularCmdTypeDef cmd = {0};
     * cmd.OperationType    = HAL_XSPI_OPTYPE_READ_CFG;
     * cmd.Instruction      = 0xEB;             // Fast Read Quad I/O
     * cmd.InstructionMode  = HAL_XSPI_INSTRUCTION_1_LINE;
     * cmd.AddressMode      = HAL_XSPI_ADDRESS_4_LINES;
     * cmd.AddressWidth     = HAL_XSPI_ADDRESS_24_BITS;
     * cmd.DataMode         = HAL_XSPI_DATA_4_LINES;
     * cmd.DummyCycles      = 8;
     * cmd.SIOOMode         = HAL_XSPI_SIOO_INST_ONLY_FIRST_CMD;
     * XSPI_MemoryMappedTypeDef mm = {0};
     * HAL_XSPI_MemoryMapped(&g_hxspi, &mm);
     *
     * 注意：进入 XIP 后不能直接擦写 Flash，需先 HAL_XSPI_Abort() 退出内存映射。
     */
    return 0;
}

int FontStore_XIP_Read(uint32_t off, void *pBuffer, uint32_t len)
{
    /* 预留实现：当前退回 QSPI 读，保证切宏后功能可用。
     * 启用 XIP 后改为：
     *   memcpy(pBuffer, (const void *)(FONT_STORE_XIP_BASE +
     *          FONT_STORE_FLASH_FONT_ADDR + off), len);
     * 即可实现零命令开销的字模读取。 */
    return W25Q128_Read(FONT_STORE_FLASH_FONT_ADDR + off, (uint8_t *)pBuffer, len);
}

uint32_t FontStore_XIP_GetBaseAddr(void)
{
    /* XIP 模式下字库基址 = 映射基址 + 片内偏移，可直接当指针用 */
    return FONT_STORE_XIP_BASE + FONT_STORE_FLASH_FONT_ADDR;
}
