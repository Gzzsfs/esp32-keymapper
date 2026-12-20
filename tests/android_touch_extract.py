"""將韌體的 Android HID 送包路徑交給 PC 測試，僅模擬連線和 TinyUSB 端點。"""
import sys

s = open(sys.argv[1], encoding="utf-8").read()
for prefix in ("#define KEEPALIVE_MS ", "#define RID_TOUCH ", "static uint16_t coord("):
    start = s.index(prefix)
    print(s[start:s.index("\n", start)])
end = s.index("} touch_report_t;") + len("} touch_report_t;")
start = s.rindex("typedef struct __attribute__((packed)) {", 0, end)
print(s[start:end])
print('#include "usb.h"')
print(s[s.index("static volatile usb_android_diag_t"):s.index("void usb_touch_stats(")])
start = s.index("bool usb_send_touch(")
print(s[start:s.index("static int32_t clamp(", start)])
