#ifndef FONTSTORE_CONFIG_H
#define FONTSTORE_CONFIG_H

/*
 * 字库存储统一配置入口。
 *
 * 与 Display_Config.h / AppDisplay_Config.h 的分层思路一致：
 *   - Display_Config.h     : 物理屏幕（ST7789 / ST7785）
 *   - AppDisplay_Config.h  : 应用显示框架（emWin / LVGL）
 *   - FontStore_Config.h   : 字库后端（QSPI 回调 / XIP 内存映射）
 *
 * 切换字库访问方式只改 FONT_STORE_BACKEND_SELECT，业务层与 emWin 调用
 * 均通过 FontStore.h 的统一接口，不感知后端实现。
 *
 * 注意：后端切换只影响"emWin 如何读取字模数据"。字库数据的烧录/写入
 *       流程（W25Q128 驱动）与后端无关，始终可用。
 */

/* 后端类型定义 */
#define FONT_STORE_BACKEND_QSPI_CB  0U  /* QSPI 回调：GUI_XBF 通过 GetData 回调读 W25Q128 */
#define FONT_STORE_BACKEND_XIP      1U  /* XIP 内存映射：Flash 映射到 0x90000000，emWin 按地址取字 */

#ifndef FONT_STORE_BACKEND_SELECT
#define FONT_STORE_BACKEND_SELECT FONT_STORE_BACKEND_QSPI_CB
#endif

#if (FONT_STORE_BACKEND_SELECT != FONT_STORE_BACKEND_QSPI_CB) && \
    (FONT_STORE_BACKEND_SELECT != FONT_STORE_BACKEND_XIP)
#error "FONT_STORE_BACKEND_SELECT is invalid"
#endif

/*===============================================================
 *  W25Q128 硬件与字库布局配置
 *===============================================================*/

/* 字库在 W25Q128 内的起始地址（字节），XBF 文件从该地址开始写入 */
#define FONT_STORE_FLASH_FONT_ADDR   0x00000000UL

/* 字库保留区大小：GB2312 16x16 XBF 约 300KB，预留 1MB */
#define FONT_STORE_FLASH_FONT_SIZE   (1024UL * 1024UL)

/* 字库标记扇区：放在字库区之后的独立 4KB 扇区，避免破坏 XBF 数据的直接映射。
 * 标记内容：magic(4) + imageSize(4)，用于"仅首次写入"判断。 */
#define FONT_STORE_MAGIC_ADDR        (FONT_STORE_FLASH_FONT_ADDR + FONT_STORE_FLASH_FONT_SIZE)
#define FONT_STORE_MAGIC_VALUE       0x58424647UL  /* 'XBFG' */

/* OCTOSPI 时钟源 HCLK = 250MHz，以下为分频后的 SCK：
 *   4 -> 62.5MHz  默认，稳妥（低于 W25Q128 104MHz 上限）
 *   8 -> 31.25MHz 杜邦线/信号差时改用此值
 *   3 -> 83.3MHz  排线短、信号好时可尝试 */
#define FONT_STORE_XSPI_PRESCALER    4U

/* 字库类型：使用 emWin 标准比例位图 XBF（FontCvt 生成时选 Standard） */
#define FONT_STORE_XBF_TYPE_STANDARD 1U

/* 是否由程序上电自检并写入字库（这一版使用） */
#define FONT_STORE_AUTO_WRITE        1U

#endif /* FONTSTORE_CONFIG_H */
