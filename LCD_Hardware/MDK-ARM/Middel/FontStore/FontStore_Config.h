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
 *  内部 Flash 字库镜像开关（省空间 vs 自写库能力）
 *  1 = 把完整 XBF 镜像（约 647KB）编译进内部 Flash：
 *      上电可自动把字库写入空白 W25Q128，并在外部失败时片内回退。
 *  0 = 不编译镜像（默认，省约 647KB 内部 Flash）：
 *      字库须已存在于 W25Q128；上电只校验标记，直接用外部字库。
 *
 *  出厂/换 Flash 时临时设 1 烧录一次完成自写库，之后设回 0 重新编译
 *  即可同时拿到"外部字库"和"省内部 Flash"。详见修改说明文档。
 *===============================================================*/
#ifndef FONT_STORE_EMBED_INTERNAL_IMAGE
#define FONT_STORE_EMBED_INTERNAL_IMAGE 0U
#endif

/*===============================================================
 *  W25Q128 硬件与字库布局配置
 *===============================================================*/

/* 字库在 W25Q128 内的起始地址（字节），XBF 文件从该地址开始写入 */
#define FONT_STORE_FLASH_FONT_ADDR   0x00000000UL

/* 字库保留区大小：完整 GB2312 16x16 XBF 约 647KB（索引表 384KB + 字模 263KB），
 * 预留 1MB；由 gen_xbf.py 的 FLASH_FONT_SIZE 断言保证不越界。
 * 索引表按 Unicode 码点连续范围排布，LastChar=U+FFE5 时约 384KB，
 * 扩字符集主要增加的是索引表而非字模。 */
#define FONT_STORE_FLASH_FONT_SIZE   (1024UL * 1024UL)

/* 字库标记扇区：放在字库区之后的独立 4KB 扇区，避免破坏 XBF 数据的直接映射。
 * 标记内容：magic(4) + imageSize(4)，用于"仅首次写入"判断。 */
#define FONT_STORE_MAGIC_ADDR        (FONT_STORE_FLASH_FONT_ADDR + FONT_STORE_FLASH_FONT_SIZE)
#define FONT_STORE_MAGIC_VALUE       0x58424647UL  /* 'XBFG' */

/* OCTOSPI 时钟分频（HCLK=250MHz）：
 *   4  -> SCK 62.5MHz（当前默认，低于 W25Q128 104MHz 上限，PCB 板级走线适用）
 *   8  -> SCK 31.25MHz（信号裕量不足时降速）
 *   16 -> SCK 15.6MHz（飞线/长线排障用）
 * W25Q128 在 PCB 上焊接，走线短、信号完整性好，故用分频 4。
 * 降低速率只影响首次写字库耗时；正常显示每次只读几十字节，无感。 */
#define FONT_STORE_XSPI_PRESCALER    4U

/* 字库类型：使用 emWin 标准比例位图 XBF（FontCvt 生成时选 Standard） */
#define FONT_STORE_XBF_TYPE_STANDARD 1U

/* 是否由程序上电自检并写入字库（这一版使用） */
#define FONT_STORE_AUTO_WRITE        1U

#endif /* FONTSTORE_CONFIG_H */
