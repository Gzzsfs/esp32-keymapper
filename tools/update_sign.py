#!/usr/bin/env python3
"""更新清單（update.signed）的簽名：ECDSA P-256 + SHA-256。只用系統的 openssl，不用裝套件。

檔案格式：第一行 "KMU1 " + 簽名（r、s 各 32 byte 的十六進位），換行之後全部是 JSON 原文。簽的是 "KMU1\\n" + JSON 原文。
私鑰在 .tools/release-key/（不進 Git、不上伺服器）：main.pem 平常用，backup.pem 是備用，兩把的公鑰都寫在 APP 和 Windows 版裡。

  python3 tools/update_sign.py keys     第一次：產生兩把金鑰（已經有就不動），印出要寫進程式的公鑰
  python3 tools/update_sign.py check    核對程式裡的公鑰和私鑰是不是一對
"""
import os, re, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
KEYS = ROOT / ".tools/release-key"
SOURCES = (ROOT / "android-app/src/com/diy/keymapper/Update.java", ROOT / "windows-app/src/update.cpp")
SPKI = bytes.fromhex("3059301306072a8648ce3d020106082a8648ce3d03010703420004")


def ssl(*a, data=None):
    return subprocess.run(["/usr/bin/openssl", *a], input=data, check=True, capture_output=True).stdout


def new_key(path):
    path.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
    fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    with os.fdopen(fd, "wb") as f:
        f.write(ssl("ecparam", "-name", "prime256v1", "-genkey", "-noout"))


def public(path):
    """公鑰的 X、Y，十六進位 128 字"""
    d = ssl("ec", "-in", str(path), "-pubout", "-outform", "DER")
    assert d.startswith(SPKI) and len(d) == len(SPKI) + 64
    return d[-64:].hex()


def seal(raw, path):
    der = ssl("dgst", "-sha256", "-sign", str(path), data=b"KMU1\n" + raw)
    out, i = b"", 2 if der[1] < 0x80 else 3
    for _ in range(2):
        n = der[i + 1]
        out += int.from_bytes(der[i + 2:i + 2 + n], "big").to_bytes(32, "big")
        i += 2 + n
    return b"KMU1 " + out.hex().encode() + b"\n" + raw


def unseal(sealed, keys):
    """驗過就回傳 JSON 原文，不對就丟 ValueError"""
    head, _, raw = sealed.partition(b"\n")
    m = re.fullmatch(rb"KMU1 ([0-9a-f]{128})", head)
    if not m:
        raise ValueError("不是簽過名的更新清單")
    der = b""
    for h in (m[1][:64], m[1][64:]):
        v = int(h, 16)
        b = v.to_bytes(v.bit_length() // 8 + 1, "big")
        der += bytes([2, len(b)]) + b
    der = bytes([0x30, len(der)]) + der
    with tempfile.TemporaryDirectory() as t:
        sig, pub = Path(t) / "s", Path(t) / "p"
        sig.write_bytes(der)
        for k in keys:
            pub.write_bytes(ssl("ec", "-pubin", "-inform", "DER", "-pubout", data=SPKI + bytes.fromhex(k)))
            r = subprocess.run(["/usr/bin/openssl", "dgst", "-sha256", "-verify", str(pub), "-signature", str(sig)], input=b"KMU1\n" + raw, capture_output=True)
            if r.returncode == 0:
                return raw
    raise ValueError("更新清單的簽名不對")


def built_in(src):
    """程式裡寫的公鑰"""
    return re.findall(r'"([0-9a-f]{128})"', src.read_text("utf-8"))


def check():
    want = [public(KEYS / "main.pem")]
    want.append(public(KEYS / "backup.pem") if (KEYS / "backup.pem").exists() else built_in(SOURCES[0])[1])   # 備用的可以只放在隨身碟
    for s in SOURCES:
        if built_in(s) != want:
            sys.exit(f"{s.name} 裡的公鑰和 .tools/release-key 的私鑰不是一對，已中止")
    return want


if __name__ == "__main__":
    what = sys.argv[1] if len(sys.argv) > 1 else ""
    if what == "keys":
        for n in ("main", "backup"):
            p = KEYS / f"{n}.pem"
            if not p.exists():
                new_key(p)
            print(n, public(p))
    elif what == "check":
        check()
        print("公鑰和私鑰是一對")
    else:
        sys.exit(__doc__)
