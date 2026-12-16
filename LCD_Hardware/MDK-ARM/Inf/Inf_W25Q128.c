#include "Inf_W25Q128.h"
#include "stm32h5xx_hal.h"
#include "FontStore_Config.h"
#include <string.h>

/*
 * W25Q128 驱动实现（OCTOSPI1 / HAL_XSPI，间接模式单线指令 + 四线数据）
 *
 * 读取使用 0x6B（Fast Read Quad Output）：1 线指令 + 1 线地址 + 8 dummy
 * + 4 线数据，与下面 W25Q128_Read() 里 HAL_XSPI_ADDRESS_1_LINE /
 * DATA_4_LINES / DummyCycles=8 的配置严格匹配。
 *
 * 注意：此前误用 0xEB（Fast Read Quad I/O），该命令要求【4 线地址】+ mode byte，
 * 与单线地址配置不匹配，Flash 按四线解释地址 -> 回读全是 0xFF。已改为 0x6B。
 * 写/擦除使用单线命令，与 Quad Enable 位无关。
 */

/*---------- W25Q128 指令集 ----------*/
#define W25X_WRITE_ENABLE       0x06U
#define W25X_WRITE_DISABLE      0x04U
#define W25X_READ_STATUS_REG1   0x05U
#define W25X_READ_STATUS_REG2   0x35U
#define W25X_WRITE_STATUS_REG1  0x01U
#define W25X_WRITE_STATUS_REG2  0x50U
#define W25X_READ_DATA          0x03U
#define W25X_FAST_READ_QUAD     0x6BU  /* Fast Read Quad Output: 1线指令/地址 + 4线数据 */
#define W25X_PAGE_PROGRAM       0x02U
#define W25X_SECTOR_ERASE       0x20U
#define W25X_BLOCK32K_ERASE     0x52U
#define W25X_BLOCK64K_ERASE     0xD8U
#define W25X_CHIP_ERASE         0xC7U
#define W25X_READ_JEDEC_ID      0x9FU
#define W25X_POWER_DOWN         0xB9U
#define W25X_RELEASE_POWERDOWN  0xABU

#define W25X_STATUS_BUSY        0x01U
#define W25X_STATUS_QE          0x02U  /* 状态寄存器2 bit1 */
#define W25X_DUMMY_CYCLES_QUAD  8U

#define W25X_TIMEOUT_MS         1000U

/* XIP 后端扩展时需要访问同一外设句柄，故全局可见 */
XSPI_HandleTypeDef g_hxspi = {0};
static uint8_t g_xspi_initialized = 0U;

/* 长耗时擦写的进度钩子：默认空实现，应用层可覆盖为喂狗等动作。
 * 用 __attribute__((weak)) 而非 CMSIS 的 __weak，避免依赖头文件包含顺序。 */
__attribute__((weak)) void W25Q128_Yield(void)
{
}

/*---------- 底层命令封装 ----------*/

/* 发送仅指令的命令（如写使能、擦除） */
static int W25X_SendCmdOnly(uint8_t cmd)
{
    XSPI_RegularCmdTypeDef s_command = {0};

    s_command.OperationType      = HAL_XSPI_OPTYPE_COMMON_CFG;
    s_command.IOSelect           = HAL_XSPI_SELECT_IO_3_0;
    s_command.InstructionMode    = HAL_XSPI_INSTRUCTION_1_LINE;
    s_command.InstructionWidth   = HAL_XSPI_INSTRUCTION_8_BITS;
    s_command.Instruction        = cmd;
    s_command.AddressMode        = HAL_XSPI_ADDRESS_NONE;
    s_command.AlternateBytesMode = HAL_XSPI_ALT_BYTES_NONE;
    s_command.DataMode           = HAL_XSPI_DATA_NONE;
    s_command.DummyCycles        = 0U;
    s_command.DQSMode            = HAL_XSPI_DQS_DISABLE;
    s_command.SIOOMode           = HAL_XSPI_SIOO_INST_EVERY_CMD;

    return (HAL_XSPI_Command(&g_hxspi, &s_command, HAL_XSPI_TIMEOUT_DEFAULT_VALUE) == HAL_OK) ? 0 : -1;
}

/* 发送带 24 位地址、无数据的命令（扇区擦除） */
static int W25X_SendAddrCmd(uint8_t cmd, uint32_t addr)
{
    XSPI_RegularCmdTypeDef s_command = {0};

    s_command.OperationType      = HAL_XSPI_OPTYPE_COMMON_CFG;
    s_command.IOSelect           = HAL_XSPI_SELECT_IO_3_0;
    s_command.InstructionMode    = HAL_XSPI_INSTRUCTION_1_LINE;
    s_command.InstructionWidth   = HAL_XSPI_INSTRUCTION_8_BITS;
    s_command.Instruction        = cmd;
    s_command.AddressMode        = HAL_XSPI_ADDRESS_1_LINE;
    s_command.AddressWidth       = HAL_XSPI_ADDRESS_24_BITS;
    s_command.Address            = addr;
    s_command.AlternateBytesMode = HAL_XSPI_ALT_BYTES_NONE;
    s_command.DataMode           = HAL_XSPI_DATA_NONE;
    s_command.DummyCycles        = 0U;
    s_command.DQSMode            = HAL_XSPI_DQS_DISABLE;
    s_command.SIOOMode           = HAL_XSPI_SIOO_INST_EVERY_CMD;

    return (HAL_XSPI_Command(&g_hxspi, &s_command, HAL_XSPI_TIMEOUT_DEFAULT_VALUE) == HAL_OK) ? 0 : -1;
}

/* 读状态寄存器（1 或 2） */
static int W25X_ReadStatusReg(uint8_t cmd, uint8_t *pStatus)
{
    XSPI_RegularCmdTypeDef s_command = {0};

    s_command.OperationType      = HAL_XSPI_OPTYPE_COMMON_CFG;
    s_command.IOSelect           = HAL_XSPI_SELECT_IO_3_0;
    s_command.InstructionMode    = HAL_XSPI_INSTRUCTION_1_LINE;
    s_command.InstructionWidth   = HAL_XSPI_INSTRUCTION_8_BITS;
    s_command.Instruction        = cmd;
    s_command.AddressMode        = HAL_XSPI_ADDRESS_NONE;
    s_command.AlternateBytesMode = HAL_XSPI_ALT_BYTES_NONE;
    s_command.DataMode           = HAL_XSPI_DATA_1_LINE;
    s_command.DataLength         = 1U;
    s_command.DummyCycles        = 0U;
    s_command.DQSMode            = HAL_XSPI_DQS_DISABLE;
    s_command.SIOOMode           = HAL_XSPI_SIOO_INST_EVERY_CMD;

    if (HAL_XSPI_Command(&g_hxspi, &s_command, HAL_XSPI_TIMEOUT_DEFAULT_VALUE) != HAL_OK)
    {
        return -1;
    }
    return (HAL_XSPI_Receive(&g_hxspi, pStatus, HAL_XSPI_TIMEOUT_DEFAULT_VALUE) == HAL_OK) ? 0 : -1;
}

/* 写状态寄存器2（用于置 QE 位） */
static int W25X_WriteStatusReg2(uint8_t value)
{
    XSPI_RegularCmdTypeDef s_command = {0};
    uint8_t data[2] = {0U, value};  /* 状态寄存器1=0, 状态寄存器2=value */

    s_command.OperationType      = HAL_XSPI_OPTYPE_COMMON_CFG;
    s_command.IOSelect           = HAL_XSPI_SELECT_IO_3_0;
    s_command.InstructionMode    = HAL_XSPI_INSTRUCTION_1_LINE;
    s_command.InstructionWidth   = HAL_XSPI_INSTRUCTION_8_BITS;
    s_command.Instruction        = 0x01U;  /* Write Status Register，连续写 SR1+SR2 */
    s_command.AddressMode        = HAL_XSPI_ADDRESS_NONE;
    s_command.AlternateBytesMode = HAL_XSPI_ALT_BYTES_NONE;
    s_command.DataMode           = HAL_XSPI_DATA_1_LINE;
    s_command.DataLength         = 2U;
    s_command.DummyCycles        = 0U;
    s_command.DQSMode            = HAL_XSPI_DQS_DISABLE;
    s_command.SIOOMode           = HAL_XSPI_SIOO_INST_EVERY_CMD;

    if (W25X_SendCmdOnly(W25X_WRITE_ENABLE) != 0)
    {
        return -1;
    }
    if (HAL_XSPI_Command(&g_hxspi, &s_command, HAL_XSPI_TIMEOUT_DEFAULT_VALUE) != HAL_OK)
    {
        return -1;
    }
    return (HAL_XSPI_Transmit(&g_hxspi, data, HAL_XSPI_TIMEOUT_DEFAULT_VALUE) == HAL_OK) ? 0 : -1;
}

/* 等待空闲（BUSY 位清零） */
static int W25X_WaitReady(uint32_t timeoutMs)
{
    uint8_t status = 0U;
    uint32_t tickstart = HAL_GetTick();
    int readFail = 0;

    do
    {
        if (W25X_ReadStatusReg(W25X_READ_STATUS_REG1, &status) == 0)
        {
            if ((status & W25X_STATUS_BUSY) == 0U)
            {
                return 0;
            }
        }
        else
        {
            readFail++;
        }
    } while ((HAL_GetTick() - tickstart) < timeoutMs);

    /* 诊断关键：status=0xFF 通常是 MISO 无响应（接线/CS/时钟问题）；
     * readFail 很大说明读状态寄存器命令本身失败。 */
    W25Q_DBG("[W25Q] WaitReady TIMEOUT status=0x%02X readFail=%d\r\n",
             status, readFail);
    return -1;
}

/*---------- 初始化 ----------*/

/* OCTOSPI1 MSP 初始化：GPIO + 时钟（在 HAL_XSPI_Init 中被回调） */
void HAL_XSPI_MspInit(XSPI_HandleTypeDef *hxspi)
{
    GPIO_InitTypeDef GPIO_InitStruct = {0};

    if (hxspi->Instance != OCTOSPI1)
    {
        return;
    }

    __HAL_RCC_OSPI1_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_GPIOD_CLK_ENABLE();
    __HAL_RCC_GPIOE_CLK_ENABLE();

    /* NCS: PB6, AF10 */
    GPIO_InitStruct.Pin       = GPIO_PIN_6;
    GPIO_InitStruct.Mode      = GPIO_MODE_AF_PP;
    GPIO_InitStruct.Pull      = GPIO_NOPULL;
    GPIO_InitStruct.Speed     = GPIO_SPEED_FREQ_HIGH;
    GPIO_InitStruct.Alternate = GPIO_AF10_OCTOSPI1;
    HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

    /* CLK: PB2, AF9 */
    GPIO_InitStruct.Pin       = GPIO_PIN_2;
    GPIO_InitStruct.Alternate = GPIO_AF9_OCTOSPI1;
    HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

    /* IO0: PD11, IO1: PD12, IO3: PD13, AF9 */
    GPIO_InitStruct.Pin       = GPIO_PIN_11 | GPIO_PIN_12 | GPIO_PIN_13;
    GPIO_InitStruct.Alternate = GPIO_AF9_OCTOSPI1;
    HAL_GPIO_Init(GPIOD, &GPIO_InitStruct);

    /* IO2: PE2, AF9 */
    GPIO_InitStruct.Pin       = GPIO_PIN_2;
    GPIO_InitStruct.Alternate = GPIO_AF9_OCTOSPI1;
    HAL_GPIO_Init(GPIOE, &GPIO_InitStruct);
}

int W25Q128_Init(void)
{
    uint8_t status2 = 0U;

    if (g_xspi_initialized)
    {
        return 0;
    }

    /* OCTOSPI 时钟源选择 HCLK = 250MHz（ioc 中 RCC.HCLKFreq_Value=250000000）。
     * 分频 4 -> SCK = 62.5MHz，低于 W25Q128 104MHz 上限。 */
    __HAL_RCC_OSPI_CONFIG(RCC_OSPICLKSOURCE_HCLK);

    g_hxspi.Instance = OCTOSPI1;
    g_hxspi.Init.FifoThresholdByte       = 4U;
    g_hxspi.Init.MemoryMode              = HAL_XSPI_SINGLE_MEM;  /* 单 Flash，非双内存模式 */
    g_hxspi.Init.MemoryType              = HAL_XSPI_MEMTYPE_MACRONIX;
    g_hxspi.Init.MemorySize              = HAL_XSPI_SIZE_16MB;   /* W25Q128 = 16MB -> 24 位地址 */
    g_hxspi.Init.ChipSelectHighTimeCycle = 1U;
    g_hxspi.Init.FreeRunningClock        = HAL_XSPI_FREERUNCLK_DISABLE;
    g_hxspi.Init.ClockMode               = HAL_XSPI_CLOCK_MODE_0;
    g_hxspi.Init.WrapSize                = HAL_XSPI_WRAP_NOT_SUPPORTED;
    g_hxspi.Init.ClockPrescaler          = FONT_STORE_XSPI_PRESCALER;
    g_hxspi.Init.SampleShifting          = HAL_XSPI_SAMPLE_SHIFT_NONE;
    g_hxspi.Init.DelayHoldQuarterCycle   = HAL_XSPI_DHQC_DISABLE;
    g_hxspi.Init.ChipSelectBoundary      = HAL_XSPI_BONDARYOF_NONE;
    g_hxspi.Init.DelayBlockBypass        = HAL_XSPI_DELAY_BLOCK_ON;
    g_hxspi.Init.Refresh                 = 0U;

    if (HAL_XSPI_Init(&g_hxspi) != HAL_OK)
    {
        W25Q_DBG("[W25Q] Init HAL_XSPI_Init FAILED\r\n");
        return -1;
    }

    g_xspi_initialized = 1U;
    W25Q_DBG("[W25Q] Init OK prescaler=%u\r\n", (unsigned)FONT_STORE_XSPI_PRESCALER);

    /* 置位 QE（Quad Enable），使 IO2/IO3 作为数据线 */
    if (W25X_ReadStatusReg(W25X_READ_STATUS_REG2, &status2) == 0)
    {
        W25Q_DBG("[W25Q] SR2=0x%02X (QE bit=%d)\r\n",
                 status2, (status2 & W25X_STATUS_QE) ? 1 : 0);
        if ((status2 & W25X_STATUS_QE) == 0U)
        {
            int wr = W25X_WriteStatusReg2(status2 | W25X_STATUS_QE);
            int rd = W25X_WaitReady(W25X_TIMEOUT_MS);
            W25Q_DBG("[W25Q] set QE wr=%d wait=%d\r\n", wr, rd);
        }
    }
    else
    {
        W25Q_DBG("[W25Q] ReadStatusReg2 FAILED (QE not set!)\r\n");
    }

    return 0;
}

/*---------- 公共 API ----------*/

uint32_t W25Q128_ReadID(void)
{
    XSPI_RegularCmdTypeDef s_command = {0};
    uint8_t id[3] = {0U, 0U, 0U};

    if (!g_xspi_initialized)
    {
        return 0U;
    }

    s_command.OperationType      = HAL_XSPI_OPTYPE_COMMON_CFG;
    s_command.IOSelect           = HAL_XSPI_SELECT_IO_3_0;
    s_command.InstructionMode    = HAL_XSPI_INSTRUCTION_1_LINE;
    s_command.InstructionWidth   = HAL_XSPI_INSTRUCTION_8_BITS;
    s_command.Instruction        = W25X_READ_JEDEC_ID;
    s_command.AddressMode        = HAL_XSPI_ADDRESS_NONE;
    s_command.AlternateBytesMode = HAL_XSPI_ALT_BYTES_NONE;
    s_command.DataMode           = HAL_XSPI_DATA_1_LINE;
    s_command.DataLength         = 3U;
    s_command.DummyCycles        = 0U;
    s_command.DQSMode            = HAL_XSPI_DQS_DISABLE;
    s_command.SIOOMode           = HAL_XSPI_SIOO_INST_EVERY_CMD;

    if (HAL_XSPI_Command(&g_hxspi, &s_command, HAL_XSPI_TIMEOUT_DEFAULT_VALUE) != HAL_OK)
    {
        W25Q_DBG("[W25Q] ReadID CMD FAILED\r\n");
        return 0U;
    }
    if (HAL_XSPI_Receive(&g_hxspi, id, HAL_XSPI_TIMEOUT_DEFAULT_VALUE) != HAL_OK)
    {
        W25Q_DBG("[W25Q] ReadID RECV FAILED\r\n");
        return 0U;
    }

    {
        uint32_t jedec = ((uint32_t)id[0] << 16) | ((uint32_t)id[1] << 8) | (uint32_t)id[2];
        W25Q_DBG("[W25Q] ReadID = 0x%06X (raw %02X %02X %02X) expect 0x%06X\r\n",
                 jedec, id[0], id[1], id[2], (unsigned)W25Q128_JEDEC_ID);
        return jedec;
    }
}

int W25Q128_Read(uint32_t addr, uint8_t *pData, uint32_t len)
{
    XSPI_RegularCmdTypeDef s_command = {0};

    if (!g_xspi_initialized || (pData == NULL) || (len == 0U))
    {
        return -1;
    }

    s_command.OperationType      = HAL_XSPI_OPTYPE_COMMON_CFG;
    s_command.IOSelect           = HAL_XSPI_SELECT_IO_3_0;
    s_command.InstructionMode    = HAL_XSPI_INSTRUCTION_1_LINE;
    s_command.InstructionWidth   = HAL_XSPI_INSTRUCTION_8_BITS;
    s_command.AddressMode        = HAL_XSPI_ADDRESS_1_LINE;
    s_command.AddressWidth       = HAL_XSPI_ADDRESS_24_BITS;
    s_command.Address            = addr;
    s_command.AlternateBytesMode = HAL_XSPI_ALT_BYTES_NONE;
    s_command.DQSMode            = HAL_XSPI_DQS_DISABLE;
    s_command.SIOOMode           = HAL_XSPI_SIOO_INST_EVERY_CMD;

#if (W25Q128_READ_SINGLE_LINE)
    /* 单线普通读 0x03：1线指令 + 1线24位地址 + 0 dummy + 1线数据。
     * 只用 IO0(DI)/IO1(DO)，不依赖 IO2/IO3，调试对比用。 */
    s_command.Instruction        = W25X_READ_DATA;
    s_command.DataMode           = HAL_XSPI_DATA_1_LINE;
    s_command.DataLength         = len;
    s_command.DummyCycles        = 0U;
#else
    /* 四线快速读 0x6B：1线指令 + 1线24位地址 + 8 dummy + 4线数据 */
    s_command.Instruction        = W25X_FAST_READ_QUAD;
    s_command.DataMode           = HAL_XSPI_DATA_4_LINES;
    s_command.DataLength         = len;
    s_command.DummyCycles        = W25X_DUMMY_CYCLES_QUAD;
#endif

    if (HAL_XSPI_Command(&g_hxspi, &s_command, HAL_XSPI_TIMEOUT_DEFAULT_VALUE) != HAL_OK)
    {
        return -1;
    }
    return (HAL_XSPI_Receive(&g_hxspi, pData, HAL_XSPI_TIMEOUT_DEFAULT_VALUE) == HAL_OK) ? 0 : -1;
}

int W25Q128_PageProgram(uint32_t addr, const uint8_t *pData, uint32_t len)
{
    XSPI_RegularCmdTypeDef s_command = {0};

    if (!g_xspi_initialized || (pData == NULL) || (len == 0U) || (len > W25Q128_PAGE_SIZE))
    {
        return -1;
    }

    if (W25X_SendCmdOnly(W25X_WRITE_ENABLE) != 0)
    {
        return -1;
    }

    s_command.OperationType      = HAL_XSPI_OPTYPE_COMMON_CFG;
    s_command.IOSelect           = HAL_XSPI_SELECT_IO_3_0;
    s_command.InstructionMode    = HAL_XSPI_INSTRUCTION_1_LINE;
    s_command.InstructionWidth   = HAL_XSPI_INSTRUCTION_8_BITS;
    s_command.Instruction        = W25X_PAGE_PROGRAM;
    s_command.AddressMode        = HAL_XSPI_ADDRESS_1_LINE;
    s_command.AddressWidth       = HAL_XSPI_ADDRESS_24_BITS;
    s_command.Address            = addr;
    s_command.AlternateBytesMode = HAL_XSPI_ALT_BYTES_NONE;
    s_command.DataMode           = HAL_XSPI_DATA_1_LINE;
    s_command.DataLength         = len;
    s_command.DummyCycles        = 0U;
    s_command.DQSMode            = HAL_XSPI_DQS_DISABLE;
    s_command.SIOOMode           = HAL_XSPI_SIOO_INST_EVERY_CMD;

    if (HAL_XSPI_Command(&g_hxspi, &s_command, HAL_XSPI_TIMEOUT_DEFAULT_VALUE) != HAL_OK)
    {
        return -1;
    }
    if (HAL_XSPI_Transmit(&g_hxspi, (uint8_t *)pData, HAL_XSPI_TIMEOUT_DEFAULT_VALUE) != HAL_OK)
    {
        return -1;
    }
    return W25X_WaitReady(W25X_TIMEOUT_MS);
}

int W25Q128_EraseSector(uint32_t addr)
{
    uint32_t sectorAddr = addr & ~(W25Q128_SECTOR_SIZE - 1U);

    if (!g_xspi_initialized)
    {
        return -1;
    }
    if (W25X_SendCmdOnly(W25X_WRITE_ENABLE) != 0)
    {
        return -1;
    }
    if (W25X_SendAddrCmd(W25X_SECTOR_ERASE, sectorAddr) != 0)
    {
        return -1;
    }
    return W25X_WaitReady(W25X_TIMEOUT_MS);
}

int W25Q128_Write(uint32_t addr, const uint8_t *pData, uint32_t len)
{
    uint32_t offset = 0U;
    uint32_t curAddr = addr;
    uint32_t chunk;

    if (!g_xspi_initialized || (pData == NULL))
    {
        return -1;
    }

    W25Q_DBG("[W25Q] Write START addr=0x%06X len=%u\r\n", (unsigned)addr, (unsigned)len);

    /* 按扇区擦除覆盖到的范围 */
    {
        uint32_t startSector = addr & ~(W25Q128_SECTOR_SIZE - 1U);
        uint32_t endAddr = (len > 0U) ? (addr + len - 1U) : addr;
        uint32_t endSector = endAddr & ~(W25Q128_SECTOR_SIZE - 1U);
        uint32_t s;
        uint32_t sectorIdx = 0U;

        W25Q_DBG("[W25Q] erase sectors 0x%06X..0x%06X\r\n",
                 (unsigned)startSector, (unsigned)endSector);
        for (s = startSector; s <= endSector; s += W25Q128_SECTOR_SIZE)
        {
            if (W25Q128_EraseSector(s) != 0)
            {
                W25Q_DBG("[W25Q] ERASE FAIL at sector 0x%06X (idx=%u)\r\n",
                         (unsigned)s, (unsigned)sectorIdx);
                return -1;
            }
            W25Q128_Yield();
            sectorIdx++;
            if ((sectorIdx & 0x1FU) == 0U)   /* 每 32 个扇区报一次进度 */
            {
                W25Q_DBG("[W25Q] erased %u sectors...\r\n", (unsigned)sectorIdx);
            }
        }
        W25Q_DBG("[W25Q] erase DONE (%u sectors)\r\n", (unsigned)sectorIdx);
    }

    /* 分页写入 */
    W25Q_DBG("[W25Q] page program START\r\n");
    {
        uint32_t pageIdx = 0U;
        while (offset < len)
        {
            curAddr = addr + offset;
            chunk = W25Q128_PAGE_SIZE - (curAddr % W25Q128_PAGE_SIZE);
            if (chunk > (len - offset))
            {
                chunk = len - offset;
            }
            if (W25Q128_PageProgram(curAddr, pData + offset, chunk) != 0)
            {
                W25Q_DBG("[W25Q] PAGE PROGRAM FAIL addr=0x%06X len=%u (idx=%u)\r\n",
                         (unsigned)curAddr, (unsigned)chunk, (unsigned)pageIdx);
                return -1;
            }
            W25Q128_Yield();
            offset += chunk;
            pageIdx++;
            if ((pageIdx & 0x3FU) == 0U)   /* 每 64 页报一次进度 */
            {
                W25Q_DBG("[W25Q] programmed %u pages...\r\n", (unsigned)pageIdx);
            }
        }
        W25Q_DBG("[W25Q] page program DONE (%u pages)\r\n", (unsigned)pageIdx);
    }

    W25Q_DBG("[W25Q] Write DONE\r\n");
    return 0;
}

int W25Q128_EnableQuad(void)
{
    uint8_t status2 = 0U;

    if (!g_xspi_initialized)
    {
        return -1;
    }
    if (W25X_ReadStatusReg(W25X_READ_STATUS_REG2, &status2) != 0)
    {
        return -1;
    }
    if (status2 & W25X_STATUS_QE)
    {
        return 0;
    }
    status2 |= W25X_STATUS_QE;
    return W25X_WriteStatusReg2(status2);
}
