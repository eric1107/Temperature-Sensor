# Temperature Sensor — ESP32-S3 溫濕度監控

ESP32-S3 + DHT22 + ILI9341 電容觸控彩屏的溫濕度監控器，附觸控設定介面、LittleFS 設定保存、NTP 校時與 HTTP JSON 回報。原始專案在 Wokwi 模擬器上開發：

- Wokwi 專案：https://wokwi.com/projects/483003897176108033

*An ESP32-S3 temperature/humidity monitor with a DHT22 sensor, ILI9341 capacitive-touch TFT, on-device touch settings UI, LittleFS-persisted configuration, NTP time sync, and periodic HTTP JSON reporting. Developed as a Wokwi simulation project (link above).*

## 功能 Features

- 每 2 秒讀取 DHT22 溫濕度，主畫面顯示裝置 ID（預設為晶片 MAC）、日期時間、溫濕度、IP 與正常／異常狀態
- 溫濕度閾值（預設溫度 10–27 °C、濕度 40–60 %）超出範圍時標示異常，並記錄最近 10 筆異常／復歸事件（LOG 頁）
- 觸控設定頁（SET）：調整閾值、裝置名稱，內建觸控鍵盤編輯文字
- 網路設定頁：DHCP／靜態 IP、Gateway、Subnet、DNS、NTP Server 皆可觸控編輯
- 所有設定存入 LittleFS `/config.txt`，重開機自動載入
- 連上 Wi-Fi 後以 NTP 校時（台灣時區 UTC+8）
- 每 30 秒以 HTTP POST 傳送 JSON 至伺服器端點

## 接線 Pinout

| 元件 | 腳位 | ESP32-S3 GPIO |
|---|---|---|
| ILI9341 TFT | CS | 21 |
| ILI9341 TFT | D/C | 47 |
| ILI9341 TFT | RST | 48 |
| ILI9341 TFT | MOSI | 17 |
| ILI9341 TFT | SCK | 16 |
| ILI9341 TFT | MISO | 15 |
| FT6206 觸控 | SDA | 8 |
| FT6206 觸控 | SCL | 18 |
| DHT22 | SDA (data) | 5 |
| 全部 | VCC / LED | 3V3 |
| 全部 | GND | GND |

完整電路定義見 `diagram.json`（Wokwi 格式）。

## HTTP 回報格式

每 30 秒 POST 至 `serverUrl`（預設範例 `http://httpbin.org`，請改成自己的接收端點）：

```json
{
  "hostname": "AABBCCDDEEFF",
  "ip": "192.168.1.100",
  "timestamp": "2026/12/14 09:36:00",
  "temperature": 23.5,
  "humidity": 54.0,
  "status": "NORMAL"
}
```

`status` 為 `NORMAL` 或 `ABNORMAL`（超出閾值時）。

## 設定檔 `/config.txt`

LittleFS 根目錄，逐行儲存：溫度下限、溫度上限、濕度下限、濕度上限、裝置名稱、是否靜態 IP（0/1）、靜態 IP、Gateway、Subnet、DNS、NTP Server。檔案不存在時開機自動以預設值建立。

## 在 Wokwi 執行 Run in Wokwi

直接開啟上方 Wokwi 連結按執行即可；或在 Wokwi 新建 ESP32-S3 專案，匯入本 repo 的 `sketch.ino`、`diagram.json`、`libraries.txt`。模擬器 Wi-Fi 使用 `Wokwi-GUEST`（無密碼）。

## 在實體硬體執行 Run on real hardware

1. 準備 ESP32-S3 開發板、DHT22、ILI9341 電容觸控模組（FT6206），依上表接線
2. Arduino IDE 安裝 ESP32 核心與下列函式庫（見 `libraries.txt`）：
   - Adafruit GFX Library
   - Adafruit ILI9341
   - Adafruit FT6206 Library
3. 修改 `sketch.ino` 開頭的 `ssid` / `password` 為你的 Wi-Fi，`serverUrl` 改為自己的接收端點
4. 選 ESP32-S3 開發板編譯上傳，序列埠 115200 監看 log

> 注意：repo 內的 Wi-Fi 與伺服器設定皆為範例值（`Wokwi-GUEST` / `httpbin.org`），不含真實憑證；部署時請勿把真實密碼 commit 回公開 repo。
