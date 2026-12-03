# ESP32-S3 鍵鼠映射

S3-A 讀取鍵鼠，經 UART 傳給 S3-B，由 S3-B 向 Android 輸出觸控。手機 APP 負責編輯鍵位。

## 目錄

- `input-side` 為 S3-A，`touch-side` 為 S3-B。
- `common` 包含通訊協議、鍵位格式與映射演算法。
- `android-app` 為手機 APP，`tests` 為電腦端測試。
- `touch-test` 是早期測試專案，日常更新 S3-B 請使用 `touch-side`。

## 本機建置

從專案根目錄執行。腳本依賴本機 `.tools` 下的 ESP-IDF 5.5.1、Android SDK 34 和 JDK。工具鏈、簽名金鑰、錄影、備份及建置產物均未納入 Git。

```sh
sh tests/run.sh
./idf.sh input-side build
./idf.sh touch-side build
./android-app/build.sh
```

## 穩定版本

`v0.1.0`（2026-12-03）包含雙指提前交接及分步補回位移。S3-B 已燒錄，初步滑動實測正常。此標籤記錄整個專案當時的原始碼，實機確認的韌體為 S3-B。

本機另存已刷入的 S3-B 應用映像於 `backup/v0.1.0/touch_side.bin`，SHA-256 為 `8c9f7dcf307f434428233f3ef6db3d8617469c4e1ecaa1471cf6fbfe5b025a13`。僅適用於相同分區配置的 S3-B，應用位址為 `0x10000`。切換 Git 版本不會改變板上韌體。

可用 `git diff v0.1.0` 比較後續修改，或用 `git worktree add --detach ../ESP32-v0.1.0 v0.1.0` 在另一個目錄檢視穩定版。新目錄需另外配置工具鏈才能建置。
