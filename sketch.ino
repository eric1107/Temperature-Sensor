#include <WiFi.h>

#include <esp_mac.h>

#include <HTTPClient.h>

#include <LittleFS.h>

#include <time.h>

#include <Wire.h>

#include <SPI.h>

#include <Adafruit_GFX.h>

#include <Adafruit_ILI9341.h>

#include <Adafruit_FT6206.h>

// 觸控彩屏 SPI 腳位定義

#define TFT_CS   21

#define TFT_DC   47

#define TFT_RST  48

#define TFT_MOSI 17

#define TFT_SCK  16

#define TFT_MISO 15

// 觸控 I2C 腳位定義

#define TOUCH_SDA 8

#define TOUCH_SCL 18

// DHT22 腳位定義

#define DHTPIN  5

// 遠端伺服器接收端點

const char* serverUrl = "http://httpbin.org";

// Wi-Fi 連線與台灣時區 (UTC+8) 設定

const char* ssid       = "Wokwi-GUEST";

const char* password   = "";

const long  gmtOffset_sec = 8 * 3600;

const int   daylightOffset_sec = 0;

// 閥值與主機名稱設定變數

float tempMin = 10.0;

float tempMax = 27.0;

float humiMin = 40.0;

float humiMax = 60.0;

String deviceHostname = "";

// 網路與內網 NTP / DNS 設定變數

bool useStaticIP   = false;

String staticIPStr = "192.168.1.100";

String gatewayStr  = "192.168.1.1";

String subnetStr   = "255.255.255.0";

String dnsStr      = "8.8.8.8";

String ntpServerIP = "pool.ntp.org";

// 鍵盤編輯狀態變數

String editingText = "";

int cursorPos = 0;

int editTarget = 0; // 0=HostName, 1=StaticIP, 2=Gateway, 3=Subnet, 4=DNS, 5=NTP

// 異常與復歸事件紀錄結構（保留最新 10 筆）

#define MAX_LOGS 10

struct EventLog {

  String timeStr;

  String status;

  String detail;

  bool isAbnormal;

};

EventLog logs[MAX_LOGS];

int logCount = 0;

bool wasAbnormal = false;

SPIClass spiTFT(FSPI);

Adafruit_ILI9341 tft = Adafruit_ILI9341(&spiTFT, TFT_DC, TFT_CS, TFT_RST);

Adafruit_FT6206 ctp = Adafruit_FT6206();

portMUX_TYPE dhtMux = portMUX_INITIALIZER_UNLOCKED;

unsigned long lastReadTime = 0;

unsigned long lastClockTime = 0;

unsigned long lastSendTime = 0;

unsigned long lastTouchTime = 0;

float currentTemp = 0.0;

float currentHumi = 0.0;

bool hasValidSensor = false;

// 畫面模式：0=主監控, 1=閥值與名稱設定, 2=異常紀錄, 3=觸控鍵盤, 4=靜態IP/DNS/NTP設定

int currentPage = 0;

// 字元鍵盤配置

const char* kbKeys[42] = {

  "1", "2", "3", "4", "5", "6", "7",

  "8", "9", "0", ".", "-", "_", "A",

  "B", "C", "D", "E", "F", "G", "H",

  "I", "J", "K", "L", "M", "N", "O",

  "P", "Q", "R", "S", "T", "U", "V",

  "W", "X", "Y", "Z", "/", "OK", ""

};

// 直接從 ESP32 硬體 eFuse 讀取真實 MAC Address（12碼大寫）

String getDefaultMacName() {

  uint8_t baseMac[6];

  esp_efuse_mac_get_default(baseMac);

  char macStr[13];

  snprintf(macStr, sizeof(macStr), "%02X%02X%02X%02X%02X%02X",

           baseMac[0], baseMac[1], baseMac[2], baseMac[3], baseMac[4], baseMac[5]);

  return String(macStr);

}

// 取得目前格式化時間字串

String getFormattedTime() {

  struct tm timeinfo;

  if (getLocalTime(&timeinfo, 10)) {

    char timeStr[25];

    strftime(timeStr, sizeof(timeStr), "%Y/%m/%d %H:%M:%S", &timeinfo);

    return String(timeStr);

  }

  return "1970/01/01 00:00:00";

}

// 取得精簡時間字串（MM/DD HH:MM:SS）

String getShortTime() {

  struct tm timeinfo;

  if (getLocalTime(&timeinfo, 10)) {

    char timeStr[20];

    strftime(timeStr, sizeof(timeStr), "%m/%d %H:%M:%S", &timeinfo);

    return String(timeStr);

  }

  return "--/-- --:--:--";

}

// 新增一筆事件紀錄至陣列最前端

void addEventLog(String status, String detail, bool isAbnormal) {

  for (int i = MAX_LOGS - 1; i > 0; i--) {

    logs[i] = logs[i - 1];

  }

  logs[0].timeStr = getShortTime();

  logs[0].status = status;

  logs[0].detail = detail;

  logs[0].isAbnormal = isAbnormal;

  if (logCount < MAX_LOGS) logCount++;

  Serial.printf("[EVENT] %s | %s | %s\n", logs[0].timeStr.c_str(), status.c_str(), detail.c_str());

}

// 將所有設定寫入本機 Flash 檔案 (/config.txt)

void saveConfigToFlash() {

  File f = LittleFS.open("/config.txt", "w");

  if (!f) {

    Serial.println("[FLASH] Failed to open /config.txt for writing!");

    return;

  }

  f.println(tempMin, 1);

  f.println(tempMax, 1);

  f.println(humiMin, 0);

  f.println(humiMax, 0);

  f.println(deviceHostname);

  f.println(useStaticIP ? "1" : "0");

  f.println(staticIPStr);

  f.println(gatewayStr);

  f.println(subnetStr);

  f.println(dnsStr);

  f.println(ntpServerIP);

  f.flush();

  f.close();

  Serial.println("[FLASH] All settings successfully written to /config.txt!");

}

// 從本機 Flash 檔案 (/config.txt) 載入設定；若檔案不存在則自動建立預設檔

void loadConfigFromFlash() {

  String defaultName = getDefaultMacName();

  deviceHostname = defaultName;

  if (!LittleFS.begin(true)) {

    Serial.println("[FLASH] LittleFS Mount Failed!");

    return;

  }

  if (!LittleFS.exists("/config.txt")) {

    Serial.println("[FLASH] No config file found, creating default /config.txt...");

    saveConfigToFlash();

    return;

  }

  File f = LittleFS.open("/config.txt", "r");

  if (!f) {

    Serial.println("[FLASH] Failed to read /config.txt!");

    return;

  }

  String line;

  if (f.available()) { line = f.readStringUntil('\n'); line.trim(); tempMin = line.toFloat(); }

  if (f.available()) { line = f.readStringUntil('\n'); line.trim(); tempMax = line.toFloat(); }

  if (f.available()) { line = f.readStringUntil('\n'); line.trim(); humiMin = line.toFloat(); }

  if (f.available()) { line = f.readStringUntil('\n'); line.trim(); humiMax = line.toFloat(); }

  if (f.available()) { line = f.readStringUntil('\n'); line.trim(); if (line.length() > 0 && line != "000000000000") deviceHostname = line; }

  if (f.available()) { line = f.readStringUntil('\n'); line.trim(); useStaticIP = (line == "1"); }

  if (f.available()) { line = f.readStringUntil('\n'); line.trim(); if (line.length() > 0) staticIPStr = line; }

  if (f.available()) { line = f.readStringUntil('\n'); line.trim(); if (line.length() > 0) gatewayStr = line; }

  if (f.available()) { line = f.readStringUntil('\n'); line.trim(); if (line.length() > 0) subnetStr = line; }

  if (f.available()) { line = f.readStringUntil('\n'); line.trim(); if (line.length() > 0) dnsStr = line; }

  if (f.available()) { line = f.readStringUntil('\n'); line.trim(); if (line.length() > 0) ntpServerIP = line; }

  f.close();

  Serial.printf("[FLASH] Loaded -> Host:%s | Temp(%.1f~%.1f) | Humi(%.0f~%.0f) | Mode:%s | IP:%s | DNS:%s | NTP:%s\n",

                deviceHostname.c_str(), tempMin, tempMax, humiMin, humiMax,

                useStaticIP ? "STATIC" : "DHCP", staticIPStr.c_str(), dnsStr.c_str(), ntpServerIP.c_str());

}

// 連線網路並套用 DHCP 或 Static IP (含 DNS) 與內網 NTP 校時

void connectNetworkAndNTP() {

  WiFi.disconnect();

  delay(100);

  WiFi.mode(WIFI_STA);

  WiFi.setHostname(deviceHostname.c_str());

  if (useStaticIP) {

    IPAddress ip, gw, sn, dns;

    if (ip.fromString(staticIPStr) && gw.fromString(gatewayStr) && sn.fromString(subnetStr)) {

      if (!dns.fromString(dnsStr)) dns = gw;

      WiFi.config(ip, gw, sn, dns);

      Serial.printf("[NET] Static IP:%s | GW:%s | SN:%s | DNS:%s\n",

                    staticIPStr.c_str(), gatewayStr.c_str(), subnetStr.c_str(), dns.toString().c_str());

    }

  }

  WiFi.begin(ssid, password, 6);

  int retry = 0;

  while (WiFi.status() != WL_CONNECTED && retry < 25) {

    delay(200);

    retry++;

  }

  if (WiFi.status() == WL_CONNECTED) {

    Serial.print("[NET] Connected! IP: ");

    Serial.println(WiFi.localIP());

    configTime(gmtOffset_sec, daylightOffset_sec, ntpServerIP.c_str());

  } else {

    Serial.println("[NET] Connection Timeout!");

  }

}

// 每 30 秒傳送 JSON 資料至遠端 Server

void sendDataToServer() {

  if (WiFi.status() != WL_CONNECTED || !hasValidSensor) return;

  HTTPClient http;

  http.begin(serverUrl);

  http.addHeader("Content-Type", "application/json");

  String ipStr = WiFi.localIP().toString();

  String timeStr = getFormattedTime();

  String statusStr = wasAbnormal ? "ABNORMAL" : "NORMAL";

  String jsonPayload = "{\"hostname\":\"" + deviceHostname + "\",\"ip\":\"" + ipStr +

                       "\",\"timestamp\":\"" + timeStr + "\",\"temperature\":" + String(currentTemp, 1) +

                       ",\"humidity\":" + String(currentHumi, 1) + ",\"status\":\"" + statusStr + "\"}";

  Serial.println("[HTTP POST] Sending: " + jsonPayload);

  int httpResponseCode = http.POST(jsonPayload);

  Serial.printf("[HTTP POST] Response Code: %d\n", httpResponseCode);

  http.end();

}

// 專為 ESP32-S3 設計的單匯流排讀取函式

bool readDHT22(float &temperature, float &humidity) {

  uint8_t data[5] = {0, 0, 0, 0, 0};

  pinMode(DHTPIN, OUTPUT);

  digitalWrite(DHTPIN, LOW);

  delay(2);

  portENTER_CRITICAL(&dhtMux);

  pinMode(DHTPIN, INPUT_PULLUP);

  delayMicroseconds(30);

  uint32_t timeout = 0;

  while (digitalRead(DHTPIN) == HIGH) { if (++timeout > 1000) { portEXIT_CRITICAL(&dhtMux); return false; } delayMicroseconds(1); }

  timeout = 0;

  while (digitalRead(DHTPIN) == LOW)  { if (++timeout > 1000) { portEXIT_CRITICAL(&dhtMux); return false; } delayMicroseconds(1); }

  timeout = 0;

  while (digitalRead(DHTPIN) == HIGH) { if (++timeout > 1000) { portEXIT_CRITICAL(&dhtMux); return false; } delayMicroseconds(1); }

  for (int i = 0; i < 40; i++) {

    timeout = 0;

    while (digitalRead(DHTPIN) == LOW) { if (++timeout > 1000) { portEXIT_CRITICAL(&dhtMux); return false; } delayMicroseconds(1); }

    uint32_t tStart = micros();

    timeout = 0;

    while (digitalRead(DHTPIN) == HIGH) { if (++timeout > 1000) { portEXIT_CRITICAL(&dhtMux); return false; } delayMicroseconds(1); }

    data[i / 8] <<= 1;

    if ((micros() - tStart) > 40) {

      data[i / 8] |= 1;

    }

  }

  portEXIT_CRITICAL(&dhtMux);

  if (data[4] == ((data[0] + data[1] + data[2] + data[3]) & 0xFF)) {

    humidity = ((data[0] << 8) | data[1]) * 0.1;

    int16_t rawTemp = ((data[2] & 0x7F) << 8) | data[3];

    temperature = rawTemp * 0.1;

    if (data[2] & 0x80) temperature = -temperature;

    return true;

  }

  return false;

}

// 更新主畫面日期與時間

void updateDateTime() {

  tft.fillRect(6, 38, 228, 20, ILI9341_BLACK);

  tft.setTextSize(2);

  tft.setCursor(6, 40);

  String tStr = getFormattedTime();

  if (!tStr.startsWith("1970")) {

    tft.setTextColor(ILI9341_WHITE);

    tft.print(tStr);

  } else {

    tft.setTextColor(ILI9341_ORANGE);

    tft.print("Syncing NTP Time...");

  }

}

// 繪製主畫面靜態框架 (Page 0)

void drawMainFrame() {

  tft.fillScreen(ILI9341_BLACK);

  tft.setTextColor(ILI9341_CYAN);

  tft.setTextSize(2);

  tft.setCursor(10, 10);

tft.print("ID:");

tft.print(deviceHostname);

tft.drawLine(10, 32, 230, 32, ILI9341_WHITE);

updateDateTime();

tft.drawLine(8, 276, 232, 276, ILI9341_DARKGREY);

tft.setTextSize(1);

tft.setCursor(8, 283);

tft.setTextColor(ILI9341_LIGHTGREY);

tft.print(useStaticIP ? "IP (STATIC):" : "IP (DHCP):");

tft.setCursor(8, 298);

if (WiFi.status() == WL_CONNECTED) {

tft.setTextColor(ILI9341_CYAN);

tft.print(WiFi.localIP());

} else {

tft.setTextColor(ILI9341_RED);

tft.print("Offline");

}

tft.fillRoundRect(102, 282, 60, 32, 5, wasAbnormal ? ILI9341_RED : ILI9341_DARKGREY);

tft.drawRoundRect(102, 282, 60, 32, 5, ILI9341_WHITE);

tft.setTextColor(ILI9341_WHITE);

tft.setTextSize(2);

tft.setCursor(114, 290);

tft.print("LOG");

tft.fillRoundRect(170, 282, 62, 32, 5, ILI9341_BLUE);

tft.drawRoundRect(170, 282, 62, 32, 5, ILI9341_WHITE);

tft.setTextColor(ILI9341_WHITE);

tft.setTextSize(2);

tft.setCursor(183, 290);

tft.print("SET");

lastReadTime = 0;

}

// 繪製單列閥值設定項目

void drawSettingRow(int y, const char* label, float val, const char* unit, int decimals) {

tft.fillRect(10, y, 220, 38, ILI9341_BLACK);

tft.setTextColor(ILI9341_WHITE);

tft.setTextSize(2);

tft.setCursor(10, y + 2);

tft.print(label);

tft.setTextColor(ILI9341_YELLOW);

tft.setCursor(10, y + 20);

tft.print(val, decimals);

tft.print(unit);

tft.fillRoundRect(138, y + 2, 40, 32, 5, ILI9341_MAROON);

tft.drawRoundRect(138, y + 2, 40, 32, 5, ILI9341_WHITE);

tft.setTextColor(ILI9341_WHITE);

tft.setCursor(152, y + 10);

tft.print("-");

tft.fillRoundRect(186, y + 2, 40, 32, 5, ILI9341_DARKGREEN);

tft.drawRoundRect(186, y + 2, 40, 32, 5, ILI9341_WHITE);

tft.setCursor(200, y + 10);

tft.print("+");

}

// 繪製閥值與名稱設定頁面 (Page 1)

void drawSettingsPage() {

tft.fillScreen(ILI9341_BLACK);

tft.setTextColor(ILI9341_YELLOW);

tft.setTextSize(2);

tft.setCursor(10, 8);

tft.print("Settings");

tft.fillRoundRect(148, 4, 84, 22, 4, ILI9341_NAVY);

tft.drawRoundRect(148, 4, 84, 22, 4, ILI9341_CYAN);

tft.setTextColor(ILI9341_CYAN);

tft.setTextSize(1);

tft.setCursor(156, 11);

tft.print("NET/DNS/NTP>");

tft.drawLine(10, 29, 230, 29, ILI9341_WHITE);

tft.setTextSize(1);

tft.setTextColor(ILI9341_LIGHTGREY);

tft.setCursor(10, 35);

tft.print("Host Name (Max 16):");

tft.setTextSize(2);

tft.setTextColor(ILI9341_CYAN);

tft.setCursor(10, 48);

tft.print(deviceHostname);

tft.fillRoundRect(172, 34, 58, 32, 5, ILI9341_BLUE);

tft.drawRoundRect(172, 34, 58, 32, 5, ILI9341_WHITE);

tft.setTextColor(ILI9341_WHITE);

tft.setTextSize(2);

tft.setCursor(178, 42);

tft.print("EDIT");

tft.drawLine(10, 72, 230, 72, ILI9341_DARKGREY);

drawSettingRow(78,  "Temp Min:", tempMin, " C", 1);

drawSettingRow(124, "Temp Max:", tempMax, " C", 1);

drawSettingRow(170, "Humi Min:", humiMin, " %", 0);

drawSettingRow(216, "Humi Max:", humiMax, " %", 0);

tft.fillRoundRect(20, 272, 200, 38, 6, ILI9341_DARKGREEN);

tft.drawRoundRect(20, 272, 200, 38, 6, ILI9341_WHITE);

tft.setTextColor(ILI9341_WHITE);

tft.setTextSize(2);

tft.setCursor(55, 283);

tft.print("SAVE & BACK");

}

// 繪製網路設定單列項目（精簡高度以容納 IP / GW / SN / DNS / NTP 共 5 列）

void drawNetFieldRow(int y, const char* label, String val, bool enabled) {

tft.fillRect(10, y, 220, 36, ILI9341_BLACK);

tft.setTextSize(1);

tft.setTextColor(enabled ? ILI9341_LIGHTGREY : ILI9341_DARKGREY);

tft.setCursor(10, y + 2);

tft.print(label);

tft.setTextSize(2);

tft.setTextColor(enabled ? ILI9341_CYAN : ILI9341_DARKGREY);

tft.setCursor(10, y + 13);

tft.print(val);

if (enabled) {

tft.fillRoundRect(188, y + 4, 42, 26, 4, ILI9341_BLUE);

tft.drawRoundRect(188, y + 4, 42, 26, 4, ILI9341_WHITE);

tft.setTextColor(ILI9341_WHITE);

tft.setTextSize(1);

tft.setCursor(197, y + 13);

tft.print("EDIT");

}

tft.drawLine(10, y + 34, 230, y + 34, ILI9341_DARKGREY);

}

// 繪製靜態 IP、Gateway、Subnet、DNS 與內網 NTP 設定頁面 (Page 4)

void drawNetworkPage() {

tft.fillScreen(ILI9341_BLACK);

tft.setTextColor(ILI9341_CYAN);

tft.setTextSize(2);

tft.setCursor(10, 6);

tft.print("Net / DNS / NTP");

tft.drawLine(10, 25, 230, 25, ILI9341_WHITE);

// 第 0 列：IP 模式切換 (DHCP / STATIC) (Y: 29 ~ 55)

tft.setTextSize(2);

tft.setTextColor(ILI9341_WHITE);

tft.setCursor(10, 34);

tft.print("Mode:");

tft.fillRoundRect(110, 29, 120, 26, 5, useStaticIP ? ILI9341_ORANGE : ILI9341_DARKGREEN);

tft.drawRoundRect(110, 29, 120, 26, 5, ILI9341_WHITE);

tft.setTextColor(ILI9341_WHITE);

tft.setCursor(132, 34);

tft.print(useStaticIP ? "STATIC" : " DHCP ");

tft.drawLine(10, 58, 230, 58, ILI9341_DARKGREY);

// 5 個網路參數列（每列高度 38px，涵蓋 Y: 62 ~ 252）

drawNetFieldRow(62,  "Static IP:",   staticIPStr, useStaticIP);

drawNetFieldRow(100, "Gateway:",     gatewayStr,  useStaticIP);

drawNetFieldRow(138, "Subnet Mask:", subnetStr,   useStaticIP);

drawNetFieldRow(176, "DNS Server:",  dnsStr,      useStaticIP);

drawNetFieldRow(214, "NTP Server:",  ntpServerIP, true);

// 底部左側 [BACK] 與右側 [APPLY/SAVE]

tft.fillRoundRect(10, 274, 82, 36, 6, ILI9341_DARKGREY);

tft.drawRoundRect(10, 274, 82, 36, 6, ILI9341_WHITE);

tft.setTextColor(ILI9341_WHITE);

tft.setTextSize(2);

tft.setCursor(22, 284);

tft.print("BACK");

tft.fillRoundRect(100, 274, 130, 36, 6, ILI9341_DARKGREEN);

tft.drawRoundRect(100, 274, 130, 36, 6, ILI9341_WHITE);

tft.setCursor(112, 284);

tft.print("APPLY/SAVE");

}

// 刷新鍵盤輸入框文字與亮黃色游標

void updateKeyboardInputBox() {

tft.fillRect(12, 34, 216, 26, ILI9341_NAVY);

tft.setTextColor(ILI9341_WHITE);

tft.setTextSize(2);

tft.setCursor(16, 37);

tft.print(editingText);

int cursorX = 16 + cursorPos * 12;

if (cursorX <= 212) {

tft.fillRect(cursorX, 54, 11, 3, ILI9341_YELLOW);

}

}

// 繪製螢幕觸控鍵盤頁面 (Page 3)

void drawKeyboardPage(const char* title) {

tft.fillScreen(ILI9341_BLACK);

tft.setTextColor(ILI9341_YELLOW);

tft.setTextSize(2);

tft.setCursor(10, 8);

tft.print(title);

tft.drawRect(10, 32, 220, 30, ILI9341_CYAN);

updateKeyboardInputBox();

// 功能控制列 (Y: 68 ~ 96：CLR、DEL、<、>)

tft.fillRoundRect(6, 68, 52, 28, 4, ILI9341_MAROON);

tft.drawRoundRect(6, 68, 52, 28, 4, ILI9341_WHITE);

tft.setTextColor(ILI9341_WHITE);

tft.setTextSize(2);

tft.setCursor(14, 74);

tft.print("CLR");

tft.fillRoundRect(64, 68, 52, 28, 4, ILI9341_RED);

tft.drawRoundRect(64, 68, 52, 28, 4, ILI9341_WHITE);

tft.setCursor(72, 74);

tft.print("DEL");

tft.fillRoundRect(124, 68, 50, 28, 4, ILI9341_BLUE);

tft.drawRoundRect(124, 68, 50, 28, 4, ILI9341_WHITE);

tft.setCursor(143, 74);

tft.print("<");

tft.fillRoundRect(180, 68, 50, 28, 4, ILI9341_BLUE);

tft.drawRoundRect(180, 68, 50, 28, 4, ILI9341_WHITE);

tft.setCursor(199, 74);

tft.print(">");

// 字元按鍵區 (Y: 102 起始)

for (int r = 0; r < 6; r++) {

for (int c = 0; c < 7; c++) {

int idx = r * 7 + c;

String kStr = String(kbKeys[idx]);

if (kStr == "") continue;

int bx = 6 + c * 33;

int by = 102 + r * 36;

int bw = (kStr == "OK") ? 63 : 30;

int bh = 32;

uint16_t btnColor = (kStr == "OK") ? ILI9341_DARKGREEN : ILI9341_DARKGREY;

tft.fillRoundRect(bx, by, bw, bh, 4, btnColor);

tft.drawRoundRect(bx, by, bw, bh, 4, ILI9341_WHITE);

tft.setTextColor(ILI9341_WHITE);

tft.setTextSize(2);

if (kStr == "OK") {

tft.setCursor(bx + 20, by + 8);

} else {

tft.setCursor(bx + 9, by + 8);

}

tft.print(kStr);

}

}

}

// 繪製異常與復歸歷史紀錄頁面 (Page 2)

void drawLogsPage() {

tft.fillScreen(ILI9341_BLACK);

tft.setTextColor(ILI9341_ORANGE);

tft.setTextSize(2);

tft.setCursor(10, 12);

tft.print("Event Logs (");

tft.print(logCount);

tft.print(")");

tft.drawLine(10, 35, 230, 35, ILI9341_WHITE);

if (logCount == 0) {

tft.setTextColor(ILI9341_LIGHTGREY);

tft.setTextSize(2);

tft.setCursor(25, 130);

tft.print("No Events Yet.");

} else {

int yPos = 42;

for (int i = 0; i < logCount && i < 6; i++) {

tft.setTextSize(1);

tft.setCursor(10, yPos);

tft.setTextColor(ILI9341_LIGHTGREY);

tft.print(logs[i].timeStr);

tft.print(" ");

tft.setTextColor(logs[i].isAbnormal ? ILI9341_RED : ILI9341_GREEN);

tft.print(logs[i].status);

tft.setCursor(18, yPos + 12);

tft.setTextColor(ILI9341_WHITE);

tft.print(logs[i].detail);

tft.drawLine(10, yPos + 25, 230, yPos + 25, ILI9341_DARKGREY);

yPos += 34;

}

}

tft.fillRoundRect(12, 276, 93, 36, 5, ILI9341_MAROON);

tft.drawRoundRect(12, 276, 93, 36, 5, ILI9341_WHITE);

tft.setTextColor(ILI9341_WHITE);

tft.setTextSize(2);

tft.setCursor(28, 286);

tft.print("CLEAR");

tft.fillRoundRect(118, 276, 110, 36, 5, ILI9341_BLUE);

tft.drawRoundRect(118, 276, 110, 36, 5, ILI9341_WHITE);

tft.setCursor(148, 286);

tft.print("BACK");

}

// 讀取感測器、判定異常/復歸狀態並刷新主畫面

void updateSensorAndCheckAlarm() {

float t = 0, h = 0;

if (readDHT22(t, h)) {

currentTemp = t;

currentHumi = h;

hasValidSensor = true;

bool tempLow  = (t < tempMin);

bool tempHigh = (t > tempMax);

bool humiLow  = (h < humiMin);

bool humiHigh = (h > humiMax);

bool isAbnormalNow = (tempLow || tempHigh || humiLow || humiHigh);

if (isAbnormalNow && !wasAbnormal) {

String reason = "";

if (tempHigh) reason += "T-HIGH ";

if (tempLow)  reason += "T-LOW ";

if (humiHigh) reason += "H-HIGH ";

if (humiLow)  reason += "H-LOW ";

String detail = "T:" + String(t, 1) + "C H:" + String(h, 1) + "%";

addEventLog(reason, detail, true);

} else if (!isAbnormalNow && wasAbnormal) {

String detail = "Back to T:" + String(t, 1) + "C H:" + String(h, 1) + "%";

addEventLog("RECOVERED", detail, false);

}

wasAbnormal = isAbnormalNow;

if (currentPage == 0) {

tft.fillRect(10, 68, 220, 202, ILI9341_BLACK);

tft.setTextColor(ILI9341_LIGHTGREY);

tft.setTextSize(2);

tft.setCursor(10, 72);

tft.print("Temp(");

tft.print(tempMin, 1);

tft.print("-");

tft.print(tempMax, 1);

tft.print("):");

tft.setTextColor((tempLow || tempHigh) ? ILI9341_RED : ILI9341_GREEN);

tft.setTextSize(3);

tft.setCursor(10, 96);

tft.print(t, 1);

tft.print(" C");

tft.setTextSize(2);

tft.setCursor(10, 128);

if (tempLow || tempHigh) {

tft.setTextColor(ILI9341_WHITE, ILI9341_RED);

tft.print(" [ABNORMAL] ");

} else {

tft.setTextColor(ILI9341_GREEN);

tft.print("Status: OK");

}

tft.setTextColor(ILI9341_LIGHTGREY);

tft.setTextSize(2);

tft.setCursor(10, 166);

tft.print("Humi(");

tft.print((int)humiMin);

tft.print("-");

tft.print((int)humiMax);

tft.print("%):");

tft.setTextColor((humiLow || humiHigh) ? ILI9341_RED : ILI9341_YELLOW);

tft.setTextSize(3);

tft.setCursor(10, 190);

tft.print(h, 1);

tft.print(" %");

tft.setTextSize(2);

tft.setCursor(10, 222);

if (humiLow || humiHigh) {

tft.setTextColor(ILI9341_WHITE, ILI9341_RED);

tft.print(" [ABNORMAL] ");

} else {

tft.setTextColor(ILI9341_GREEN);

tft.print("Status: OK");

}

tft.fillRoundRect(102, 282, 60, 32, 5, isAbnormalNow ? ILI9341_RED : ILI9341_DARKGREY);

tft.drawRoundRect(102, 282, 60, 32, 5, ILI9341_WHITE);

tft.setTextColor(ILI9341_WHITE);

tft.setTextSize(2);

tft.setCursor(114, 290);

tft.print("LOG");

}

} else if (currentPage == 0) {

tft.fillRect(10, 68, 220, 202, ILI9341_BLACK);

tft.setTextColor(ILI9341_RED);

tft.setTextSize(2);

tft.setCursor(10, 110);

tft.print("Sensor Retry...");

}

}

void openKeyboard(int target, const char* title, String currentVal) {

editTarget = target;

editingText = currentVal;

cursorPos = editingText.length();

currentPage = 3;

drawKeyboardPage(title);

}

void handleTouch() {

if (!ctp.touched()) return;

if (millis() - lastTouchTime < 180) return;

lastTouchTime = millis();

TS_Point p = ctp.getPoint();

int tx = 240 - p.x;

int ty = 320 - p.y;

if (currentPage == 0) {

if (tx >= 100 && tx <= 164 && ty >= 278 && ty <= 318) {

currentPage = 2;

drawLogsPage();

} else if (tx >= 168 && tx <= 235 && ty >= 278 && ty <= 318) {

currentPage = 1;

drawSettingsPage();

}

}

else if (currentPage == 1) {

if (tx >= 145 && tx <= 235 && ty >= 2 && ty <= 28) {

currentPage = 4;

drawNetworkPage();

return;

}

if (tx >= 168 && tx <= 234 && ty >= 32 && ty <= 70) {

openKeyboard(0, "Edit Host Name", deviceHostname);

return;

}

bool isMinus = (tx >= 134 && tx <= 182);

bool isPlus  = (tx >= 184 && tx <= 232);

if (ty >= 75 && ty <= 118) {

if (isMinus && tempMin > -10.0) tempMin -= 0.5;

if (isPlus  && tempMin < tempMax - 0.5) tempMin += 0.5;

drawSettingRow(78, "Temp Min:", tempMin, " C", 1);

}

else if (ty >= 121 && ty <= 164) {

if (isMinus && tempMax > tempMin + 0.5) tempMax -= 0.5;

if (isPlus  && tempMax < 60.0) tempMax += 0.5;

drawSettingRow(124, "Temp Max:", tempMax, " C", 1);

}

else if (ty >= 167 && ty <= 210) {

if (isMinus && humiMin > 0.0) humiMin -= 1.0;

if (isPlus  && humiMin < humiMax - 1.0) humiMin += 1.0;

drawSettingRow(170, "Humi Min:", humiMin, " %", 0);

}

else if (ty >= 213 && ty <= 256) {

if (isMinus && humiMax > humiMin + 1.0) humiMax -= 1.0;

if (isPlus  && humiMax < 100.0) humiMax += 1.0;

drawSettingRow(216, "Humi Max:", humiMax, " %", 0);

}

else if (ty >= 268 && ty <= 315 && tx >= 15 && tx <= 225) {

saveConfigToFlash();

currentPage = 0;

drawMainFrame();

}

}

else if (currentPage == 2) {

if (tx >= 10 && tx <= 108 && ty >= 272 && ty <= 316) {

logCount = 0;

drawLogsPage();

}

else if (tx >= 115 && tx <= 232 && ty >= 272 && ty <= 316) {

currentPage = 0;

drawMainFrame();

}

}

else if (currentPage == 3) {

if (ty >= 66 && ty <= 98) {

if (tx >= 4 && tx <= 60) {

editingText = "";

cursorPos = 0;

updateKeyboardInputBox();

} else if (tx >= 62 && tx <= 118) {

if (cursorPos > 0 && editingText.length() > 0) {

editingText.remove(cursorPos - 1, 1);

cursorPos--;

updateKeyboardInputBox();

}

} else if (tx >= 122 && tx <= 176) {

if (cursorPos > 0) {

cursorPos--;

updateKeyboardInputBox();

}

} else if (tx >= 178 && tx <= 234) {

if (cursorPos < editingText.length()) {

cursorPos++;

updateKeyboardInputBox();

}

}

return;

}

if (ty >= 102 && ty <= 318) {

int r = (ty - 102) / 36;

int c = (tx - 6) / 33;

if (r >= 0 && r < 6 && c >= 0 && c < 7) {

if (r == 5 && c >= 5) {

if (editTarget == 0) {

deviceHostname = (editingText.length() == 0) ? getDefaultMacName() : editingText;

currentPage = 1;

drawSettingsPage();

} else {

if (editingText.length() > 0) {

if (editTarget == 1) staticIPStr = editingText;

if (editTarget == 2) gatewayStr  = editingText;

if (editTarget == 3) subnetStr   = editingText;

if (editTarget == 4) dnsStr      = editingText;

if (editTarget == 5) ntpServerIP = editingText;

}

currentPage = 4;

drawNetworkPage();

}

return;

}

int idx = r * 7 + c;

String key = String(kbKeys[idx]);

if (key == "" || key == "OK") return;

int maxLen = (editTarget == 0) ? 16 : 24;

if (editingText.length() < maxLen) {

editingText = editingText.substring(0, cursorPos) + key + editingText.substring(cursorPos);

cursorPos++;

updateKeyboardInputBox();

}

}

}

}

else if (currentPage == 4) {

// 切換 DHCP / STATIC 模式 (Y: 27 ~ 57)

if (tx >= 108 && tx <= 232 && ty >= 27 && ty <= 57) {

useStaticIP = !useStaticIP;

drawNetworkPage();

return;

}

// 5 個網路參數列點擊編輯 (X: 184~234)

if (tx >= 184 && tx <= 234) {

if (useStaticIP && ty >= 62  && ty <= 98)  { openKeyboard(1, "Edit Static IP", staticIPStr); return; }

if (useStaticIP && ty >= 100 && ty <= 136) { openKeyboard(2, "Edit Gateway",   gatewayStr);  return; }

if (useStaticIP && ty >= 138 && ty <= 174) { openKeyboard(3, "Edit Subnet",    subnetStr);   return; }

if (useStaticIP && ty >= 176 && ty <= 212) { openKeyboard(4, "Edit DNS Server", dnsStr);     return; }

if (ty >= 214 && ty <= 250)                { openKeyboard(5, "Edit NTP Server", ntpServerIP); return; }

}

if (tx >= 10 && tx <= 94 && ty >= 270 && ty <= 314) {

currentPage = 1;

drawSettingsPage();

}

else if (tx >= 98 && tx <= 232 && ty >= 270 && ty <= 314) {

saveConfigToFlash();

tft.fillScreen(ILI9341_BLACK);

tft.setTextColor(ILI9341_YELLOW);

tft.setTextSize(2);

tft.setCursor(10, 120);

tft.print("Applying Network...");

connectNetworkAndNTP();

currentPage = 0;

drawMainFrame();

}

}

}

void setup() {

Serial.begin(115200);

loadConfigFromFlash();

spiTFT.begin(TFT_SCK, TFT_MISO, TFT_MOSI, TFT_CS);

tft.begin();

tft.setRotation(0);

tft.fillScreen(ILI9341_BLACK);

tft.setTextColor(ILI9341_YELLOW);

tft.setTextSize(2);

tft.setCursor(10, 46);

tft.print("Connecting Net...");

connectNetworkAndNTP();

Wire.begin(TOUCH_SDA, TOUCH_SCL);

ctp.begin(40);

pinMode(DHTPIN, INPUT_PULLUP);

delay(1500);

drawMainFrame();

}

void loop() {

handleTouch();

if (currentPage == 0 && (millis() - lastClockTime >= 1000)) {

lastClockTime = millis();

updateDateTime();

}

if (millis() - lastReadTime >= 2000 || lastReadTime == 0) {

lastReadTime = millis();

updateSensorAndCheckAlarm();

}

if (millis() - lastSendTime >= 30000) {

lastSendTime = millis();

sendDataToServer();

}

delay(20);

}

