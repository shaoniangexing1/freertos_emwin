#ifndef FONTSTORE_H
#define FONTSTORE_H

#include "FontStore_Config.h"
#include <stdint.h>

/*
 * 字库存储中间层（Font Store Abstraction）
 *
 * 设计目标：
 *   1. 业务层/emWin 只依赖本文件接口，不直接操作 W25Q128 或 OCTOSPI；
 *   2. 字库读取后端（QSPI 回调 / XIP 内存映射）由 FONT_STORE_BACKEND_SELECT 切换；
 *   3. 底层 Flash 读写（W25Q128 驱动）与后端解耦，两种后端共用；
 *   4. 后续扩展 XIP 只需实现 FontStore_XIP.c，无需改动 emWin 接入代码。
 *
 * 调用链：
 *   回调后端：emWin GUI_XBF -> FontStore_Read() -> FontStore_QSPI.c -> W25Q128 驱动
 *   XIP 后端：emWin GUI_XBF -> FontStore_Read() -> FontStore_XIP.c -> 内存映射指针
 */

/* 字库读取：从字库存储区偏移 off 读取 len 字节到 pBuffer。成功返回 0。 */
int FontStore_Read(uint32_t off, void *pBuffer, uint32_t len);

/* 字库写入：向字库存储区偏移 off 写入 len 字节（内部处理擦除）。成功返回 0。 */
int FontStore_Write(uint32_t off, const void *pData, uint32_t len);

/* 初始化：初始化所选后端（QSPI 后端会初始化 OCTOSPI 与 W25Q128）。成功返回 0。 */
int FontStore_Init(void);

/* 获取字库的基地址：
 *   QSPI 后端返回 FONT_STORE_FLASH_FONT_ADDR（W25Q128 内偏移）
 *   XIP  后端返回 0x90000000 + FONT_STORE_FLASH_FONT_ADDR（可直接当指针用） */
uint32_t FontStore_GetBaseAddr(void);

/* 判断当前是否为 XIP 后端 */
int FontStore_IsXIP(void);

/* emWin XBF GetData 回调适配：可直接传给 GUI_XBF_CreateFont()。
 * 回调参数 pVoid 传入字库基地址（uint32_t 指针）。 */
int FontStore_XBF_GetData(uint32_t off, uint16_t numBytes, void *pVoid, void *pBuffer);

/*===============================================================
 *  程序自写入字库（这一版使用）
 *===============================================================*/

/* 内部 Flash 中的字库镜像描述：由链接脚本/常量数组提供 */
typedef struct
{
    const uint8_t *pData;   /* 字库二进制数据指针（位于内部 Flash） */
    uint32_t       size;    /* 字库大小（字节） */
} FontStore_Image;

/* 上电自检：若 W25Q128 中字库与内部镜像不一致则重写。
 * pImage 为内部 Flash 中的字库镜像。返回 0 表示字库可用。 */
int FontStore_EnsureFont(const FontStore_Image *pImage);

/* 仅校验 W25Q128 中已有字库的标记（magic + size），不写入、不回读整个镜像。
 * 用于"内部不嵌镜像"模式：字库已预先写入外部 Flash，上电快速确认即可用。
 * expectedSize 为期望的字库字节数。返回 0 表示字库已就绪。 */
int FontStore_CheckFont(uint32_t expectedSize);

/* 读取 W25Q128 的 JEDEC ID，用于验证硬件通信。返回 24 位 ID，失败返回 0。 */
uint32_t FontStore_ReadID(void);

#endif /* FONTSTORE_H */
