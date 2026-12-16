#include "Inf_touch_gesture.h"
#include <stdlib.h>


/*********************************************************************
 *
 *  手势阈值配置（根据你的屏幕和需求调整）
 *
 *********************************************************************/
#define LONG_PRESS_MIN_MS     800    // 长按最小持续时间(ms)，按住阶段实时触发
#define SWIPE_MIN_DISTANCE    30     // 滑动最小距离(像素)，小于则认为是点击
#define MIN_VALID_PRESS_MS    30    // 有效点击最短按住时长(ms)，滤除抬起帧抖动产生的虚假短按

/*
 * 方向判定采用"主导轴"原则：|dx| >= |dy| 判左右滑，否则判上下滑。
 *
 * 旧实现要求 |dx| > |dy| * DIRECTION_THRESHOLD(=2)，否则落入
 * "斜向滑动：不触发任何手势"分支，手势被静默丢弃。手指左右滑时几乎必然
 * 带一点纵向抖动，一旦 |dx| <= 2|dy|，用户明明滑完了，队列里却什么都没有，
 * 表现就是"好几下左右滑动无响应、然后突然切一次"。
 */

/*********************************************************************
 *
 *  内部状态结构体
 *
 *********************************************************************/
typedef struct {
    bool          pressed;          // 当前触摸状态
    uint32_t      start_time;       // 触摸按下的时间(ms)
    int           start_x;          // 触摸起始X坐标
    int           start_y;          // 触摸起始Y坐标
    int           current_x;        // 当前触摸X坐标
    int           current_y;        // 当前触摸Y坐标
    bool          long_press_triggered; // 长按是否已经触发
    GestureCallback callback;       // 手势回调函数
} GestureState;

static GestureState g_gesture_state = {0};

/*********************************************************************
 *
 *  公共函数实现
 *
 *********************************************************************/
void Gesture_Init(GestureCallback callback)
{
    
    
    
    g_gesture_state.pressed = false;
    g_gesture_state.start_time = 0;
    g_gesture_state.start_x = 0;
    g_gesture_state.start_y = 0;
    g_gesture_state.current_x = 0;
    g_gesture_state.current_y = 0;
    g_gesture_state.long_press_triggered = false;
    g_gesture_state.callback = callback;
}

void Gesture_RegisterCallback(GestureCallback callback)
{
    g_gesture_state.callback = callback;
}

void Gesture_Update(bool pressed, int x, int y)
{
    uint32_t current_time = HAL_GetTick();
    uint32_t duration = current_time - g_gesture_state.start_time;
    int delta_x = x - g_gesture_state.start_x;
    int delta_y = y - g_gesture_state.start_y;

    // --------------------------
    // 1. 触摸按下事件
    // --------------------------
    if (pressed && !g_gesture_state.pressed) {
        g_gesture_state.pressed = true;
        g_gesture_state.start_time = current_time;
        g_gesture_state.start_x = x;
        g_gesture_state.start_y = y;
        g_gesture_state.current_x = x;
        g_gesture_state.current_y = y;
        g_gesture_state.long_press_triggered = false;
        return;
    }

    // --------------------------
    // 2. 触摸保持事件
    // --------------------------
    if (pressed && g_gesture_state.pressed) {
        g_gesture_state.current_x = x;
        g_gesture_state.current_y = y;

        // 检测长按（实时触发，无需等待释放）
        if (!g_gesture_state.long_press_triggered && duration >= LONG_PRESS_MIN_MS) {
            // 只有移动距离小于滑动阈值时才认为是长按
            if (abs(delta_x) < SWIPE_MIN_DISTANCE && abs(delta_y) < SWIPE_MIN_DISTANCE) {
                g_gesture_state.long_press_triggered = true;
                if (g_gesture_state.callback != NULL) {
                    g_gesture_state.callback(GESTURE_LONG_PRESS, x, y);
                }
            }
        }
        return;
    }

    // --------------------------
    // 3. 触摸释放事件（核心手势判断）
    // --------------------------
    if (!pressed && g_gesture_state.pressed) {
        g_gesture_state.pressed = false;

        // 如果已经触发过长按，不再判断其他手势
        if (g_gesture_state.long_press_triggered) {
            return;
        }

        // 用按住阶段记录的最后有效坐标计算位移。
        // 释放那一帧触摸芯片可能报告脏坐标(0,0)，若直接用函数入参 x/y，
        // 位移会被算成斜向移动而落入"不触发任何手势"的分支，点击就丢了。
        delta_x = g_gesture_state.current_x - g_gesture_state.start_x;
        delta_y = g_gesture_state.current_y - g_gesture_state.start_y;
        int abs_delta_x = (delta_x >= 0) ? delta_x : -delta_x;
        int abs_delta_y = (delta_y >= 0) ? delta_y : -delta_y;

        // 情况1：移动距离小于阈值，判断为点击。
        // 长按已在"按住"阶段实时触发（触发后置 long_press_triggered）。
        // 走到这里说明没有触发过长按，直接判为短按即可。
        // 旧代码额外要求 duration < 400ms，与长按 800ms 阈值之间形成
        // 400~800ms 空窗：这段时间内松手既不算短按也不算长按，点击丢失。
        if (abs_delta_x < SWIPE_MIN_DISTANCE && abs_delta_y < SWIPE_MIN_DISTANCE) {
            /* 有效点击至少要按住 MIN_VALID_PRESS_MS：
             * 触摸芯片抬起瞬间可能连续报几帧抖动（按下-释放沿间隔仅 10~20ms），
             * 若不过滤会被当成多次独立点击，导致计数自发增长。 */
            if (duration >= MIN_VALID_PRESS_MS && g_gesture_state.callback != NULL) {
                g_gesture_state.callback(GESTURE_SHORT_PRESS, g_gesture_state.start_x, g_gesture_state.start_y);
            }
            return;
        }

        // 情况2：移动距离大于阈值，判断为滑动
       // float ratio = (float)abs_delta_x / (float)abs_delta_y;

        // 主导轴判定：不再有"斜向滑动丢弃手势"的分支，任何滑动都会产生一个手势
        if (abs_delta_x >= abs_delta_y) {
            if (delta_x < 0) {
                // 向左滑动：X坐标减小
                if (g_gesture_state.callback != NULL) {
                    g_gesture_state.callback(GESTURE_SWIPE_LEFT, g_gesture_state.start_x, g_gesture_state.start_y);
                }
            } else {
                // 向右滑动：X坐标增大
                if (g_gesture_state.callback != NULL) {
                    g_gesture_state.callback(GESTURE_SWIPE_RIGHT, g_gesture_state.start_x, g_gesture_state.start_y);
                }
            }
        }
        else {
            if (delta_y < 0) {
                // 向上滑动：Y坐标减小（屏幕坐标系原点在左上角）
                if (g_gesture_state.callback != NULL) {
                    g_gesture_state.callback(GESTURE_SWIPE_UP, g_gesture_state.start_x, g_gesture_state.start_y);
                }
            } else {
                // 向下滑动：Y坐标增大
                if (g_gesture_state.callback != NULL) {
                    g_gesture_state.callback(GESTURE_SWIPE_DOWN, g_gesture_state.start_x, g_gesture_state.start_y);
                }
            }
        }

        return;
    }
}