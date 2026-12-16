#ifndef FONTDATA_XBF_H
#define FONTDATA_XBF_H

#include <stdint.h>

/* XBF GB2312 16x16 字库镜像（位于内部 Flash，首次上电写入 W25Q128） */
extern const uint8_t g_fontXbfImage[];
extern const uint32_t g_fontXbfImageSize;

#endif /* FONTDATA_XBF_H */
