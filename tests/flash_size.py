#!/usr/bin/env python3
"""A、B 固件標示的閃存大小：比板子實際的大，開機檢查不過、一直重啟（8MB 的 N8R8 曾因此完全不能用）。
標 4MB 就能在 4／8／16MB 的板子上跑，所以分區也不能超出 4MB。帶檔名時檢查編好的 full_0x0.bin。"""
import pathlib, sys
ROOT = pathlib.Path(__file__).resolve().parent.parent
MB = 1 << 20
for p in ("input-side", "touch-side"):
    s = (ROOT / p / "sdkconfig.defaults").read_text("utf-8")
    assert "\nCONFIG_ESPTOOLPY_FLASHSIZE_4MB=y\n" in s and "FLASHSIZE_16MB=y" not in s, f"{p} 要標成 4MB"
for f in sys.argv[1:]:
    d = pathlib.Path(f).read_bytes()
    for off in (0, 0x10000):
        assert d[off] == 0xE9 and d[off + 3] >> 4 == 2, f"{f} 在 {off:#x} 的映像不是標 4MB"
    end = 0
    for i in range(0x8000, 0x8C00, 32):
        if d[i:i + 2] != b"\xaa\x50": break
        end = max(end, int.from_bytes(d[i + 4:i + 8], "little") + int.from_bytes(d[i + 8:i + 12], "little"))
    assert 0 < end <= 4 * MB and len(d) <= end, f"{f} 的分區超出 4MB"
print("閃存大小標示通過")
