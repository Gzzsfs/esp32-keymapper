// 上板測試版（KM_NO_PHONE）：FUSB 留給電腦看日誌，沒有網頁。
#include "web.h"

void web_start(void) {}
void web_keep_alive(void) {}
void web_reboot(void) {}
void web_key_event(uint8_t code, bool down) { (void)code; (void)down; }
