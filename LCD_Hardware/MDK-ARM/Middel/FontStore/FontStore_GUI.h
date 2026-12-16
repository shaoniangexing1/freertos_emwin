#ifndef FONTSTORE_GUI_H
#define FONTSTORE_GUI_H

#include <stdint.h>

/*
 * 字库中间层与 emWin 的接入（XBF 字体）
 *
 * 页面代码通过本文件使用中文 XBF 字体，不直接依赖字库后端：
 *   FontStore_GUI_Init()  -> 初始化字库存储 + 创建 XBF 字体
 *   FontStore_GUI_GetFont()-> 返回 GUI_FONT*，传给 GUI_SetFont / TEXT_SetFont
 */

/* 初始化字库存储并创建 XBF 字体。成功返回 0。 */
int FontStore_GUI_Init(void);

/* 获取 XBF 字体指针（初始化成功后有效）。 */
void *FontStore_GUI_GetFont(void);

/* 示例：用示例字库镜像执行首次写入（这一版使用）。成功返回 0。 */
int FontStore_GUI_InstallDemoFont(void);

/*---------------------- 诊断信息（供界面显示） ----------------------*/
/* 失败阶段码：0=成功，其他值见下 */
#define FONT_STORE_GUI_STEP_OK           0
#define FONT_STORE_GUI_STEP_INIT         1  /* OCTOSPI / W25Q128 初始化失败 */
#define FONT_STORE_GUI_STEP_ENSURE       2  /* 字库写入或回读校验失败 */
#define FONT_STORE_GUI_STEP_CREATE_EXT   3  /* 外部字库 XBF 字体创建失败 */
#define FONT_STORE_GUI_STEP_CREATE_INT   4  /* 内部回退 XBF 字体创建也失败 */

/* 字库来源 */
#define FONT_STORE_GUI_SRC_NONE          0
#define FONT_STORE_GUI_SRC_EXTERNAL      1  /* W25Q128（外部 Flash） */
#define FONT_STORE_GUI_SRC_INTERNAL      2  /* 片内 Flash 镜像回退 */

int FontStore_GUI_GetStep(void);
int FontStore_GUI_GetSource(void);
uint32_t FontStore_GUI_GetFlashID(void);

#endif /* FONTSTORE_GUI_H */
