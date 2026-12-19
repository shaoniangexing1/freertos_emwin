/*
 * BSP 层：ES8388 底层驱动（寄存器 / GPIO / 外设配置）
 *
 * - 硬件 I2C2（PB10=SCL, PB3=SDA, AF4）：寄存器配置口。2026-12-18 由 GPIO
 *   软件模拟改为硬件 I2C —— 软件位翻转会被 SysTick/UART 中断打断，导致
 *   随机 NACK 与回读数据位错乱（实测单笔普遍需 1~3 次重试仍有失败）。
 *   硬件 I2C 波形由外设产生，建立/保持时间由 TIMINGR 保证，不受 CPU 影响。
 * - SAI1A（PC0=MCLK, PC6=SCK, PE4=LRCK, PC1=SD_A）：I2S 飞利浦标准，
 *   主发送器，MCLK 输出 = 256 × fs，配置取自官方 H562 音乐播放器例程。
 *
 * 本文件不含业务逻辑：寄存器序列在 Inf 层，音符/曲目在 App 层。
 */
#include "BSP_ES8388.h"

/* ES8388 的 7 位 I2C 地址由 CE/ADDR 引脚决定：CE=0 -> 0x10，CE=1 -> 0x11。
 * 默认按 0x10；上电后由 BSP_ES8388_I2C_Probe() 探测实际地址，
 * 命中后改写本变量，后续所有读写自动用正确地址。 */
static uint8_t g_es8388_addr = ES8388_I2C_ADDR;

/*===============================================================
 *  硬件 I2C2（ES8388 寄存器配置口）
 *
 *  TIMINGR 计算见 BSP_ES8388.h：PCLK1=250MHz，标准模式 100kHz。
 *  全部 Mem_Write/Mem_Read 由 HAL 完成 START/地址/寄存器/数据/STOP，
 *  不再有软件位翻转的时序敏感临界区，因此不需要 Lock/Unlock 钩子。
 *===============================================================*/
static I2C_HandleTypeDef g_es_i2c;

void BSP_ES8388_I2C_Init(void)
{
    GPIO_InitTypeDef gpio = {0};
    HAL_StatusTypeDef st;

    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_I2C2_CLK_ENABLE();

    /* PB10=SCL, PB3=SDA：AF4 开漏 + 上拉，与 ES8388 I2C 电平匹配 */
    gpio.Mode      = GPIO_MODE_AF_OD;
    gpio.Pull      = GPIO_PULLUP;
    gpio.Speed     = GPIO_SPEED_FREQ_HIGH;
    gpio.Alternate = ES_I2C_GPIO_AF;
    gpio.Pin       = ES_I2C_SCL_GPIO_PIN;
    HAL_GPIO_Init(ES_I2C_SCL_GPIO_PORT, &gpio);
    gpio.Pin       = ES_I2C_SDA_GPIO_PIN;
    HAL_GPIO_Init(ES_I2C_SDA_GPIO_PORT, &gpio);

    g_es_i2c.Instance                   = I2C2;
    g_es_i2c.Init.Timing                = ES_I2C_TIMING;
    g_es_i2c.Init.OwnAddress1           = 0U;
    g_es_i2c.Init.AddressingMode        = I2C_ADDRESSINGMODE_7BIT;
    g_es_i2c.Init.DualAddressMode       = I2C_DUALADDRESS_DISABLE;
    g_es_i2c.Init.OwnAddress2           = 0U;
    g_es_i2c.Init.OwnAddress2Masks      = I2C_OA2_NOMASK;
    g_es_i2c.Init.GeneralCallMode       = I2C_GENERALCALL_DISABLE;
    g_es_i2c.Init.NoStretchMode         = I2C_NOSTRETCH_DISABLE;

    st = HAL_I2C_Init(&g_es_i2c);
    ES_DBG("[ES][I2C] HW I2C2 init: TIMING=0x%08lX ret=%d, I2C2CLK=%lu Hz, State=%lu",
           (unsigned long)ES_I2C_TIMING, (int)st,
           (unsigned long)HAL_RCCEx_GetPeriphCLKFreq(RCC_PERIPHCLK_I2C2),
           (unsigned long)HAL_I2C_GetState(&g_es_i2c));
}

/* 探测 ES8388 I2C 地址：用 HAL_I2C_IsDeviceReady 逐候选地址发探测帧。
 * 命中后改写 g_es8388_addr 供后续所有读写使用。
 * 返回 0: 探测成功; 1: 所有候选均无 ACK（引脚/焊接/供电问题）。 */
uint8_t BSP_ES8388_I2C_Probe(void)
{
    static const uint8_t candidates[2] = { 0x10U, 0x11U };
    uint8_t i;

    for (i = 0U; i < 2U; i++)
    {
        /* HAL 需要 8 位地址（7 位左移 1） */
        uint8_t addr8 = (uint8_t)(candidates[i] << 1);
        if (HAL_I2C_IsDeviceReady(&g_es_i2c, addr8, 2U, ES_I2C_TIMEOUT_MS) == HAL_OK)
        {
            g_es8388_addr = candidates[i];
            ES_DBG("[ES][I2C] PROBE OK addr=0x%02X (7bit)", candidates[i]);
            return 0U;
        }
        ES_DBG("[ES][I2C] PROBE addr=0x%02X no ACK", candidates[i]);
    }

    ES_DBG("[ES][I2C] PROBE FAIL: no ES8388 on 0x10/0x11 (check PB10/PB3, power, CE)");
    return 1U;
}

/* HAL_I2C_GetError() 返回的错误码转字符串，方便定位 NACK / 总线错误 / 超时。
 * 2026-12-18：Mem_Write 失败时 halRet 恒为 1(HAL_ERROR)，只看它无法区分原因，
 * 必须打印 ErrorCode 位（AF=0x04 无应答 / BERR=0x01 / ARLO=0x02 / TIMEOUT=0x20）。 */
static const char *ES_I2C_ErrStr(uint32_t err)
{
    if (err & HAL_I2C_ERROR_AF)        return "AF/NACK";
    if (err & HAL_I2C_ERROR_BERR)      return "BERR";
    if (err & HAL_I2C_ERROR_ARLO)      return "ARLO";
    if (err & HAL_I2C_ERROR_OVR)       return "OVR";
    if (err & HAL_I2C_ERROR_TIMEOUT)   return "TIMEOUT";
    return "NONE?";
}

/* 总线恢复：一次 NACK 后 HAL 的 hi2c->State / ErrorCode 可能卡死，后续所有事务
 * 会连锁失败（实测首笔失败后 26 笔全挂）。DeInit+Init 复位外设状态机，
 * 并重新施加正确的 TIMINGR；不碰 GPIO 配置（复用模式保持 AF4 开漏）。 */
static void ES_I2C_Recover(void)
{
    (void)HAL_I2C_DeInit(&g_es_i2c);
    (void)HAL_I2C_Init(&g_es_i2c);
}

/* 单笔寄存器写，返回 0: 成功; 非 0: 失败（带保险重试）。 */
uint8_t BSP_ES8388_WriteReg(uint8_t reg, uint8_t val)
{
    HAL_StatusTypeDef st = HAL_ERROR;
    uint8_t try;
    uint8_t addr8 = (uint8_t)(g_es8388_addr << 1);

    for (try = 0U; try <= ES_I2C_RETRY; try++)
    {
        st = HAL_I2C_Mem_Write(&g_es_i2c, addr8, reg, I2C_MEMADD_SIZE_8BIT,
                               &val, 1U, ES_I2C_TIMEOUT_MS);
        if (st == HAL_OK)
        {
            break;
        }
    }

    if (st != HAL_OK)
    {
        uint32_t err = HAL_I2C_GetError(&g_es_i2c);
        ES_DBG("[ES][I2C] WriteReg FAIL reg=0x%02X val=0x%02X addr=0x%02X halRet=%d err=0x%lX(%s) state=%lu (retried %u)",
               reg, val, g_es8388_addr, (int)st,
               (unsigned long)err, ES_I2C_ErrStr(err),
               (unsigned long)HAL_I2C_GetState(&g_es_i2c), ES_I2C_RETRY);
        ES_I2C_Recover();   /* 复位状态机，避免后续事务连锁失败 */
        return (uint8_t)((int)st + 1);   /* 非 0 即失败 */
    }
#if ES8388_DEBUG
    if (try > 0U)
    {
        ES_DBG("[ES][I2C] WriteReg reg=0x%02X OK after %u retry", reg, try);
    }
#endif
    return 0U;
}

/* 单笔寄存器读，返回读到的字节；失败返回 0 并打印。 */
uint8_t BSP_ES8388_ReadReg(uint8_t reg)
{
    uint8_t data = 0U;
    HAL_StatusTypeDef st = HAL_ERROR;
    uint8_t try;
    uint8_t addr8 = (uint8_t)(g_es8388_addr << 1);

    for (try = 0U; try <= ES_I2C_RETRY; try++)
    {
        st = HAL_I2C_Mem_Read(&g_es_i2c, addr8, reg, I2C_MEMADD_SIZE_8BIT,
                              &data, 1U, ES_I2C_TIMEOUT_MS);
        if (st == HAL_OK)
        {
            break;
        }
    }

    if (st != HAL_OK)
    {
        uint32_t err = HAL_I2C_GetError(&g_es_i2c);
        ES_DBG("[ES][I2C] ReadReg FAIL reg=0x%02X halRet=%d err=0x%lX(%s) (retried %u)",
               reg, (int)st, (unsigned long)err, ES_I2C_ErrStr(err), ES_I2C_RETRY);
        ES_I2C_Recover();
        return 0U;
    }
    return data;
}

uint8_t BSP_ES8388_GetAddr(void)
{
    return g_es8388_addr;
}

/*===============================================================
 *  SAI1A（I2S 主发送）
 *===============================================================*/
static SAI_HandleTypeDef g_es_sai;

/*---- SAI TX DMA 双缓冲（GPDMA1_Channel0 循环链表，根治 FIFO underrun）----
 * 官方实验37 方案：两个 linear node 指向 buf0/buf1，设 circular mode，
 * DMA 自主交替把两块 PCM 送往 SAI->DR；每块传完触发 TC 中断，回调只把
 * "刚播完的 buffer 索引"交给上层（上层在任务里填下一块，不做 ISR 重活）。 */
static DMA_HandleTypeDef   g_es_sai_dma;
static DMA_NodeTypeDef     s_dmaNode[2];
static DMA_QListTypeDef    s_dmaQList;
static ES_SAI_DMA_Callback s_dmaCallback = NULL;
static uint8_t             s_dmaStarted = 0U;
/* 判定用计数：中断里只累加，由任务侧打印，避免 ISR 里 printf */
static volatile uint32_t   s_dmaIrqCount = 0U;
static volatile uint32_t   s_dmaCbCount  = 0U;

/* DMA 传输完成回调：判断当前 CLBAR/CLLR 指向的链表节点，反推刚播完的是哪块。
 * 官方算法：node 索引 i 对应的节点完成 → 回调参数传 (i-1)，循环回绕。
 * 运行在中断上下文，只调用上层 cb（上层用 xTaskNotifyFromISR），无 printf/sinf。 */
static void ES_SAI_DMA_TxCpltCb(DMA_HandleTypeDef *const hdma)
{
    uint32_t nodeAddr;
    uint8_t doneNode = 0U;
    uint8_t i;

    nodeAddr = (hdma->Instance->CLBAR & DMA_CLBAR_LBA) |
               (hdma->Instance->CLLR & DMA_CLLR_LA);
    for (i = 0U; i < 2U; i++)
    {
        if (nodeAddr == (uint32_t)&s_dmaNode[i])
        {
            /* CLBAR 指向"当前正在/将要执行"的节点，刚完成的是前一个 */
            doneNode = (i != 0U) ? (uint8_t)(i - 1U) : 1U;
            break;
        }
    }

    s_dmaCbCount++;
    if (s_dmaCallback != NULL)
    {
        s_dmaCallback(doneNode);
    }
}

/* SAI1 时钟源：PLL1Q（125MHz）。HAL 依据 AudioFrequency 自动算 MCKDIV。
 * 48kHz 时 MCKDIV=10，实际 fs≈48.8kHz（音高偏差约 1.7%，可接受）。 */
static uint8_t ES_SAI_ClockConfig(void)
{
    RCC_PeriphCLKInitTypeDef periph = {0};
    HAL_StatusTypeDef st;

    periph.PeriphClockSelection = RCC_PERIPHCLK_SAI1;
    periph.Sai1ClockSelection   = RCC_SAI1CLKSOURCE_PLL1Q;
    st = HAL_RCCEx_PeriphCLKConfig(&periph);
    ES_DBG("[ES][SAI] ClockCfg(PLL1Q=125MHz) ret=%d", (int)st);
    ES_DBG("[ES][SAI] SAI1CLK freq=%lu Hz", (unsigned long)HAL_RCCEx_GetPeriphCLKFreq(RCC_PERIPHCLK_SAI1));
    return (st == HAL_OK) ? 0U : 1U;
}

uint8_t BSP_ES8388_SAI_Init(void)
{
    GPIO_InitTypeDef gpio = {0};
    HAL_StatusTypeDef st;

    if (ES_SAI_ClockConfig() != 0U)
    {
        ES_DBG("[ES][SAI] Init ABORT: clock config failed");
        return 1U;
    }

    __HAL_RCC_SAI1_CLK_ENABLE();
    __HAL_RCC_GPDMA1_CLK_ENABLE();   /* SAI TX DMA 双缓冲用 GPDMA1_Channel0 */
    __HAL_RCC_GPIOC_CLK_ENABLE();
    __HAL_RCC_GPIOE_CLK_ENABLE();

    gpio.Mode     = GPIO_MODE_AF_PP;
    gpio.Pull     = GPIO_NOPULL;
    gpio.Speed    = GPIO_SPEED_FREQ_HIGH;
    gpio.Alternate = ES_SAI_GPIO_AF;

    gpio.Pin = ES_SAI_MCLK_GPIO_PIN;
    HAL_GPIO_Init(ES_SAI_MCLK_GPIO_PORT, &gpio);
    gpio.Pin = ES_SAI_SCK_GPIO_PIN;
    HAL_GPIO_Init(ES_SAI_SCK_GPIO_PORT, &gpio);
    gpio.Pin = ES_SAI_FS_GPIO_PIN;
    HAL_GPIO_Init(ES_SAI_FS_GPIO_PORT, &gpio);
    gpio.Pin = ES_SAI_SD_GPIO_PIN;
    HAL_GPIO_Init(ES_SAI_SD_GPIO_PORT, &gpio);

    g_es_sai.Instance = SAI1_Block_A;
    g_es_sai.Init.AudioMode      = SAI_MODEMASTER_TX;       /* 主发送 */
    g_es_sai.Init.Synchro        = SAI_ASYNCHRONOUS;
    g_es_sai.Init.OutputDrive    = SAI_OUTPUTDRIVE_ENABLE;
    g_es_sai.Init.NoDivider      = SAI_MASTERDIVIDER_ENABLE;/* NODIV=0，输出 MCLK */
    g_es_sai.Init.FIFOThreshold  = SAI_FIFOTHRESHOLD_1QF;
    g_es_sai.Init.MonoStereoMode = SAI_STEREOMODE;
    g_es_sai.Init.Protocol       = SAI_FREE_PROTOCOL;       /* 配置为 I2S 飞利浦 */
    g_es_sai.Init.DataSize       = SAI_DATASIZE_16;
    g_es_sai.Init.FirstBit       = SAI_FIRSTBIT_MSB;
    g_es_sai.Init.ClockStrobing  = SAI_CLOCKSTROBING_RISINGEDGE;
    g_es_sai.Init.AudioFrequency = ES_SAI_SAMPLE_RATE;      /* HAL 自动算 MCKDIV */

    g_es_sai.FrameInit.FrameLength       = 64;
    g_es_sai.FrameInit.ActiveFrameLength = 32;
    g_es_sai.FrameInit.FSDefinition      = SAI_FS_CHANNEL_IDENTIFICATION;
    g_es_sai.FrameInit.FSPolarity        = SAI_FS_ACTIVE_LOW;
    g_es_sai.FrameInit.FSOffset          = SAI_FS_BEFOREFIRSTBIT;

    g_es_sai.SlotInit.FirstBitOffset = 0U;
    g_es_sai.SlotInit.SlotSize       = SAI_SLOTSIZE_32B;
    g_es_sai.SlotInit.SlotNumber     = 2U;
    g_es_sai.SlotInit.SlotActive     = SAI_SLOTACTIVE_0 | SAI_SLOTACTIVE_1;

    (void)HAL_SAI_DeInit(&g_es_sai);
    st = HAL_SAI_Init(&g_es_sai);
    ES_DBG("[ES][SAI] HAL_SAI_Init ret=%d, AudioFreq=%lu, MCKDIV(reg)=%lu",
           (int)st, (unsigned long)ES_SAI_SAMPLE_RATE,
           (unsigned long)((g_es_sai.Instance->CR1 & SAI_xCR1_MCKDIV_Msk) >> SAI_xCR1_MCKDIV_Pos));
    if (st != HAL_OK)
    {
        ES_DBG("[ES][SAI] Init FAIL: HAL_SAI_Init error");
        return 2U;
    }
    __HAL_SAI_ENABLE(&g_es_sai);
    ES_DBG("[ES][SAI] Init OK: SAI1A master-TX 16bit I2S, MCLK=256*fs");
    return 0U;
}

/* 阻塞发送一帧 PCM（16bit 立体声交错数据，len 单位：16bit 字数） */
uint8_t BSP_ES8388_SAI_Transmit(uint16_t *pData, uint32_t len, uint32_t timeout)
{
    HAL_StatusTypeDef st;
    static uint32_t s_txCount = 0U;
    static uint32_t s_txFail  = 0U;

    st = HAL_SAI_Transmit(&g_es_sai, (uint8_t *)pData, len, timeout);
    s_txCount++;
    if (st != HAL_OK)
    {
        s_txFail++;
        ES_DBG("[ES][SAI] TX FAIL #%lu: ret=%d len=%lu state=%lu (txOK=%lu/txFail=%lu)",
               (unsigned long)s_txCount, (int)st, (unsigned long)len,
               (unsigned long)HAL_SAI_GetState(&g_es_sai),
               (unsigned long)(s_txCount - s_txFail), (unsigned long)s_txFail);
        return 1U;
    }
#if ES8388_DEBUG
    /* 每次播放结束（一整首约上百次 TX）打一次汇总，避免刷屏 */
    if ((s_txCount % 50U) == 0U)
    {
        ES_PLAY_DBG("[ES][SAI] TX progress: %lu blocks OK, %lu fail",
                    (unsigned long)(s_txCount - s_txFail), (unsigned long)s_txFail);
    }
#endif
    return 0U;
}

/* SAI 硬件状态快照：直接读寄存器，判定"数据是否真的送出、时钟是否匹配"。
 * 关键标志：
 *   SAIEN   = CR1 bit0，SAI 是否仍使能（若被关则 MCLK 停 → ES8388 无声）；
 *   MCKDIV  = CR1[20:15]，主时钟分频（10 → MCLK=12.5MHz，fs≈48.8kHz）；
 *   OVRUDR  = SR bit0 (0x01)，FIFO 上溢/下溢 —— 供数跟不上 SAI 取数；
 *   MUTEDET = SR bit1 (0x02)，SAI 检测到连续静音数据；
 *   WCKCFG  = SR bit2 (0x04)，字钟配置错误（帧长/有效位不符）；
 *   FREQ    = SR bit3 (0x08)，帧频率错误（CMSIS 注释为 FIFO request，
 *             实为帧同步频率与配置不符；目标 48k、实际 48.8k 会置位）；
 *   AFSDET  = SR bit5，帧同步过早；LFSDET = SR bit6，帧同步过晚；
 *   FLVL    = SR[18:16]，FIFO 电平。
 * 位号依据 stm32h562xx.h：SAI_xSR_{OVRUDR,MUTEDET,WCKCFG,FREQ,AFSDET,LFSDET,FLVL}_Pos。
 * 日志数值用 HAL 的 SAI_FLAG_* 宏计算（正确），此注释仅更正原错误位号说明。
 * 这些是排查"寄存器全对但没声音"的决定性硬件证据。 */
void BSP_ES8388_SAI_DumpStatus(const char *tag)
{
    uint32_t cr1 = g_es_sai.Instance->CR1;
    uint32_t sr  = g_es_sai.Instance->SR;

    ES_DBG("[ES][SAIDBG][%s] CR1=0x%08lX SAIEN=%lu MCKDIV=%lu DS=%lu",
           tag, (unsigned long)cr1,
           (unsigned long)((cr1 & SAI_xCR1_SAIEN) ? 1UL : 0UL),
           (unsigned long)((cr1 & SAI_xCR1_MCKDIV_Msk) >> SAI_xCR1_MCKDIV_Pos),
           (unsigned long)((cr1 & SAI_xCR1_DS_Msk) >> SAI_xCR1_DS_Pos));
    ES_DBG("[ES][SAIDBG][%s] SR=0x%08lX MUTEDET=%lu OVRUDR=%lu FREQ=%lu WCKCFG=%lu AFSDET=%lu LFSDET=%lu FLVL=%lu",
           tag, (unsigned long)sr,
           (unsigned long)((sr & SAI_FLAG_MUTEDET) ? 1UL : 0UL),
           (unsigned long)((sr & SAI_FLAG_OVRUDR) ? 1UL : 0UL),
           (unsigned long)((sr & SAI_FLAG_FREQ) ? 1UL : 0UL),
           (unsigned long)((sr & SAI_FLAG_WCKCFG) ? 1UL : 0UL),
           (unsigned long)((sr & SAI_FLAG_AFSDET) ? 1UL : 0UL),
           (unsigned long)((sr & SAI_FLAG_LFSDET) ? 1UL : 0UL),
           (unsigned long)((sr & SAI_xSR_FLVL_Msk) >> SAI_xSR_FLVL_Pos));
}

/* 清 SAI 错误标志。OVRUDR/FREQ 是 sticky 位（硬件置 1 后一直保持到软件清），
 * 若不清除，PLAY-END 看到的=1 可能是初始化/上一次播放的历史残留，
 * 无法判定"本次播放是否发生 underrun"。在播放开始前清一次，
 * 则 PLAY-END 的 OVRUDR 就如实反映这一轮送数。 */
void BSP_ES8388_SAI_ClearFlags(void)
{
    g_es_sai.Instance->CLRFR = 0xFFFFFFFFU;   /* 写 1 清除所有 sticky 标志 */
}

/*---- 启动 SAI TX DMA 双缓冲循环链表 ----
 * buf0/buf1：两块 16bit 立体声交错 PCM（各 framesPerBuf 帧 × 2 声道）。
 * cb：传输完成回调（中断上下文，用户只能用 FromISR API）。
 * 返回 0=成功；非 0=失败。 */
uint8_t BSP_ES8388_SAI_DMA_Start(uint16_t *buf0, uint16_t *buf1,
                                  uint32_t framesPerBuf, ES_SAI_DMA_Callback cb)
{
    DMA_NodeConfTypeDef node = {0};
    HAL_StatusTypeDef st;
    uint32_t dataBytes = framesPerBuf * 2U * 2U;  /* 帧数 × 声道(2) × 16bit(2B) */

    if ((buf0 == NULL) || (buf1 == NULL) || (framesPerBuf == 0U))
    {
        return 1U;
    }
    s_dmaCallback = cb;
    s_dmaIrqCount  = 0U;
    s_dmaCbCount   = 0U;

    /* 复位链表后构建两个 linear node（16bit halfword，M2P，源递增/目的固定） */
    (void)HAL_DMAEx_List_ResetQ(&s_dmaQList);

    node.NodeType                       = DMA_GPDMA_LINEAR_NODE;
    node.Init.Request                   = GPDMA1_REQUEST_SAI1_A;
    node.Init.BlkHWRequest              = DMA_BREQ_SINGLE_BURST;
    node.Init.Direction                 = DMA_MEMORY_TO_PERIPH;
    node.Init.SrcInc                    = DMA_SINC_INCREMENTED;
    node.Init.DestInc                   = DMA_DINC_FIXED;
    node.Init.SrcDataWidth              = DMA_SRC_DATAWIDTH_HALFWORD;
    node.Init.DestDataWidth             = DMA_DEST_DATAWIDTH_HALFWORD;
    node.Init.SrcBurstLength            = 1U;
    node.Init.DestBurstLength           = 1U;
    node.Init.TransferAllocatedPort     = DMA_SRC_ALLOCATED_PORT0 | DMA_DEST_ALLOCATED_PORT1;
    node.Init.TransferEventMode         = DMA_TCEM_EACH_LL_ITEM_TRANSFER;
    node.Init.Mode                      = DMA_NORMAL;
    node.DataHandlingConfig.DataExchange   = DMA_EXCHANGE_NONE;
    node.DataHandlingConfig.DataAlignment  = DMA_DATA_RIGHTALIGN_ZEROPADDED;
    node.TriggerConfig.TriggerPolarity  = DMA_TRIG_POLARITY_MASKED;
    node.DstAddress                     = (uint32_t)&SAI1_Block_A->DR;
    node.DataSize                       = dataBytes;

    node.SrcAddress = (uint32_t)buf0;
    st = HAL_DMAEx_List_BuildNode(&node, &s_dmaNode[0]);
    if (st == HAL_OK) { st = HAL_DMAEx_List_InsertNode_Tail(&s_dmaQList, &s_dmaNode[0]); }
    node.SrcAddress = (uint32_t)buf1;
    if (st == HAL_OK) { st = HAL_DMAEx_List_BuildNode(&node, &s_dmaNode[1]); }
    if (st == HAL_OK) { st = HAL_DMAEx_List_InsertNode_Tail(&s_dmaQList, &s_dmaNode[1]); }
    if (st != HAL_OK)
    {
        ES_DBG("[ES][DMADBG] build node FAIL st=%d", (int)st);
        return 2U;
    }

    st = HAL_DMAEx_List_SetCircularMode(&s_dmaQList);
    if (st != HAL_OK)
    {
        ES_DBG("[ES][DMADBG] SetCircularMode FAIL st=%d", (int)st);
        return 2U;
    }

    g_es_sai_dma.Instance                              = ES_SAI_DMA_CH;
    g_es_sai_dma.InitLinkedList.Priority               = DMA_HIGH_PRIORITY;
    g_es_sai_dma.InitLinkedList.LinkStepMode           = DMA_LSM_FULL_EXECUTION;
    g_es_sai_dma.InitLinkedList.LinkAllocatedPort      = DMA_LINK_ALLOCATED_PORT1;
    g_es_sai_dma.InitLinkedList.TransferEventMode      = DMA_TCEM_EACH_LL_ITEM_TRANSFER;
    g_es_sai_dma.InitLinkedList.LinkedListMode         = DMA_LINKEDLIST_CIRCULAR;
    (void)HAL_DMAEx_List_DeInit(&g_es_sai_dma);
    st = HAL_DMAEx_List_Init(&g_es_sai_dma);
    if (st != HAL_OK)
    {
        ES_DBG("[ES][DMADBG] List_Init FAIL st=%d", (int)st);
        return 3U;
    }
    st = HAL_DMAEx_List_LinkQ(&g_es_sai_dma, &s_dmaQList);
    if (st != HAL_OK) { ES_DBG("[ES][DMADBG] LinkQ FAIL st=%d", (int)st); return 3U; }
    st = HAL_DMA_ConfigChannelAttributes(&g_es_sai_dma, DMA_CHANNEL_NPRIV);
    if (st != HAL_OK) { ES_DBG("[ES][DMADBG] ConfigChannelAttributes FAIL st=%d", (int)st); return 3U; }
    st = HAL_DMA_RegisterCallback(&g_es_sai_dma, HAL_DMA_XFER_CPLT_CB_ID, ES_SAI_DMA_TxCpltCb);
    if (st != HAL_OK) { ES_DBG("[ES][DMADBG] RegisterCallback FAIL st=%d", (int)st); return 3U; }

    /* 把 DMA 句柄挂到 SAI 的 hdmatx（HAL 感知），NVIC=5（FreeRTOS 可管理） */
    __HAL_LINKDMA(&g_es_sai, hdmatx, g_es_sai_dma);
    HAL_NVIC_SetPriority(ES_SAI_DMA_IRQn, ES_SAI_DMA_IRQ_PRIORITY, 0U);
    HAL_NVIC_EnableIRQ(ES_SAI_DMA_IRQn);

    /* 先启动 DMA IT，再置 SAI DMAEN（对齐官方 sai1_play_start 顺序） */
    st = HAL_DMAEx_List_Start_IT(&g_es_sai_dma);
    if (st != HAL_OK)
    {
        ES_DBG("[ES][DMADBG] List_Start_IT FAIL st=%d", (int)st);
        return 4U;
    }
    g_es_sai.Instance->CR1 |= SAI_xCR1_DMAEN;
    s_dmaStarted = 1U;

    ES_DBG("[ES][DMADBG] DMA start OK: bufBytes=%lu two circular nodes, IRQ pri=%u",
           (unsigned long)dataBytes, (unsigned)ES_SAI_DMA_IRQ_PRIORITY);
    BSP_ES8388_SAI_DMA_DumpStatus("DMA-START");
    return 0U;
}

void BSP_ES8388_SAI_DMA_Stop(void)
{
    if (s_dmaStarted == 0U)
    {
        return;
    }
    g_es_sai.Instance->CR1 &= ~SAI_xCR1_DMAEN;   /* 先关 SAI DMA 请求 */
    (void)HAL_DMA_Abort_IT(&g_es_sai_dma);        /* 停 DMA（循环链表无专用 Stop） */
    HAL_NVIC_DisableIRQ(ES_SAI_DMA_IRQn);
    s_dmaStarted = 0U;
    s_dmaCallback = NULL;
    ES_DBG("[ES][DMADBG] DMA stop");
}

/* GPDMA1_Channel0 中断入口，由 stm32h5xx_it.c 转调（保持 BSP 归于底层） */
void BSP_ES8388_SAI_DMA_IRQHandler(void)
{
    s_dmaIrqCount++;
    HAL_DMA_IRQHandler(&g_es_sai_dma);
}

/* 打印 DMA 实际硬件状态：判定"DMA 是否真的在送数 / 中断有没有进"。
 * 由任务侧调用（非 ISR），可安全 printf。 */
void BSP_ES8388_SAI_DMA_DumpStatus(const char *tag)
{
    DMA_Channel_TypeDef *ch = ES_SAI_DMA_CH;
    uint32_t cr1 = g_es_sai.Instance->CR1;

    ES_DBG("[ES][DMADBG][%s] SAI CR1=0x%08lX SAIEN=%lu DMAEN=%lu",
           tag, (unsigned long)cr1,
           (unsigned long)((cr1 & SAI_xCR1_SAIEN) ? 1UL : 0UL),
           (unsigned long)((cr1 & SAI_xCR1_DMAEN) ? 1UL : 0UL));
    ES_DBG("[ES][DMADBG][%s] GPDMA CCR=0x%08lX EN=%lu CSR=0x%08lX TCF=%lu IDLEF=%lu",
           tag, (unsigned long)ch->CCR,
           (unsigned long)((ch->CCR & DMA_CCR_EN) ? 1UL : 0UL),
           (unsigned long)ch->CSR,
           (unsigned long)((ch->CSR & DMA_CSR_TCF) ? 1UL : 0UL),
           (unsigned long)((ch->CSR & DMA_CSR_IDLEF) ? 1UL : 0UL));
    ES_DBG("[ES][DMADBG][%s] CBR1=0x%08lX CSAR=0x%08lX CDAR=0x%08lX CLBAR=0x%08lX CLLR=0x%08lX",
           tag, (unsigned long)ch->CBR1, (unsigned long)ch->CSAR,
           (unsigned long)ch->CDAR, (unsigned long)ch->CLBAR,
           (unsigned long)ch->CLLR);
    /* CTR1/CTR2 是节点里"源/目的数据宽度、burst、硬件请求号"生效后回写到通道的值，
     * 用于核对 DMA 是否按 halfword 逐个 16bit 采样写 SAI->DR。 */
    ES_DBG("[ES][DMADBG][%s] CTR1=0x%08lX CTR2=0x%08lX",
           tag, (unsigned long)ch->CTR1, (unsigned long)ch->CTR2);
    ES_DBG("[ES][DMADBG][%s] irqCount=%lu cbCount=%lu started=%u",
           tag, (unsigned long)s_dmaIrqCount, (unsigned long)s_dmaCbCount,
           (unsigned)s_dmaStarted);
}
