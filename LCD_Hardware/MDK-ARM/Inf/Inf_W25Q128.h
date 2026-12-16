#ifndef INF_W25Q128_H
#define INF_W25Q128_H

#include <stdint.h>

/*
 * W25Q128 底层驱动（基于 STM32H562 OCTOSPI1 / HAL_XSPI）
 *
 * 引脚（Bank1，见原理图）：
 *   PB6  -> NCS   (GPIO_AF10)
 *   PB2  -> CLK   (GPIO_AF9)
 *   PD11 -> IO0   (GPIO_AF9)
 *   PD12 -> IO1   (GPIO_AF9)
 *   PE2  -> IO2   (GPIO_AF9)
 *   PD13 -> IO3   (GPIO_AF9)
 *
 * 初始化时钟源：PLL1Q = 250MHz（与 ioc 中 OCTOSPIMFreq_Value 一致）
 * 默认分频 4 -> SCK = 62.5MHz，低于 W25Q128 104MHz 上限。
 */

/* W25Q128 容量与页/扇区参数 */
#define W25Q128_TOTAL_SIZE      (16UL * 1024UL * 1024UL)  /* 16MB */
#define W25Q128_PAGE_SIZE       256U
#define W25Q128_SECTOR_SIZE     4096U
#define W25Q128_BLOCK32K_SIZE   (32UL * 1024UL)
#define W25Q128_BLOCK64K_SIZE   (64UL * 1024UL)

/* JEDEC ID */
#define W25Q128_JEDEC_ID        0xEF4018UL  /* Winbond W25Q128JV */

/* 初始化：配置 OCTOSPI1 与 GPIO，并进入四线读准备。成功返回 0 */
int W25Q128_Init(void);

/* 读取 JEDEC ID（24 位）。失败返回 0 */
uint32_t W25Q128_ReadID(void);

/* 读取任意长度数据 */
int W25Q128_Read(uint32_t addr, uint8_t *pData, uint32_t len);

/* 页写（调用方需保证不跨 256 字节页边界；内部会等待写完成） */
int W25Q128_PageProgram(uint32_t addr, const uint8_t *pData, uint32_t len);

/* 擦除一个 4KB 扇区（addr 会自动按扇区对齐） */
int W25Q128_EraseSector(uint32_t addr);

/* 写入任意长度数据（内部自动擦除所需扇区 + 分页写入） */
int W25Q128_Write(uint32_t addr, const uint8_t *pData, uint32_t len);

/* 进入/退出四线模式（Quad Enable，写状态寄存器 QE 位） */
int W25Q128_EnableQuad(void);

#endif /* INF_W25Q128_H */
