#include "Debug.h"

void delay_us(uint32_t us)
{
	/**
	static uint8_t dwt_ok = 0;
	if (!dwt_ok) {
        if (DWT->CTRL & DWT_CTRL_CYCCNTENA_Msk) {
            dwt_ok = 1;
        } else {
            // 简单循环延时（需根据编译器优化调整）
            for (uint32_t i = 0; i < us * 10; i++) {
                __NOP();
            }
            return;
        }
    }
    uint32_t start = DWT->CYCCNT;
    uint32_t ticks = us * (SystemCoreClock / 1000000U);
    while ((DWT->CYCCNT - start) < ticks) { __NOP();}
	
    uint32_t count = us * 250; // 粗略估计250个循环/微秒，实际需调整
    while(count--) {
        __NOP();
    }*/
		// 保存当前 SysTick 寄存器值
    uint32_t ctrl_old = SysTick->CTRL;
    uint32_t load_old = SysTick->LOAD;
    uint32_t val_old  = SysTick->VAL;

    // 计算需要计数的时钟周期数 (系统时钟频率为 250 MHz)
    uint32_t ticks = (SystemCoreClock / 1000000U) * us;
    // 24位计数器最大值为 0xFFFFFF，防止溢出
    if (ticks > 0xFFFFFF) ticks = 0xFFFFFF;

    // 配置 SysTick: 使用系统时钟，不产生中断，使能计数器
    SysTick->CTRL = 0;                       // 先关闭
    SysTick->LOAD = ticks;                   // 设置重装载值
    SysTick->VAL  = 0;                       // 清当前值
    SysTick->CTRL = SysTick_CTRL_ENABLE_Msk | SysTick_CTRL_CLKSOURCE_Msk;

    // 等待计数归零 (检查 COUNTFLAG 标志位)
    while ((SysTick->CTRL & SysTick_CTRL_COUNTFLAG_Msk) == 0) {
        __NOP();
    }

    // 恢复原来的 SysTick 配置 (重要：若有 RTOS，必须恢复)
    SysTick->CTRL = ctrl_old;
    SysTick->LOAD = load_old;
    SysTick->VAL  = val_old;

}
void delay_ms(uint32_t ms)
{
    while (ms--) delay_us(1000);
}

    