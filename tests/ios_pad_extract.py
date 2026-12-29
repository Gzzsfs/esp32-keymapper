"""從 usb.c 擷取 iOS 觸控板與絕對滑鼠報告程式碼供 test_ios_pad.c 直接測試固件本體。"""
import sys

s = open(sys.argv[1], encoding="utf-8").read()
st = s[
    s.index("typedef struct __attribute__((packed)) {\n    struct __attribute__((packed)) { uint8_t flags;")
    : s.index("_Static_assert(sizeof(pad_report_t)")
]
abs_st = s[
    s.index("typedef struct __attribute__((packed)) { uint8_t buttons; uint16_t x, y; } abs_mouse_report_t;")
    : s.index("_Static_assert(sizeof(abs_mouse_report_t)")
]
mouse_st = s[
    s.index("typedef struct __attribute__((packed)) { uint8_t buttons; int16_t x, y; int8_t wheel; } mouse_report_out_t;")
    : s.index("typedef struct __attribute__((packed)) { uint8_t buttons; uint16_t x, y; } abs_mouse_report_t;")
]
desc = s[s.index("#define IOS_MOUSE") : s.index("typedef struct __attribute__((packed)) {\n    struct __attribute__((packed)) { uint8_t flags;")]
clamp = s[s.index("static int32_t clamp(") :].split("\n", 1)[0]
body1 = s[s.index("#define PAD_DUMMY") : s.index("// 診斷：每次手指按下")]
body2 = s[s.index("static bool send_pad") : s.index("bool usb_send_touch(")]
body3 = s[s.index("#define IOS_ABS_MARGIN") :]
print(desc + "\n" + st + "\n" + mouse_st + "\n" + abs_st + "\n" + clamp + "\n" + body1 + "\n" + body2 + "\n" + body3)
