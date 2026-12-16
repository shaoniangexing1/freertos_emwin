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

#endif /* FONTSTORE_GUI_H */
