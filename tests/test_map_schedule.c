// S3-B 只模擬 FreeRTOS tick 和完成事件，排程判斷用板上同一份程式。
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#define pdFALSE 0
#ifndef CONFIG_TINYUSB_TASK_PRIORITY
#define CONFIG_TINYUSB_TASK_PRIORITY 5
#endif
typedef uint32_t TickType_t;
static TickType_t tick;
static unsigned sleeps;
static TickType_t xTaskGetTickCount(void) { return tick; }
static void vTaskDelay(TickType_t n) { assert(n == 1); tick += n; sleeps++; }
static bool xTaskDelayUntil(TickType_t *wake, TickType_t n)
{
    *wake += n;
    if ((int32_t)(*wake - tick) <= 0) return false;
    tick = *wake;
    return true;
}
#include "map_schedule.h"

// 每輪恰好用滿一個 tick。HID 完成中斷只排隊，須等 TinyUSB 任務執行才會清除 busy。
static unsigned service(bool old)
{
    tick = sleeps = 0;
    map_clock_t c = {0};
    unsigned done = 0;
    bool busy = false;
    for (int i = 0; i < 2000; i++) {
        unsigned before = sleeps;
        bool delayed = old ? xTaskDelayUntil(&c.wake, 1) : !map_wait(&c);
        if (busy && (delayed || sleeps != before || CONFIG_TINYUSB_TASK_PRIORITY > (old ? 11 : MAP_PRIORITY))) {
            busy = false;
            done++;
        }
        if (!busy) busy = true;
        tick++;
    }
    return done;
}

int main(void)
{
    assert(MAP_PRIORITY < CONFIG_TINYUSB_TASK_PRIORITY && MAP_PRIORITY <= 11);
    tick = UINT32_MAX - 4;
    map_clock_t c = {.wake = tick};
    for (unsigned i = 0; i < 1000; i++) {
        TickType_t prev = tick;
        assert(!map_wait(&c) && tick == prev + 1);
    }
    assert(sleeps == 0);
    tick += 50;
    assert(map_wait(&c) && c.wake == tick);
    assert(!map_wait(&c) && !c.late_run);   // 停了 50 ms 也不連做 50 次過期映射
    for (unsigned i = 0; i < 80; i++) {
        tick += 1 + i % 3;
        assert(map_wait(&c) && c.wake == tick);
        assert(sleeps == (i + 1) / 8);
    }
    if (CONFIG_TINYUSB_TASK_PRIORITY < 11) assert(service(true) == 0);
    assert(service(false) == 1999);
    puts("S3-B 映射排程：正常 1 ms、過載、時鐘回繞、HID 完成事件通過");
    return 0;
}
