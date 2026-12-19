/*
 * 音频接口层实现 —— ES8388 播放模式配置，纯转调 BSP 层。
 *
 * 分层：Inf 层只调用 BSP_ES8388_* 的寄存器读写/发送接口；
 *       ES8388 内部寄存器序列是本层的职责（属于"芯片接口配置"），
 *       不含音符/节拍/曲目等业务逻辑，也不碰 STM32 的 GPIO 寄存器。
 *
 * 寄存器序列取自官方 STM32H562 音乐播放器例程，已验证可正常播放。
 * 喇叭走 LOUT2 -> SPK_IN -> MD8002A，故输出配置同时打开通道1、通道2。
 */
#include "Inf_ES8388.h"
#include "BSP_ES8388.h"
#include "ES8388_Debug.h"

/* 写寄存器简写：返回 0 成功；失败时由 BSP 层已打印 stage，这里计数 */
static uint8_t s_wFail = 0U;
static uint8_t ES_W(uint8_t reg, uint8_t val)
{
    uint8_t r = BSP_ES8388_WriteReg(reg, val);
    if (r != 0U)
    {
        s_wFail++;
    }
    return r;
}

uint8_t ES8388_Init(void)
{
    uint8_t i2cRet;
    uint8_t saiRet;
    uint8_t rd;

    s_wFail = 0U;
    ES_DBG("[ES] ===== ES8388_Init START =====");

    /*---- 1. I2C 引脚初始化 + 地址探测 ----*/
    BSP_ES8388_I2C_Init();
    i2cRet = BSP_ES8388_I2C_Probe();
    if (i2cRet != 0U)
    {
        ES_DBG("[ES] INIT ABORT: I2C no ACK. 检查 PB10(SCL)/PB3(SDA)、ES8388供电与CE引脚");
        return 0x10U;
    }
    ES_DBG("[ES] I2C ready, addr=0x%02X", BSP_ES8388_GetAddr());

    /*---- 2. SAI1A 音频接口初始化 ----*/
    saiRet = BSP_ES8388_SAI_Init();
    if (saiRet != 0U)
    {
        ES_DBG("[ES] INIT ABORT: SAI init failed ret=%u (MCLK 无输出则 ES8388 不出声)", saiRet);
        return 0x20U;
    }

    /*---- 3. ES8388 寄存器配置 ----*/
    ES_DBG("[ES] config registers...");
    /* 软复位 */
    ES_W(0x00, 0x80);
    ES_W(0x00, 0x00);
    HAL_Delay(100);

    /* 通用上电 / 参考电压 */
    ES_W(0x01, 0x58);
    ES_W(0x01, 0x50);
    ES_W(0x02, 0xF3);
    ES_W(0x02, 0xF0);
    ES_W(0x03, 0x09);   /* 麦克风偏置关闭 */
    ES_W(0x00, 0x06);   /* 参考 500K 驱动 */
    ES_W(0x04, 0x00);   /* DAC 电源管理，先不开通道 */
    ES_W(0x08, 0x00);   /* MCLK 不分频 */
    ES_W(0x2B, 0x80);   /* DACLRC 与 ADCLRC 相同 */

    /* ADC 配置（不用录音，保持官方默认） */
    ES_W(0x09, 0x88);
    ES_W(0x0C, 0x4C);
    ES_W(0x0D, 0x02);
    ES_W(0x10, 0x00);
    ES_W(0x11, 0x00);

    /* DAC 配置 */
    ES_W(0x17, 0x18);   /* 16bit 飞利浦 I2S */
    ES_W(0x18, 0x02);   /* MCLK/采样率 = 256 */
    ES_W(0x1A, 0x00);   /* DAC 数字音量 L 0dB */
    ES_W(0x1B, 0x00);   /* DAC 数字音量 R */

    /* 混音器：DAC -> 输出 */
    ES_W(0x27, 0xB8);
    ES_W(0x2A, 0xB8);

    /* REG02=0x0A：官方 es8388_adda_cfg(1,0) 的播放值 —— DAC 上电(bit0/2=0)、
     * ADC 关断(bit1/3=1)。原值 0x00 会把 ADC 一起打开，徒增噪声与功耗。 */
    ES_W(0x02, 0x0A);
    /* REG4=0x3C：PdnDAC L/R=0(DAC上电) + LOUT1/ROUT1/LOUT2/ROUT2 全使能(bit=1)，
     * 喇叭走 LOUT2(bit3)，已打开；此值为官方 User Guide 标准取值。 */
    ES_W(0x04, 0x3C);

    /* REG19(DACCONTROL3)：bit2=1 mute / 0 unmute。
     * 复位默认读到 0x22（bit5/bit1=1），上一轮只清 bit2 得 0x22（bit2 本就是 0），
     * 实际未改变静音状态 —— 日志证实 REG19 回读仍为 0x22。
     * 本轮改为直接写 ESP-IDF 驱动验证过的值 0x00（DAC 全通、消除默认位潜在影响）。 */
    ES_W(0x19, 0x00U);

    /* 启动 ES8388 内部状态机：REG02 先写 0xF0 再回 0x0A。
     * ESP-IDF es8388_start() 中 "start state machine" 的关键两步；
     * 缺失时 DAC 可能停留在复位态而始终不输出模拟信号。 */
    ES_W(0x02, 0xF0);
    ES_W(0x02, 0x0A);

    /* 喇叭音量（0~33，按 ESP-IDF es8388.c:251 注释：
     * 0x00=-30dB / 0x1E(30)=0dB / 0x21(33)=+3dB，每级 1dB）。
     * 历程：30=0dB(反馈偏大) → 20≈-10dB → 15≈-15dB → 5≈-25dB
     *       → 15(滴滴对照出声) → 20 → 30(14:42 可闻度上限判定，出旋律)
     *       → 33(15:20 试 +3dB，结果 15:39 "完全没声音") → 回退 30。
     * 30(0x1E=0dB) 是唯一反复验证能出声的值，超过 30 的 +dB 档
     * 在本板上不可用，不要再往上调；若仍嫌轻查功放增益/喇叭。
     * 想再调：值每减 1 约降 1dB；0 接近静音。 */
    ES8388_SetVolume(30);
    HAL_Delay(100);

    ES_DBG("[ES] config done: writeFail=%u", s_wFail);

    /*---- 4. 回读关键寄存器，验证配置真正写入（I2C 通但写错也能发现）----*/
    rd = BSP_ES8388_ReadReg(0x04);
    ES_DBG("[ES] readback REG04(power)=0x%02X (expect 0x3C)", rd);
    rd = BSP_ES8388_ReadReg(0x02);
    ES_DBG("[ES] readback REG02(power)=0x%02X (expect 0x0A: DAC on / ADC off)", rd);
    rd = BSP_ES8388_ReadReg(0x19);
    ES_DBG("[ES] readback REG19(DAC mute)=0x%02X (bit2 must be 0=unmute)", rd);
    rd = BSP_ES8388_ReadReg(0x30);
    ES_DBG("[ES] readback REG30(LOUT2 vol)=0x%02X (expect 0x1E=30)", rd);
    rd = BSP_ES8388_ReadReg(0x17);
    ES_DBG("[ES] readback REG17(DAC iface)=0x%02X (expect 0x18)", rd);

    if (s_wFail != 0U)
    {
        ES_DBG("[ES] INIT WARN: %u register writes failed -> 无声很可能由此导致", s_wFail);
    }
    ES_DBG("[ES] ===== ES8388_Init END (fail=%u) =====", s_wFail);
    return s_wFail;
}

/* 关键寄存器快照：在播放前/中/后由 App 调用，对比是否有寄存器被意外改写
 * （例如某处又写了 REG02 掉电、REG19 mute、音量归零）。 */
void ES8388_DumpRegs(const char *tag)
{
    ES_DBG("[ES][REGS][%s] REG01=0x%02X REG02=0x%02X REG04=0x%02X REG17=0x%02X REG18=0x%02X",
           tag, BSP_ES8388_ReadReg(0x01), BSP_ES8388_ReadReg(0x02),
           BSP_ES8388_ReadReg(0x04), BSP_ES8388_ReadReg(0x17),
           BSP_ES8388_ReadReg(0x18));
    ES_DBG("[ES][REGS][%s] REG19=0x%02X REG1A=0x%02X REG1B=0x%02X REG27=0x%02X REG2A=0x%02X REG2B=0x%02X",
           tag, BSP_ES8388_ReadReg(0x19), BSP_ES8388_ReadReg(0x1A),
           BSP_ES8388_ReadReg(0x1B), BSP_ES8388_ReadReg(0x27),
           BSP_ES8388_ReadReg(0x2A), BSP_ES8388_ReadReg(0x2B));
    ES_DBG("[ES][REGS][%s] REG2E=0x%02X REG2F=0x%02X REG30=0x%02X REG31=0x%02X",
           tag, BSP_ES8388_ReadReg(0x2E), BSP_ES8388_ReadReg(0x2F),
           BSP_ES8388_ReadReg(0x30), BSP_ES8388_ReadReg(0x31));
    /* SAI 硬件状态同屏打印，判定数据是否真被送出 / 时钟是否匹配 */
    BSP_ES8388_SAI_DumpStatus(tag);
}

void ES8388_ClearSAIFlags(void)
{
    BSP_ES8388_SAI_ClearFlags();   /* 纯转调 BSP 层 */
}

void ES8388_SetVolume(uint8_t volume)
{
    if (volume > 33U)
    {
        volume = 33U;
    }
    (void)ES_W(0x2E, volume);   /* LOUT1 音量 */
    (void)ES_W(0x2F, volume);   /* ROUT1 音量 */
    (void)ES_W(0x30, volume);   /* LOUT2 音量（喇叭） */
    (void)ES_W(0x31, volume);   /* ROUT2 音量 */
    ES_DBG("[ES] SetVolume=%u, readback REG30=0x%02X", volume, BSP_ES8388_ReadReg(0x30));
}

uint8_t ES8388_PlayPCM(uint16_t *pcm, uint32_t sampleCount, uint32_t timeout)
{
    /* pcm 为 16bit 立体声交错数据：每个采样点含 L/R 两个 uint16 */
    static uint8_t s_firstBlock = 1U;

    if (s_firstBlock != 0U)
    {
        s_firstBlock = 0U;
        ES_DBG("[ES] first PCM block: samples=%lu, L[0]=%d R[0]=%d L[1]=%d",
               (unsigned long)sampleCount, (int)(int16_t)pcm[0],
               (int)(int16_t)pcm[1], (int)(int16_t)pcm[2]);
    }
    return BSP_ES8388_SAI_Transmit(pcm, sampleCount * 2U, timeout);
}

uint8_t ES8388_PlayDMA_Start(uint16_t *buf0, uint16_t *buf1,
                              uint32_t framesPerBuf, ES8388_DMA_Callback cb)
{
    /* 纯转调 BSP：回调类型同为 void(*)(uint8_t)，签名兼容 */
    return BSP_ES8388_SAI_DMA_Start(buf0, buf1, framesPerBuf,
                                     (ES_SAI_DMA_Callback)cb);
}

void ES8388_PlayDMA_Stop(void)
{
    BSP_ES8388_SAI_DMA_Stop();
}

void ES8388_DumpDMAStatus(const char *tag)
{
    BSP_ES8388_SAI_DMA_DumpStatus(tag);
}
