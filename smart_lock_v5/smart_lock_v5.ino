/*
  HE THONG CAP THUOC TU DONG - ESP32-S3 N16R8 CAM  (v5)

  Moi so voi v4:
   - HEN GIO: doc lich tu Firebase (/alarms), den gio -> coi keu + (tuy chon) servo quay.
   - LICH SU QUET: moi lan quet ghi 1 dong vao /history (ten, ket qua, khay, gio) de web hien thi.
   - Khong con phu thuoc DS3231: neu thieu RTC thi dung gio internet (NTP).
   - Camera tu thu lai khi khoi tao that bai.

  Hoat dong:
   - Bam NUT -> chup anh, gui may chu nhan dien khuon mat.
   - Nhan ra NGUOI 1/2/3 -> servo 1/2/3 quay, coi keu 3 tieng.
   - Khong nhan ra -> coi keu 1 tieng dai.

  Arduino IDE: Board "ESP32S3 Dev Module", Flash 16MB, PSRAM "OPI PSRAM",
               Serial Monitor baud 115200.
  Thu vien: Adafruit SSD1306, Adafruit GFX, RTClib, ESP32Servo,
            Firebase Arduino Client Library for ESP8266 and ESP32 (Mobizt).
*/

#include <WiFi.h>
#include <Wire.h>
#include <time.h>
#include <RTClib.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

#include <Firebase_ESP_Client.h>
#include "addons/TokenHelper.h"
#include "addons/RTDBHelper.h"
#include "esp_camera.h"

// =====================================================
// 1. WIFI + FIREBASE + MAY CHU
// =====================================================
#define WIFI_SSID     "Hieu"
#define WIFI_PASSWORD  "ngochieu"

#define API_KEY        "AIzaSyDMltX6AMupq4DDQqwUPxVEtbySY7c9Mew"
#define DATABASE_URL   "https://pbl3-b2afb-default-rtdb.firebaseio.com/"

// IP may tinh (cung mang WiFi voi ESP32) - co the doi trong trang CapThuoc_Setup
const char* FACE_SERVER_URL = "http://172.20.10.9:5000/recognize";
String faceServerUrl = FACE_SERVER_URL;
Preferences prefs;
const char* FACE_TOKEN      = "9df052e60cc69c5a1e64e27f";
const char* HTTP_SERVER_URL = "http://192.168.1.200/iot_training/php/postData.php";
#define USE_XAMPP false

FirebaseData   fbdo;
FirebaseAuth   auth;
FirebaseConfig config;
bool signupOK = false;

WebServer server(80);   // xem camera: http://<IP ESP32>/

// =====================================================
// 2. CHAN KET NOI
// =====================================================
#define SDA_PIN        20
#define SCL_PIN        21

#define IR_SENSOR_PIN  38
#define IR_DETECTED    LOW

#define BUZZER_PIN     48
#define BUTTON_PIN      1     // nut: GPIO 1 - GND

#define SERVO1_PIN     41
#define SERVO2_PIN     39
#define SERVO3_PIN     40

// Camera (kieu Freenove ESP32-S3 CAM)
#define CAM_PIN_PWDN   -1
#define CAM_PIN_RESET  -1
#define CAM_PIN_XCLK   15
#define CAM_PIN_SIOD    4
#define CAM_PIN_SIOC    5
#define CAM_PIN_D7     16
#define CAM_PIN_D6     17
#define CAM_PIN_D5     18
#define CAM_PIN_D4     12
#define CAM_PIN_D3     10
#define CAM_PIN_D2      8
#define CAM_PIN_D1      9
#define CAM_PIN_D0     11
#define CAM_PIN_VSYNC   6
#define CAM_PIN_HREF    7
#define CAM_PIN_PCLK   13

// =====================================================
// 3. THONG SO HE THONG
// =====================================================
// Ten (phan truoc dau "_" cua ten file anh trong known/). Nguoi 1 -> servo 1, 2 -> servo 2, 3 -> servo 3
const char* PERSON_NAME[3] = {"bn1", "bn2", "bn3"};

#define SERVO_OPEN_ANGLE   180
#define SERVO_CLOSE_ANGLE  0
const uint16_t DISPENSE_HOLD_MS = 1500;

// Hen gio: den gio thi coi keu. Dat true neu muon servo cua khay do cung quay.
const bool ALARM_OPENS_SERVO = true;

const uint32_t BTN_COOLDOWN_MS = 3000;

const bool     IR_AUTO_TRIGGER     = false;
const uint32_t PERSON_HOLD_MS      = 300;
const uint32_t TRIGGER_COOLDOWN_MS = 4000;
const uint32_t CLEAR_REARM_MS      = 1000;

const uint32_t CONTROL_POLL_MS = 2500;    // doc lenh servo/coi tu Firebase
const uint32_t ALARM_POLL_MS   = 10000;   // doc lich hen tu Firebase
const uint32_t FIREBASE_MS     = 5000;
const uint32_t HTTP_MS         = 5000;

#define OLED_W     128
#define OLED_H      64
#define OLED_ADDR 0x3C

#define MAX_ALARMS 10

// =====================================================
// 4. BIEN TOAN CUC
// =====================================================
RTC_DS3231 rtc;
bool rtcOk = false;
Adafruit_SSD1306 display(OLED_W, OLED_H, &Wire, -1);
// Servo tu viet bang LEDC (thay cho thu vien ESP32Servo)
class Servo {
  int pin = -1;
  int ch  = 0;
  static int nextCh;
public:
  void setPeriodHertz(int) {}
  void attach(int p) {
    pin = p;
    ch  = nextCh++;                 // kenh LEDC 0,1,2
    ledcSetup(ch, 50, 14);          // 50Hz, 14 bit
    ledcAttachPin(pin, ch);
  }
  void write(int angle) {
    if (pin < 0) return;
    angle = constrain(angle, 0, 180);
    uint32_t us   = map(angle, 0, 180, 500, 2400);
    uint32_t duty = (uint32_t)(((uint64_t)us * 16383) / 20000);
    ledcWrite(ch, duty);
  }
};
int Servo::nextCh = 0;
Servo servos[3];
const uint8_t SERVO_PINS[3] = {SERVO1_PIN, SERVO2_PIN, SERVO3_PIN};
bool servoOpen[3]  = {false, false, false};
bool buzzerState   = false;

bool oledOk   = false;
bool cameraOK = false;

enum FaceResult { FACE_OK, FACE_NO_MATCH, FACE_NET_ERROR, FACE_CAM_ERROR };

// Nut bam (ngat)
uint32_t lastScanAt = 0;
volatile bool     btnFlag  = false;
volatile uint32_t btnIsrAt = 0;

void IRAM_ATTR onButton() {
  uint32_t t = millis();
  if (t - btnIsrAt > 200) {
    btnIsrAt = t;
    btnFlag = true;
  }
}

// Cam bien nguoi / roi thuoc (ngat + debounce)
volatile bool irEdgeFlag = false;
void IRAM_ATTR onIR() {
  irEdgeFlag = true;
}
bool     irPrev        = false;
bool     armed         = true;
uint32_t irSince       = 0;
uint32_t irClearSince  = 0;
uint32_t lastTriggerAt = 0;

// OLED
uint32_t msgUntil = 0;
uint8_t  lastSec  = 255;

// Timer
uint32_t controlPrevMs = 0, alarmPollMs = 0, alarmChkMs = 0, fbPrevMs = 0, httpPrevMs = 0;

// Hen gio
struct Alarm {
  uint8_t  h, m;
  uint8_t  tray;          // 0 = tat ca khay, 1..3 = khay tuong ung
  uint32_t firedStamp;    // phut (unix/60) da keu, tranh keu lap
};
Alarm alarms[MAX_ALARMS];
int alarmCount = 0;
String alarmRaw = "";

// =====================================================
// KHAI BAO HAM
// =====================================================
void oledMsg(const String& l1, const String& l2 = "", const String& l3 = "", const String& l4 = "");
void showMessage(const String& l1, const String& l2, const String& l3, uint32_t ms);

// =====================================================
// TIEN ICH
// =====================================================
void beep(uint8_t n, uint16_t onMs = 150, uint16_t offMs = 120) {
  for (uint8_t i = 0; i < n; i++) {
    digitalWrite(BUZZER_PIN, HIGH);
    delay(onMs);
    digitalWrite(BUZZER_PIN, LOW);
    if (i < n - 1) delay(offMs);
  }
}

void formatTime(DateTime d, char* out) {   // out >= 25 byte
  snprintf(out, 25, "%04d-%02d-%02d %02d:%02d:%02d",
           d.year(), d.month(), d.day(), d.hour(), d.minute(), d.second());
}

// Gio hien tai: uu tien DS3231 neu hop le, neu sai/loi thi dung gio internet
DateTime nowTime() {
  if (rtcOk) {
    DateTime d = rtc.now();
    if (d.year() >= 2024 && d.year() <= 2099 &&
        d.month() >= 1 && d.month() <= 12 &&
        d.day() >= 1 && d.day() <= 31 &&
        d.hour() <= 23 && d.minute() <= 59 && d.second() <= 59) {
      return d;
    }
  }
  struct tm t;
  if (getLocalTime(&t, 50)) {
    return DateTime(t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec);
  }
  return DateTime(2000, 1, 1, 0, 0, 0);
}

int personIndex(const String& who) {
  for (int i = 0; i < 3; i++) {
    if (who.equalsIgnoreCase(PERSON_NAME[i])) return i;
  }
  return -1;
}

// =====================================================
// OLED
// =====================================================
void drawClock(DateTime d) {
  if (!oledOk) return;
  char buf[12];
  display.clearDisplay();
  display.setTextSize(2);
  snprintf(buf, sizeof(buf), "%02d:%02d:%02d", d.hour(), d.minute(), d.second());
  display.setCursor(16, 14);
  display.print(buf);
  display.setTextSize(1);
  snprintf(buf, sizeof(buf), "%02d/%02d/%04d", d.day(), d.month(), d.year());
  display.setCursor(34, 44);
  display.print(buf);
  display.display();
}

void oledMsg(const String& l1, const String& l2, const String& l3, const String& l4) {
  if (!oledOk) return;
  const String* L[4] = {&l1, &l2, &l3, &l4};
  display.clearDisplay();
  display.setTextSize(1);
  for (int i = 0; i < 4; i++) {
    if (L[i]->length()) {
      display.setCursor(0, 4 + i * 15);
      display.print(*L[i]);
    }
  }
  display.display();
}

void showMessage(const String& l1, const String& l2, const String& l3, uint32_t ms) {
  oledMsg(l1, l2, l3);
  msgUntil = millis() + ms;
}

// =====================================================
// CAMERA
// =====================================================
bool initCamera() {
    camera_config_t c = {};
    c.ledc_channel = LEDC_CHANNEL_7;   // tranh dung hang voi servo (ESP32Servo dung timer 0-2)
    c.ledc_timer   = LEDC_TIMER_3;
    c.pin_d0 = CAM_PIN_D0; c.pin_d1 = CAM_PIN_D1; c.pin_d2 = CAM_PIN_D2; c.pin_d3 = CAM_PIN_D3;
    c.pin_d4 = CAM_PIN_D4; c.pin_d5 = CAM_PIN_D5; c.pin_d6 = CAM_PIN_D6; c.pin_d7 = CAM_PIN_D7;
    c.pin_xclk = CAM_PIN_XCLK; c.pin_pclk = CAM_PIN_PCLK;
    c.pin_vsync = CAM_PIN_VSYNC; c.pin_href = CAM_PIN_HREF;
    c.pin_sccb_sda = CAM_PIN_SIOD; c.pin_sccb_scl = CAM_PIN_SIOC;
    c.pin_pwdn = CAM_PIN_PWDN; c.pin_reset = CAM_PIN_RESET;
    c.xclk_freq_hz = 6000000;          // Ha xuong 6MHz de triet tieu nhieu tren cap FFC dai
    c.pixel_format = PIXFORMAT_JPEG;
    c.frame_size   = FRAMESIZE_QVGA;
    c.jpeg_quality = 16;
    c.fb_count     = 2;
    c.fb_location  = CAMERA_FB_IN_PSRAM;
    c.grab_mode    = CAMERA_GRAB_LATEST;

  esp_err_t err = esp_camera_init(&c);
  if (err != ESP_OK) {
    esp_camera_deinit();
    delay(100);
    c.xclk_freq_hz = 6000000;
    err = esp_camera_init(&c);
  }
  if (err != ESP_OK) {
    Serial.printf("esp_camera_init loi: 0x%x\n", err);
    return false;
  }

 sensor_t* s = esp_camera_sensor_get();
if (s) {
  Serial.printf("Cam sensor PID: 0x%x\n", s->id.PID);

  if (s->id.PID == 0x3640) {
    s->set_reg(s, 0x11, 0x3F, 0x01); // Chia doi xung PCLK cho OV3640
    delay(20);
    s->set_reg(s, 0x307C, 0x02, 0x02); // Ep bat bit lat doc (VFLIP) tren thanh ghi OV3640
  }

  s->set_vflip(s, 1);        // Lat doc 180 do cho dung chieu
  delay(20);
  s->set_vflip(s, 1);
  s->set_hmirror(s, 0);      // OV5640 mac dinh 0 (neu nguoc trai-phai thi doi thanh 1)

  s->set_brightness(s, 0);
  s->set_saturation(s, -1);
  s->set_whitebal(s, 1);
  s->set_awb_gain(s, 1);
  s->set_wb_mode(s, 0);
  s->set_exposure_ctrl(s, 1);
  s->set_aec2(s, 1);
  s->set_gain_ctrl(s, 1);
  delay(50);
}
  Serial.println("Camera san sang.");
  return true;
}

FaceResult recognizeFace(String& who, int& trayIdx) {
  trayIdx = -1;
  for (int i = 0; i < 2; i++) {
    camera_fb_t* t = esp_camera_fb_get();
    if (t) esp_camera_fb_return(t);
  }

  camera_fb_t* fb = esp_camera_fb_get();
  if (!fb) return FACE_CAM_ERROR;

  WiFiClientSecure client;
  HTTPClient http;
  if (faceServerUrl.startsWith("https://")) {
    client.setInsecure();
    client.setTimeout(15);
    http.begin(client, faceServerUrl);
  } else {
    http.begin(faceServerUrl);
  }
  http.setTimeout(15000);
  http.addHeader("Content-Type", "image/jpeg");
  http.addHeader("ngrok-skip-browser-warning", "true");
  if (strlen(FACE_TOKEN) > 0) http.addHeader("X-Token", FACE_TOKEN);
  int code = http.POST(fb->buf, fb->len);
  String body = (code == 200) ? http.getString() : "";
  http.end();
  esp_camera_fb_return(fb);

  if (code != 200) {
    Serial.printf("HTTP loi: %d\n", code);
    return FACE_NET_ERROR;
  }
  body.trim();
  if (body.startsWith("OK:")) {
    String payload = body.substring(3);
    payload.trim();
    int sep = payload.indexOf(':');
    if (sep > 0) {
      who = payload.substring(0, sep);
      int t = payload.substring(sep + 1).toInt();
      if (t >= 1 && t <= 3) trayIdx = t - 1;
    } else {
      who = payload;
    }
    who.trim();
    return FACE_OK;
  }
  return FACE_NO_MATCH;
}

// =====================================================
// WEB XEM CAMERA
// =====================================================
void handleRoot() {
  String html =
    "<!DOCTYPE html><html><head><meta charset='UTF-8'>"
    "<meta name='viewport' content='width=device-width, initial-scale=1.0'>"
    "<title>Camera ESP32-S3</title>"
    "<style>body{font-family:Arial;text-align:center;background:#f2f2f2}"
    "img{width:90%;max-width:640px;border-radius:12px}</style></head><body>"
    "<h2>CAMERA ESP32-S3</h2>";
  if (cameraOK) {
    html += "<img id='v' src='/capture'>"
            "<script>setInterval(function(){document.getElementById('v').src="
            "'/capture?t='+Date.now();},1000);</script>";
  } else {
    html += "<h3>Camera chua hoat dong</h3>";
  }
  html += "</body></html>";
  server.send(200, "text/html", html);
}

void handleCapture() {
  if (!cameraOK) { server.send(500, "text/plain", "Camera khong san sang"); return; }
  camera_fb_t* fb = esp_camera_fb_get();
  if (!fb) { server.send(500, "text/plain", "Capture failed"); return; }
  server.sendHeader("Access-Control-Allow-Origin", "*");
  server.send_P(200, "image/jpeg", (const char*)fb->buf, fb->len);
  esp_camera_fb_return(fb);
}

// =====================================================
// SERVO
// =====================================================
void dispenseTray(int i) {
  Serial.printf("-> MO SERVO %d\n", i + 1);
  servos[i].write(SERVO_OPEN_ANGLE);
  servoOpen[i] = true;
  delay(DISPENSE_HOLD_MS);
  servos[i].write(SERVO_CLOSE_ANGLE);
  servoOpen[i] = false;
  delay(500);
}

// =====================================================
// FIREBASE
// =====================================================
void sendCameraURL() {
  if (!Firebase.ready() || !signupOK) return;
  String url = "http://" + WiFi.localIP().toString() + "/capture";
  if (Firebase.RTDB.setString(&fbdo, "/camera/image_url", url)) {
    Serial.println("Firebase camera URL: " + url);
  }
  Firebase.RTDB.setString(&fbdo, "/camera/person", "CHUA_NHAN_DIEN");
}

// Ghi su kien nhan dien gan nhat. tray = 0..2 neu co mo servo, -1 neu khong
void fbLogEvent(const String& person, int tray, DateTime d) {
  if (!Firebase.ready() || !signupOK) return;
  char timeStr[25];
  formatTime(d, timeStr);

  FirebaseJson json;
  json.set("camera/person", person);
  json.set("camera/last_time", timeStr);
  if (tray >= 0) {
    json.set(String("control/servo") + (tray + 1), "CLOSE");
    json.set("medicine/last_dispense/tray", tray + 1);
    json.set("medicine/last_dispense/person", person);
    json.set("medicine/last_dispense/time", timeStr);
  }
  if (!Firebase.RTDB.updateNode(&fbdo, "/", &json)) {
    Serial.println("Firebase log loi: " + fbdo.errorReason());
  }
}

// Them 1 dong vao lich su: /history/<key tu sinh>
// result: "OK" (mo khay), "DENIED" (khong nhan ra), "UNASSIGNED" (nhan ra nhung chua gan khay), "ALARM"
void fbLogHistory(const String& name, const char* result, int tray, DateTime d) {
  if (!Firebase.ready() || !signupOK) return;
  char timeStr[25];
  formatTime(d, timeStr);

  FirebaseJson json;
  json.set("name", name);
  json.set("result", result);
  json.set("tray", tray);
  json.set("time", timeStr);
  if (!Firebase.RTDB.pushJSON(&fbdo, "/history", &json)) {
    Serial.println("Firebase history loi: " + fbdo.errorReason());
  }
}

void sendFirebaseData(DateTime d, bool coNguoi) {
  if (!Firebase.ready() || !signupOK) return;
  char timeStr[25];
  formatTime(d, timeStr);

  FirebaseJson json;
  json.set("sensor_data/timestamp", timeStr);
  json.set("sensor_data/ir_status", coNguoi ? "CO" : "KHONG");
  json.set("sensor_data/detected", coNguoi);
  json.set("control/rtc", timeStr);
  json.set("control/ir", coNguoi ? 1 : 0);
  json.set("medicine/tray1", servoOpen[0] ? "OPEN" : "CLOSE");
  json.set("medicine/tray2", servoOpen[1] ? "OPEN" : "CLOSE");
  json.set("medicine/tray3", servoOpen[2] ? "OPEN" : "CLOSE");

  if (!Firebase.RTDB.updateNode(&fbdo, "/", &json)) {
    Serial.println("Firebase gui loi: " + fbdo.errorReason());
  }
}

void readControl() {
  if (!Firebase.ready()) return;

  if (Firebase.RTDB.getJSON(&fbdo, "/control")) {
    FirebaseJson& json = fbdo.jsonObject();
    FirebaseJsonData d;
    bool changed = false;
    const char* keys[3] = {"servo1", "servo2", "servo3"};
    for (int i = 0; i < 3; i++) {
      if (json.get(d, keys[i])) {
        String v = d.to<String>();
        v.toUpperCase();
        if (v == "OPEN" && !servoOpen[i]) {
          servos[i].write(SERVO_OPEN_ANGLE);
          servoOpen[i] = true;
          changed = true;
          Serial.printf("SERVO %d: OPEN\n", i + 1);
        } else if (v == "CLOSE" && servoOpen[i]) {
          servos[i].write(SERVO_CLOSE_ANGLE);
          servoOpen[i] = false;
          changed = true;
          Serial.printf("SERVO %d: CLOSE\n", i + 1);
        }
      }
    }
    if (json.get(d, "buzzer")) {
      bool v = d.to<bool>();
      if (v != buzzerState) {
        buzzerState = v;
        digitalWrite(BUZZER_PIN, buzzerState ? HIGH : LOW);
        Serial.println(buzzerState ? "BUZZER: ON" : "BUZZER: OFF");
      }
    }
    if (changed) {
      sendFirebaseData(nowTime(), digitalRead(IR_SENSOR_PIN) == IR_DETECTED);
      fbPrevMs = millis();
    }
  }
}

// =====================================================
// HEN GIO
// Web ghi chuoi vao /alarms dang "HH:MM,khay;HH:MM,khay"  (khay = all | 1 | 2 | 3)
// Vd: "08:00,all;13:53,1"
// =====================================================
void parseAlarms(const String& s) {
  Alarm tmp[MAX_ALARMS];
  int n = 0;
  int start = 0;
  while (start < (int)s.length() && n < MAX_ALARMS) {
    int end = s.indexOf(';', start);
    if (end < 0) end = s.length();
    String item = s.substring(start, end);
    start = end + 1;

    int colon = item.indexOf(':');
    int comma = item.indexOf(',');
    if (colon < 1 || comma < colon) continue;

    int h = item.substring(0, colon).toInt();
    int m = item.substring(colon + 1, comma).toInt();
    String tr = item.substring(comma + 1);
    tr.trim();
    int tray = (tr == "all") ? 0 : tr.toInt();
    if (h < 0 || h > 23 || m < 0 || m > 59 || tray < 0 || tray > 3) continue;

    tmp[n].h = h;
    tmp[n].m = m;
    tmp[n].tray = tray;
    tmp[n].firedStamp = 0;
    // giu lai moc "da keu" neu lich nay da co tu truoc
    for (int j = 0; j < alarmCount; j++) {
      if (alarms[j].h == h && alarms[j].m == m && alarms[j].tray == tray) {
        tmp[n].firedStamp = alarms[j].firedStamp;
      }
    }
    n++;
  }
  for (int i = 0; i < n; i++) alarms[i] = tmp[i];
  alarmCount = n;
}

void pollAlarms() {
  if (!Firebase.ready()) return;
  if (Firebase.RTDB.getString(&fbdo, "/alarms")) {
    String s = fbdo.stringData();
    if (s != alarmRaw) {
      alarmRaw = s;
      parseAlarms(s);
      Serial.printf("Lich hen: %d muc (%s)\n", alarmCount, s.c_str());
    }
  } else if (fbdo.dataType() == "null") {
    if (alarmRaw.length() > 0 || alarmCount > 0) {
      alarmRaw = "";
      alarmCount = 0;
      Serial.println("Lich hen: da xoa het");
    }
  }
}
void fireAlarm(int idx, DateTime now) {
  Alarm& a = alarms[idx];
  String trayTxt = (a.tray == 0) ? String("tat ca khay") : String("khay ") + a.tray;
  Serial.printf("=== BAO THUC %02d:%02d - %s ===\n", a.h, a.m, trayTxt.c_str());
  oledMsg("DEN GIO UONG THUOC", trayTxt);

  beep(6, 300, 200);

  if (ALARM_OPENS_SERVO) {
    for (int i = 0; i < 3; i++) {
      if (a.tray == 0 || a.tray == i + 1) {
        Serial.printf("-> MO SERVO %d (bao thuc)\n", i + 1);
        servos[i].write(SERVO_OPEN_ANGLE);
        servoOpen[i] = true;
      }
    }
    delay(DISPENSE_HOLD_MS);
    for (int i = 0; i < 3; i++) {
      if (a.tray == 0 || a.tray == i + 1) {
        servos[i].write(SERVO_CLOSE_ANGLE);
        servoOpen[i] = false;
      }
    }
    delay(300);
  }

  showMessage("Den gio uong thuoc", trayTxt, "", 4000);
  fbLogHistory("Bao thuc", "ALARM", a.tray, now);
}

void checkAlarms(DateTime now) {
  if (now.year() < 2024) return;               // chua co gio hop le
  uint32_t stamp = now.unixtime() / 60;
  for (int i = 0; i < alarmCount; i++) {
    if (alarms[i].h == now.hour() && alarms[i].m == now.minute() && alarms[i].firedStamp != stamp) {
      alarms[i].firedStamp = stamp;
      fireAlarm(i, now);
    }
  }
}

// =====================================================
// HTTP XAMPP
// =====================================================
void sendHTTPData(DateTime d, bool coNguoi) {
  if (!USE_XAMPP) return; 
  if (WiFi.status() != WL_CONNECTED) return;

  char timeStr[25];
  formatTime(d, timeStr);

  String json = "{\"thoi_gian_rtc\":\"";
  json += timeStr;
  json += "\",\"cam_bien_hong_ngoai\":";
  json += coNguoi ? "1" : "0";
  json += "}";

  HTTPClient http;
  http.begin(HTTP_SERVER_URL);
  http.setTimeout(3000);
  http.addHeader("Content-Type", "application/json");
  int code = http.POST(json);
  if (code > 0) {
    Serial.printf("XAMPP HTTP %d\n", code);
  } else {
    Serial.println("XAMPP loi: " + http.errorToString(code));
  }
  http.end();
}

// =====================================================
// CAM BIEN NGUOI (tuy chon)
// =====================================================
bool checkPerson(bool coNguoi) {
  uint32_t t = millis();
  if (coNguoi) {
    if (!irPrev) irSince = t;
    irPrev = true;
    if (armed && t - irSince >= PERSON_HOLD_MS && t - lastTriggerAt >= TRIGGER_COOLDOWN_MS) {
      armed = false;
      return true;
    }
  } else {
    if (irPrev) irClearSince = t;
    irPrev = false;
    if (!armed && t - irClearSince >= CLEAR_REARM_MS) armed = true;
  }
  return false;
}

// =====================================================
// NHAN DIEN KHUON MAT (goi khi bam nut)
// =====================================================
void doRecognition() {
  Serial.println("\n-> Bat dau nhan dien...");

  if (!cameraOK) {
    Serial.println("Camera chua san sang, thu khoi tao lai...");
    esp_camera_deinit();
    cameraOK = initCamera();
  }
  if (!cameraOK) {
    Serial.println("LOI: Camera chua san sang.");
    showMessage("Camera loi!", "Khong nhan dien duoc", "", 2000);
    beep(1, 400);
    return;
  }
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("LOI: Mat ket noi WiFi.");
    showMessage("Mat ket noi mang", "Khong nhan dien duoc", "", 2000);
    beep(1, 400);
    return;
  }

  oledMsg("Nhin vao camera", "Giu yen...");
  delay(800);

  String who;
  int idx = -1;
  FaceResult r = recognizeFace(who, idx);
  DateTime now = nowTime();

  if (r == FACE_OK) {
    if (idx < 0 || idx > 2) idx = personIndex(who);
    if (idx >= 0) {
      Serial.printf("=> DUNG: %s -> servo %d\n", who.c_str(), idx + 1);
      beep(3);
      oledMsg("Xin chao " + who, String("Mo khay ") + (idx + 1));
      dispenseTray(idx);
      showMessage("Xin chao " + who, String("Da mo khay ") + (idx + 1), "Hay lay thuoc!", 3000);
      fbLogEvent(who, idx, now);
      fbLogHistory(who, "OK", idx + 1, now);
    } else {
      Serial.println("=> Nhan ra '" + who + "' nhung chua gan servo (kiem tra PERSON_NAME)");
      showMessage("Xin chao " + who, "Chua duoc cap khay", "", 2500);
      beep(1, 400);
      fbLogEvent(who, -1, now);
      fbLogHistory(who, "UNASSIGNED", 0, now);
    }
  } else if (r == FACE_NO_MATCH) {
    Serial.println("=> SAI: Khong nhan ra khuon mat");
    showMessage("KHONG NHAN RA", "Khong mo khay", "", 2000);
    beep(1, 400);
    fbLogEvent("KHONG_NHAN_RA", -1, now);
    fbLogHistory("KHONG_NHAN_RA", "DENIED", 0, now);
  } else if (r == FACE_NET_ERROR) {
    Serial.println("=> LOI: Khong ket noi duoc may chu nhan dien");
    showMessage("Loi may chu!", "Thu lai sau", "", 2000);
    beep(1, 400);
  } else {
    Serial.println("=> LOI: Khong chup duoc anh");
    showMessage("Loi camera!", "Thu lai sau", "", 2000);
    beep(1, 400);
  }
}

// =====================================================
// PORTAL CAU HINH WIFI (khi doi mat khau / giu nut luc bat)
// =====================================================
void drawSetupQR() {
  if (!oledOk) return;
  // Tang tan so quet SSD1306 len toi da de camera dien thoai khong bi soc nhieu
  display.ssd1306_command(SSD1306_SETDISPLAYCLOCKDIV);
  display.ssd1306_command(0xF0);
  display.dim(false);
  // Ma QR 25x25 cho "http://192.168.4.1"
  static const uint32_t qrRows[25] = {
    0x1FD437F, 0x1058A41, 0x175225D, 0x174985D, 0x1759F5D,
    0x1057641, 0x1FD557F, 0x0012300, 0x0471077, 0x028B861,
    0x18C7577, 0x04BDDF2, 0x146676B, 0x08AE4E9, 0x15D09B7,
    0x090E2EA, 0x16F93F8, 0x001791F, 0x1FD7753, 0x1045F1B,
    0x17465F1, 0x174A794, 0x1758B99, 0x104E19A, 0x1FC91E3
  };
  display.clearDisplay();
  // Nen trang 58x58 ben trai (chua vien trang 4px quanh ma QR 50x50)
  display.fillRect(2, 3, 58, 58, SSD1306_WHITE);
  for (int r = 0; r < 25; r++) {
    for (int c = 0; c < 25; c++) {
      if ((qrRows[r] >> (24 - c)) & 1) {
        display.fillRect(6 + c * 2, 7 + r * 2, 2, 2, SSD1306_BLACK);
      }
    }
  }
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(64, 4);  display.print("Quet QR");
  display.setCursor(64, 15); display.print("cai WiFi:");
  display.setCursor(64, 29); display.print("CapThuoc");
  display.setCursor(64, 39); display.print("_Setup");
  display.setCursor(64, 52); display.print("192.168.4.1");
  display.display();
}

void startWifiPortal(const String& curSsid, const String& curPass) {
  Serial.println("\n>>> CHE DO CAI DAT WIFI: Ket noi WiFi 'CapThuoc_Setup', mo http://192.168.4.1 <<<");
  drawSetupQR();
  beep(2, 120, 100);

  WiFi.mode(WIFI_AP_STA);
  WiFi.disconnect();
  delay(100);
  int nNet = WiFi.scanNetworks();
  String opts = "";
  for (int i = 0; i < nNet; i++) {
    String s = WiFi.SSID(i);
    if (s.length()) {
      opts += "<option value='" + s + "'" + (s == curSsid ? " selected" : "") + ">" + s + " (" + WiFi.RSSI(i) + "dBm)</option>";
    }
  }

  WiFi.mode(WIFI_AP);
  WiFi.softAP("CapThuoc_Setup");
  IPAddress apIP = WiFi.softAPIP();

  DNSServer dns;
  dns.start(53, "*", apIP);

  WebServer portal(80);
  auto sendForm = [&]() {
    String html =
      "<!DOCTYPE html><html><head><meta charset='UTF-8'>"
      "<meta name='viewport' content='width=device-width,initial-scale=1'>"
      "<title>Cai dat WiFi - Cap Thuoc</title>"
      "<style>body{font-family:Arial;max-width:420px;margin:24px auto;padding:16px;background:#f8fafc}"
      "h2{color:#1e293b}label{display:block;margin-top:12px;font-weight:bold;font-size:14px}"
      "input,select{width:100%;padding:10px;margin-top:4px;box-sizing:border-box;border:1px solid #cbd5e1;border-radius:8px}"
      "button{width:100%;margin-top:18px;padding:12px;background:#4f46e5;color:#fff;border:0;border-radius:8px;font-size:16px;font-weight:bold}</style></head><body>"
      "<h2>Cai dat WiFi &amp; Server</h2>"
      "<form method='POST' action='/save'>"
      "<label>Chon WiFi co san</label>"
      "<select onchange=\"document.getElementById('ssid').value=this.value\">"
      "<option value=''>-- Chon WiFi --</option>" + opts + "</select>"
      "<label>Ten WiFi (SSID)</label>"
      "<input id='ssid' name='ssid' value='" + curSsid + "' required>"
      "<label>Mat khau WiFi</label>"
      "<input name='pass' type='password' value='" + curPass + "' placeholder='Nhap mat khau moi'>"
      "<label>Link Server Nhan Dien (tuỳ chon)</label>"
      "<input name='face' value='" + faceServerUrl + "'>"
      "<button type='submit'>Luu &amp; Khoi dong lai</button>"
      "</form></body></html>";
    portal.send(200, "text/html", html);
  };

  portal.on("/", HTTP_GET, sendForm);
  portal.on("/save", HTTP_POST, [&]() {
    String ns = portal.arg("ssid"); ns.trim();
    String np = portal.arg("pass");
    String nf = portal.arg("face"); nf.trim();
    if (ns.length() > 0) {
      prefs.begin("wifi", false);
      prefs.putString("ssid", ns);
      prefs.putString("pass", np);
      if (nf.length() > 0) prefs.putString("face", nf);
      prefs.end();
      portal.send(200, "text/html", "<html><meta charset='UTF-8'><body><h3>Da luu WiFi: " + ns + "</h3><p>ESP32 dang khoi dong lai...</p></body></html>");
      Serial.println("Da luu WiFi moi (" + ns + "), khoi dong lai...");
      delay(1500);
      ESP.restart();
    } else {
      portal.send(400, "text/plain", "Thieu ten WiFi");
    }
  });
  portal.onNotFound(sendForm);
  portal.begin();

  while (true) {
    dns.processNextRequest();
    portal.handleClient();
    delay(5);
  }
}

// =====================================================
// SETUP
// =====================================================
void setup() {
  Serial.begin(115200);
  delay(1000);
  Serial.println("\n>>> HE THONG CAP THUOC TU DONG (v5) <<<");
  Serial.printf("PSRAM: %s, free: %d\n", psramFound() ? "CO" : "KHONG", ESP.getFreePsram());
  for (int i = 0; i < 3; i++) {
    Serial.printf("Nguoi %d: %s -> servo %d (chan %d)\n", i + 1, PERSON_NAME[i], i + 1, SERVO_PINS[i]);
  }

  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, LOW);
  pinMode(IR_SENSOR_PIN, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(IR_SENSOR_PIN), onIR, CHANGE);
  pinMode(BUTTON_PIN, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(BUTTON_PIN), onButton, FALLING);

  // ---- I2C: DS3231 truoc, OLED sau ----
  Wire.begin(SDA_PIN, SCL_PIN);
  Wire.setClock(100000);
  delay(100);

  for (int i = 0; i < 5 && !rtcOk; i++) {
    rtcOk = rtc.begin();
    if (!rtcOk) delay(200);
  }
  if (rtcOk) {
    Serial.println("DS3231 OK!");
  } else {
    Serial.println("CANH BAO: khong tim thay DS3231, se dung gio internet");
  }

  Wire.beginTransmission(OLED_ADDR);
  bool oledPresent = (Wire.endTransmission() == 0);
  oledOk = oledPresent && display.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR);
  if (oledOk) {
    display.setTextColor(SSD1306_WHITE);
    oledMsg("Dang khoi dong...");
  } else {
    Serial.println("Khong co OLED (bo qua)");
  }

  // ---- Camera (khoi tao truoc servo de tranh sut ap) ----
  delay(300);
  for (int i = 0; i < 3 && !cameraOK; i++) {
    cameraOK = initCamera();
    if (!cameraOK) {
      esp_camera_deinit();
      Serial.printf("Thu lai camera lan %d...\n", i + 2);
      delay(500);
    }
  }
  if (!cameraOK) {
    Serial.println("LOI: Khoi tao camera that bai!");
    oledMsg("LOI CAMERA!");
    delay(1500);
  }

  // ---- Servo ----
  for (int i = 0; i < 3; i++) {
    servos[i].setPeriodHertz(50);
    servos[i].attach(SERVO_PINS[i]);
    servos[i].write(SERVO_CLOSE_ANGLE);
    Serial.printf("Servo %d OK (chan %d)\n", i + 1, SERVO_PINS[i]);
    delay(400);
  }
  Serial.println("3 Servo OK!");

  // ---- WiFi (doc tu Flash; neu ban sua WIFI_SSID/PASS trong code va nap lai -> tu cap nhat theo code) ----
  prefs.begin("wifi", false);
  if (prefs.getString("c_ssid", "") != WIFI_SSID || prefs.getString("c_pass", "") != WIFI_PASSWORD) {
    prefs.putString("ssid", WIFI_SSID);
    prefs.putString("pass", WIFI_PASSWORD);
    prefs.putString("c_ssid", WIFI_SSID);
    prefs.putString("c_pass", WIFI_PASSWORD);
  }
  if (prefs.getString("c_face", "") != FACE_SERVER_URL) {
    prefs.putString("face", FACE_SERVER_URL);
    prefs.putString("c_face", FACE_SERVER_URL);
  }
  String wifiSsid = prefs.getString("ssid", WIFI_SSID);
  String wifiPass = prefs.getString("pass", WIFI_PASSWORD);
  faceServerUrl   = prefs.getString("face", FACE_SERVER_URL);
  prefs.end();

  if (digitalRead(BUTTON_PIN) == LOW) {
    Serial.println("Giu nut luc khoi dong -> mo trang cai dat WiFi!");
    startWifiPortal(wifiSsid, wifiPass);
  }

  Serial.println("Bat dau WiFi: " + wifiSsid);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(true);
  WiFi.begin(wifiSsid.c_str(), wifiPass.c_str());
  oledMsg("Dang ket noi WiFi...");
  Serial.print("Dang ket noi WiFi");
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 15000) {
    delay(300);
    Serial.print(".");
  }
  Serial.println();
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("WiFi that bai! Mo che do cai dat CapThuoc_Setup...");
    startWifiPortal(wifiSsid, wifiPass);
  }
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("IP ESP32: " + WiFi.localIP().toString());

    // Kiem tra ket noi toi face_server.py tren may tinh
    {
      String healthUrl = faceServerUrl;
      healthUrl.replace("/recognize", "/health");
      HTTPClient h;
      h.begin(healthUrl);
      h.setTimeout(3000);
      int code = h.GET();
      Serial.printf("Face server health: %d (%s)\n", code, (code == 200) ? "OK" : "KIEM TRA FIREWALL / CHAY face_server.py");
      h.end();
      Serial.printf("Free heap: %d\n", ESP.getFreeHeap());
    }

    // Dong bo gio tu internet (GMT+7)
    configTime(7 * 3600, 0, "pool.ntp.org", "time.google.com", "time.cloudflare.com");
    struct tm t;
    if (getLocalTime(&t, 15000)) {
      if (rtcOk) {
        rtc.adjust(DateTime(t.tm_year + 1900, t.tm_mon + 1, t.tm_mday,
                            t.tm_hour, t.tm_min, t.tm_sec));
      }
      Serial.println("Da dong bo gio tu internet");
    } else {
      Serial.println("Khong lay duoc gio internet");
    }
  } else {
    Serial.println("WiFi that bai! (se tu thu lai)");
  }

  // ---- Firebase ----
  config.api_key      = API_KEY;
  config.database_url = DATABASE_URL;
  if (Firebase.signUp(&config, &auth, "", "")) {
    Serial.println("Firebase dang nhap an danh thanh cong");
    signupOK = true;
  } else {
    Serial.printf("Loi Firebase: %s\n", config.signer.signupError.message.c_str());
  }
  config.token_status_callback = tokenStatusCallback;
  Firebase.begin(&config, &auth);
  Firebase.reconnectWiFi(true);

  // ---- Web xem camera ----
  server.on("/", HTTP_GET, handleRoot);
  server.on("/capture", HTTP_GET, handleCapture);
  server.begin();
  Serial.println("Xem camera: http://" + WiFi.localIP().toString() + "/");

  delay(500);
  sendCameraURL();
  pollAlarms();

  drawClock(nowTime());
  Serial.println("\n>>> HE THONG SAN SANG - BAM NUT DE NHAN DIEN <<<");
}

// =====================================================
// LOOP
// =====================================================
void loop() {
  server.handleClient();

  DateTime now = nowTime();
  bool coNguoi = (digitalRead(IR_SENSOR_PIN) == IR_DETECTED);

  static bool lastIr = false;
  if (irEdgeFlag || coNguoi != lastIr) {
    irEdgeFlag = false;
    if (coNguoi != lastIr) {
      lastIr = coNguoi;
      Serial.println(coNguoi ? "CAM BIEN: CO NGUOI LAY THUOC" : "CAM BIEN: CHUA CO NGUOI LAY");
      sendFirebaseData(now, coNguoi);
      fbPrevMs = millis();
    }
  }

  // ---- Bam nut -> nhan dien (chong nhieu: xac nhan nut giu >= 30ms) ----
  if (btnFlag) {
    btnFlag = false;
    delay(30);
    if (digitalRead(BUTTON_PIN) == LOW) {
      Serial.println("NUT: DA BAM");
      if (millis() - lastScanAt > BTN_COOLDOWN_MS) {
        doRecognition();
        lastScanAt = millis();
      }
    }
  }

  // ---- (Tuy chon) cam bien nguoi tu nhan dien ----
  if (IR_AUTO_TRIGGER && checkPerson(coNguoi)) {
    doRecognition();
    lastTriggerAt = millis();
  }

  uint32_t ms = millis();

  // ---- Kiem tra hen gio moi giay ----
  if (ms - alarmChkMs >= 1000) {
    alarmChkMs = ms;
    checkAlarms(now);
  }

  // ---- Doc lich hen tu Firebase ----
  if (ms - alarmPollMs >= ALARM_POLL_MS) {
    alarmPollMs = ms;
    pollAlarms();
  }

  // ---- Doc lenh tu xa ----
  if (ms - controlPrevMs >= CONTROL_POLL_MS) {
    controlPrevMs = ms;
    readControl();
  }

  // ---- Gui trang thai len Firebase ----
  if (ms - fbPrevMs >= FIREBASE_MS) {
    fbPrevMs = ms;
    sendFirebaseData(now, coNguoi);
  }

  // ---- Gui len XAMPP ----
  if (ms - httpPrevMs >= HTTP_MS) {
    httpPrevMs = ms;
    sendHTTPData(now, coNguoi);
  }

  // ---- OLED ----
  ms = millis();
  if (msgUntil && (int32_t)(ms - msgUntil) >= 0) {
    msgUntil = 0;
    lastSec = 255;
  }
  if (!msgUntil && now.second() != lastSec) {
    lastSec = now.second();
    drawClock(now);
  }

  delay(10);
}
