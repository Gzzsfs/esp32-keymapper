#!/usr/bin/env python3
"""把 S3-B 的網頁換成 P4 單板的說法：web_p4.py 來源 CHY.html 輸出 CHY.html（編譯時由 main/CMakeLists.txt 執行）。
找不到要換的句子，或換完還留著 S3-A／S3-B／熱點的字，就讓編譯失敗，免得網頁改了這裡沒跟上。"""
import os, re, sys

RULES = [   # (原文, 換成, 次數)
    ('const P4 = false; ', 'const P4 = true; ', 1),
    ('連不到 S3-B，請確認已連上它的 Wi-Fi', '連不到 P4，請確認燈是青色（調鍵位模式）', 1),
    ('已寫入 S3-B，馬上生效', '已寫入 P4，按「完成」回遊戲後生效', 1),
    ('連上 Wi-Fi 後再寫入', '重新連上後再寫入', 1),
    ('（要先連上 S3-B 的 Wi-Fi）', '（要先按 BOOT 進調鍵位模式）', 1),
    ('馬上生效，斷電也會保留。</p>', '按最上面的「完成」回遊戲後生效，斷電也會保留。</p>', 1),
    ('，手機上也會真的點下去。可以用電腦開網頁、手機開遊戲，一邊按一邊對照。', '。調鍵位時 P4 是網卡，手機不會真的點下去，要按「完成」回遊戲才能實際試。', 1),
    ('等待綁定時 S3-B 會暫停觸控，綁好後自動恢復。', '', 1),
    ('方向選錯時按鍵會點到畫面的另一側，換另一個方向保存即可。平板滑鼠往上視角卻往右時，四個方向逐個試。開著 APP 時會自動跟隨手機方向。', '方向選錯時按鍵會點到畫面的另一側，換另一個方向保存即可。平板滑鼠往上視角卻往右時，四個方向逐個試。iPhone 要自己選對。', 1),
]

src, dst = sys.argv[1:3]
s = open(src, encoding='utf-8').read()
s, n = re.subn(r'  <!-- wifi -->\n.*?  <!-- /wifi -->\n', '  <p class="foot" id="diag" hidden></p>\n' if 'id="diag"' in re.search(r'<!-- wifi -->.*?<!-- /wifi -->', s, re.S)[0] else '', s, flags=re.S)
assert n == 1, '找不到 Wi-Fi 那一段'
for a, b, k in RULES:
    assert s.count(a) == k, f'「{a}」出現 {s.count(a)} 次，應該是 {k} 次'
    s = s.replace(a, b)
s = s.replace('請確認已連上 S3-B 的 Wi-Fi', '請確認燈是青色（調鍵位模式）')
s = re.sub(r'(?<![:\'"`/])//[^\n]*S3-[^\n]*', '', s)      # 註解不用換
s = re.sub(r'S3-[AB]', 'P4', s)
os.makedirs(os.path.dirname(dst), exist_ok=True)
if not os.path.exists(dst) or open(dst, encoding='utf-8').read() != s:
    open(dst, 'w', encoding='utf-8').write(s)
