/*
 * GateX - RFID access control and attendance system
 * -------------------------------------------------
 * Board: ESP32 (classic) with a 240x320 TFT touchscreen and an MFRC522 reader
 *
 * No credentials are stored in this file. WiFi is set on the touchscreen,
 * the cloud endpoint and the Telegram bot are set on the local setup page.
 * The TFT pins are set in User_Setup.h of the TFT_eSPI library.
 */

// ===================== DEFAULT CLOUD CONFIG =====================
#define DEFAULT_ENDPOINT_URL        ""
#define DEFAULT_AUTH_MODE           0   // 0=None, 1=Bearer, 2=Custom Header
#define DEFAULT_AUTH_HEADER         "X-Device-Token"
#define DEFAULT_AUTH_TOKEN          ""
#define DEFAULT_TOKEN_IN_BODY       false

// ===================== DEFAULT TELEGRAM CONFIG =====================
#define DEFAULT_TG_ENABLED          false
#define DEFAULT_TG_BOT_TOKEN        ""
#define DEFAULT_TG_CHAT_ID          ""

#define DEVICE_NAME "GateX"
#define FW_VERSION  "GATEX_1_4_WORLD_TIME_TG_GUIDE_WIFI_SCAN_FIX_ARROW"

#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <WiFiClient.h>
#include <HTTPClient.h>
#include <WebServer.h>
#include <SPI.h>
#include <MFRC522.h>
#include <FS.h>
#include <SPIFFS.h>
#include <time.h>
#include <ArduinoJson.h>
#include <TFT_eSPI.h>

// ===================== PINS =====================
#define RFID_SS    15
#define RFID_RST   13
#define TOUCH_CS   21
#define TOUCH_IRQ  22
#define BUZZ_PIN   27
#define BUZZ_CH     4

TFT_eSPI tft = TFT_eSPI();
MFRC522  rfid(RFID_SS, RFID_RST);
WebServer portal(80);

// ===================== COLORS =====================
#define C_BG     0x0000
#define C_HDR    0x1082
#define C_GREEN  0x07E0
#define C_DKGRN  0x03E0
#define C_RED    0xF800
#define C_ORANGE 0xFD20
#define C_WHITE  0xFFFF
#define C_GRAY   0x8410
#define C_CYAN   0x07FF
#define C_YELLOW 0xFFE0
#define C_DKBLU  0x000D
#define C_ROWIN  0x02A0   // dark green row: inside / saved
#define C_BTN    0x2945
#define C_BTN2   0x3186
#define C_SETUP  0x19A6
#define C_PURPLE 0x780F
#define C_PINK   0xF81F
#define C_GOLD   0xFEA0
#define C_GOLD2  0xFC00
#define C_GOLD3  0xFFE0

// ===================== FORWARD DECL =====================
void drawIdle();
void drawSettings();
void drawWifiMgr();
void drawWList();
void drawWPass();
void drawEmpList();
void drawEnroll();
void drawEnrollName(const String& uid);
void drawPin(const String& title, const String& subtitle="");
void drawCloudSetup();
void drawTimeSetup();
void trigRedraw();
bool cloudTestNow(const String& reason, int &code, String &resp);
bool tgTestNow(int &code, String &resp);
bool tgDetectLatestChatIdNow(String &chatId, int &code, String &resp);
void stopPortal();
void cloudLog(const String& uid,const String& name,const String& action,const String& ts);
void tgSend(const String& m);
bool syncTime(uint32_t ms=5000);
void applyTimezone(bool resync=true);
String selectedLocationLabel();
String selectedLocationNote();
String cropText(const String& s, int maxLen);
void clearRemoteCfg();
String portalCopyCard(const String& title,const String& body,const String& id,const String& note="");
String cloudCurlExample();
String tgBotFatherCommandList();
String tgCommandExamples();
String tgHelpText();
String normalizeTelegramCommand(const String& txt,String &args);
bool tgParseAddArgs(const String& args,String &uid,String &name);
String normalizeUid(const String& s);
void empAddLocal(const String& uid,const String& name);
bool empDeleteAt(int idx);

// ===================== PIN SYSTEM =====================
String adminPIN = "1234";
const char* PIN_FILE = "/pin.json";

void savePIN() {
  DynamicJsonDocument d(128);
  d["pin"] = adminPIN;
  File f = SPIFFS.open(PIN_FILE, FILE_WRITE);
  if (f) {
    serializeJson(d, f);
    f.close();
  }
}
void loadPIN() {
  if (!SPIFFS.exists(PIN_FILE)) {
    adminPIN = "1234";
    return;
  }
  File f = SPIFFS.open(PIN_FILE, FILE_READ);
  if (!f) {
    adminPIN = "1234";
    return;
  }
  DynamicJsonDocument d(128);
  if (deserializeJson(d, f)) {
    f.close();
    adminPIN = "1234";
    return;
  }
  f.close();
  adminPIN = String((const char*)(d["pin"] | "1234"));
  if (adminPIN.length() != 4) adminPIN = "1234";
}

enum PinAction{
  PIN_NONE,
  PIN_WIFI,
  PIN_ADDPERSON,
  PIN_EMPLIST,
  PIN_CHANGE_OLD,
  PIN_CHANGE_NEW,
  PIN_CLOUD
};
PinAction pinAction = PIN_NONE;
String pinInput = "";

// ===================== TOUCH =====================
uint16_t calX0=300,calX1=3800,calY0=300,calY1=3800;
const char* CAL_FILE="/tcal.json";

bool touchRaw(uint16_t &rx,uint16_t &ry){
  if(digitalRead(TOUCH_IRQ)==HIGH) return false;
  digitalWrite(RFID_SS,HIGH); delayMicroseconds(20);
  digitalWrite(TOUCH_CS,LOW);
  SPI.beginTransaction(SPISettings(2000000,MSBFIRST,SPI_MODE0));
  SPI.transfer(0xD0); uint16_t x=SPI.transfer16(0)>>3;
  SPI.transfer(0x90); uint16_t y=SPI.transfer16(0)>>3;
  SPI.endTransaction();
  digitalWrite(TOUCH_CS,HIGH);
  if(x<100||x>3900||y<100||y>3900) return false;
  rx=x; ry=y;
  return true;
}
bool touchGet(uint16_t &tx,uint16_t &ty){
  int32_t ax=0,ay=0,good=0;
  for(int i=0;i<10;i++){
    uint16_t rx,ry;
    if(touchRaw(rx,ry)){ax+=rx;ay+=ry;good++;}
    delay(3);
  }
  if(good<6) return false;
  ax/=good; ay/=good;
  tx=constrain(map(ax,calX0,calX1,0,239),0,239);
  ty=constrain(map(ay,calY1,calY0,0,319),0,319);
  return true;
}
unsigned long lastTouchMs=0;
bool touchPress(uint16_t &tx,uint16_t &ty){
  if(millis()-lastTouchMs<300) return false;
  if(!touchGet(tx,ty)) return false;
  lastTouchMs=millis();
  return true;
}
bool inBox(uint16_t tx,uint16_t ty,int x,int y,int w,int h){
  return tx>=x&&tx<=x+w&&ty>=y&&ty<=y+h;
}

// ===================== CALIBRATION =====================
void saveCal(){
  DynamicJsonDocument d(256);
  d["x0"]=calX0; d["x1"]=calX1; d["y0"]=calY0; d["y1"]=calY1;
  File f=SPIFFS.open(CAL_FILE,FILE_WRITE);
  if(f){serializeJson(d,f);f.close();}
}
bool loadCal(){
  if(!SPIFFS.exists(CAL_FILE)) return false;
  File f=SPIFFS.open(CAL_FILE,FILE_READ);
  if(!f) return false;
  DynamicJsonDocument d(256);
  if(deserializeJson(d,f)){f.close();return false;}
  f.close();
  calX0=d["x0"]|300; calX1=d["x1"]|3800; calY0=d["y0"]|300; calY1=d["y1"]|3800;
  return true;
}
void runCal(){
  struct{int sx,sy;const char* lbl;} pts[4]={
    {20,20,"TOP-LEFT"},
    {219,20,"TOP-RIGHT"},
    {20,299,"BOTTOM-LEFT"},
    {219,299,"BOTTOM-RIGHT"}
  };
  uint16_t rX[4],rY[4];
  for(int i=0;i<4;i++){
    tft.fillScreen(C_BG);
    tft.setTextColor(C_YELLOW,C_BG); tft.setTextSize(2);
    tft.setCursor(20,120); tft.print("CALIBRATION");
    tft.setCursor(20,148); tft.print(pts[i].lbl);
    tft.setTextSize(1); tft.setTextColor(C_GRAY,C_BG);
    tft.setCursor(20,180); tft.print("Touch the red dot");
    tft.setCursor(20,194); tft.print("Step "); tft.print(i+1); tft.print("/4");
    tft.fillCircle(pts[i].sx,pts[i].sy,8,C_RED);
    tft.drawCircle(pts[i].sx,pts[i].sy,16,C_WHITE);
    delay(500);

    int32_t ax=0,ay=0; int cnt=0;
    unsigned long dl=millis()+8000;
    while(millis()<dl){
      if(digitalRead(TOUCH_IRQ)==LOW){
        uint16_t rx,ry;
        if(touchRaw(rx,ry)){ax+=rx;ay+=ry;cnt++;if(cnt>=20)break;}
        delay(5);
      }else{
        if(cnt>=10)break;
        delay(10);
      }
    }
    rX[i]=(cnt>0)?ax/cnt:((i<2)?300:3800);
    rY[i]=(cnt>0)?ay/cnt:((i%2==0)?300:3800);
    tft.fillCircle(pts[i].sx,pts[i].sy,8,C_DKGRN);
    while(digitalRead(TOUCH_IRQ)==LOW) delay(10);
    delay(350);
  }
  calX0=(rX[0]+rX[2])/2; calX1=(rX[1]+rX[3])/2;
  calY0=(rY[0]+rY[1])/2; calY1=(rY[2]+rY[3])/2;
  if(calX0>calX1){uint16_t t=calX0;calX0=calX1;calX1=t;}
  if(calY0>calY1){uint16_t t=calY0;calY0=calY1;calY1=t;}
  saveCal();

  tft.fillScreen(C_BG);
  tft.fillRect(0,110,240,60,C_DKGRN);
  tft.setTextColor(C_WHITE,C_DKGRN); tft.setTextSize(2);
  tft.setCursor(20,128); tft.print("Calibrated OK!");
  delay(1200);
}

// ===================== BUZZER =====================
void buzzInit(){ledcSetup(BUZZ_CH,2500,10);ledcAttachPin(BUZZ_PIN,BUZZ_CH);ledcWrite(BUZZ_CH,0);} 
void buzzBeep(int ms=150){ledcWriteTone(BUZZ_CH,2500);ledcWrite(BUZZ_CH,512);delay(ms);ledcWrite(BUZZ_CH,0);ledcWriteTone(BUZZ_CH,0);} 
void buzzOk(){ledcWriteTone(BUZZ_CH,1800);ledcWrite(BUZZ_CH,512);delay(90);ledcWriteTone(BUZZ_CH,2600);delay(220);ledcWrite(BUZZ_CH,0);ledcWriteTone(BUZZ_CH,0);} 
void buzzErr(){for(int i=0;i<2;i++){ledcWriteTone(BUZZ_CH,500);ledcWrite(BUZZ_CH,512);delay(130);ledcWrite(BUZZ_CH,0);delay(90);}ledcWriteTone(BUZZ_CH,0);} 
void buzzPinOk(){ledcWriteTone(BUZZ_CH,2000);ledcWrite(BUZZ_CH,400);delay(60);ledcWriteTone(BUZZ_CH,2800);delay(120);ledcWrite(BUZZ_CH,0);ledcWriteTone(BUZZ_CH,0);} 
void buzzPinErr(){ledcWriteTone(BUZZ_CH,400);ledcWrite(BUZZ_CH,512);delay(300);ledcWrite(BUZZ_CH,0);ledcWriteTone(BUZZ_CH,0);} 

// ===================== TIME / LOCATION =====================
const char* TZ_FILE = "/tz.json";

struct TimeZoneOption{
  const char* label;
  const char* note;
  const char* spec;
};

TimeZoneOption tzOptions[] = {
  {"Poland - Warsaw",       "UTC+1 / DST", "CET-1CEST,M3.5.0/2,M10.5.0/3"},
  {"Germany - Berlin",      "UTC+1 / DST", "CET-1CEST,M3.5.0/2,M10.5.0/3"},
  {"UK - London",           "UTC+0 / DST", "GMT0BST,M3.5.0/1,M10.5.0/2"},
  {"Turkey - Istanbul",     "UTC+3",       "GMT-3"},
  {"UAE - Dubai",           "UTC+4",       "GMT-4"},
  {"Saudi - Riyadh",        "UTC+3",       "GMT-3"},
  {"India - Kolkata",       "UTC+5:30",    "IST-5:30"},
  {"USA - New York",        "UTC-5 / DST", "EST5EDT,M3.2.0/2,M11.1.0/2"},
  {"USA - Chicago",         "UTC-6 / DST", "CST6CDT,M3.2.0/2,M11.1.0/2"},
  {"USA - Denver",          "UTC-7 / DST", "MST7MDT,M3.2.0/2,M11.1.0/2"},
  {"USA - Los Angeles",     "UTC-8 / DST", "PST8PDT,M3.2.0/2,M11.1.0/2"},
  {"Japan - Tokyo",         "UTC+9",       "JST-9"}
};
const int TZ_COUNT = sizeof(tzOptions)/sizeof(tzOptions[0]);
const int TZ_VISIBLE = 5;

int tzIndex = 0;
int tzOffset = 0;
bool timeSynced=false;
unsigned long lastSyncMs=0;

String cropText(const String& s, int maxLen){
  if((int)s.length()<=maxLen) return s;
  return s.substring(0,maxLen);
}
String selectedLocationLabel(){
  if(tzIndex<0 || tzIndex>=TZ_COUNT) return "Poland - Warsaw";
  return String(tzOptions[tzIndex].label);
}
String selectedLocationNote(){
  if(tzIndex<0 || tzIndex>=TZ_COUNT) return "UTC+1 / DST";
  return String(tzOptions[tzIndex].note);
}
const char* selectedTzSpec(){
  if(tzIndex<0 || tzIndex>=TZ_COUNT) return tzOptions[0].spec;
  return tzOptions[tzIndex].spec;
}
void saveTimezone(){
  DynamicJsonDocument d(256);
  d["index"] = tzIndex;
  File f = SPIFFS.open(TZ_FILE, FILE_WRITE);
  if(f){
    serializeJson(d, f);
    f.close();
  }
}
void loadTimezone(){
  tzIndex = 0;
  if(!SPIFFS.exists(TZ_FILE)) return;
  File f = SPIFFS.open(TZ_FILE, FILE_READ);
  if(!f) return;
  DynamicJsonDocument d(256);
  if(deserializeJson(d, f)){ f.close(); return; }
  f.close();
  int idx = d["index"] | 0;
  if(idx>=0 && idx<TZ_COUNT) tzIndex = idx;
}
void configureTimeZone(){
  configTzTime(selectedTzSpec(),
               "pool.ntp.org",
               "time.google.com",
               "time.cloudflare.com");
}
void initTime(){
  configureTimeZone();
}
bool syncTime(uint32_t ms){
  struct tm ti;
  uint32_t t=millis();
  while(millis()-t<ms){
    if(getLocalTime(&ti,1000) && ti.tm_year>120){
      timeSynced=true;
      lastSyncMs=millis();
      return true;
    }
    delay(200);
  }
  return false;
}
void applyTimezone(bool resync){
  timeSynced = false;
  lastSyncMs = 0;
  configureTimeZone();
  if(resync && WiFi.status()==WL_CONNECTED){
    syncTime(6000);
  }
}
String timeDisp(){
  struct tm ti;
  if(!getLocalTime(&ti,50)) return "No time";
  char b[20];
  sprintf(b,"%04d-%02d-%02d %02d:%02d",ti.tm_year+1900,ti.tm_mon+1,ti.tm_mday,ti.tm_hour,ti.tm_min);
  return String(b);
}
String timeFull(){
  struct tm ti;
  if(!getLocalTime(&ti,50)) return "0000-00-00 00:00:00";
  char b[25];
  sprintf(b,"%04d-%02d-%02d %02d:%02d:%02d",ti.tm_year+1900,ti.tm_mon+1,ti.tm_mday,ti.tm_hour,ti.tm_min,ti.tm_sec);
  return String(b);
}

// ===================== EMPLOYEES =====================
const int MAXEMP=100;
String eUID[MAXEMP],eName[MAXEMP];
bool eIn[MAXEMP];
int eCnt=0;

void empLoad(){
  if(!SPIFFS.exists("/emp.txt")) return;
  File f=SPIFFS.open("/emp.txt",FILE_READ);
  if(!f) return;
  while(f.available() && eCnt<MAXEMP){
    String ln=f.readStringUntil('\n');
    ln.trim();
    if(!ln.length()) continue;
    int s=ln.indexOf(';');
    if(s<0) continue;
    eUID[eCnt]=ln.substring(0,s); eUID[eCnt].trim();
    eName[eCnt]=ln.substring(s+1); eName[eCnt].trim();
    eIn[eCnt]=false;
    if(eUID[eCnt].length() && eName[eCnt].length()) eCnt++;
  }
  f.close();
}
void empAppend(const String& uid,const String& name){
  File f=SPIFFS.open("/emp.txt",FILE_APPEND);
  if(!f) return;
  f.println(uid+";"+name);
  f.close();
}
void empRewrite(){
  File f=SPIFFS.open("/emp.txt",FILE_WRITE);
  if(!f) return;
  for(int i=0;i<eCnt;i++) f.println(eUID[i]+";"+eName[i]);
  f.close();
}
void empAddLocal(const String& uid,const String& name){
  if(eCnt>=MAXEMP) return;
  eUID[eCnt]=uid;
  eName[eCnt]=name;
  eIn[eCnt]=false;
  empAppend(uid,name);
  eCnt++;
}
bool empDeleteAt(int idx){
  if(idx<0 || idx>=eCnt) return false;
  for(int j=idx;j<eCnt-1;j++){
    eUID[j]=eUID[j+1];
    eName[j]=eName[j+1];
    eIn[j]=eIn[j+1];
  }
  eCnt--;
  empRewrite();
  return true;
}
int empFind(const String& uid){
  for(int i=0;i<eCnt;i++) if(uid.equalsIgnoreCase(eUID[i])) return i;
  return -1;
}

// ===================== MULTI-WIFI =====================
#define MAX_WIFI_NETS 5
const char* WIFI_FILE="/wifis.json";

struct WifiNet{
  String ssid;
  String pass;
};
WifiNet savedNets[MAX_WIFI_NETS];
int savedNetCnt=0;

bool netOk=false;
unsigned long lastNetChk=0;
int netFailStreak=0;

bool userWifiScanRunning=false;
bool wifiBgScanRunning=false;
unsigned long wifiBgScanMs=0;
String wifiLastGoodSSID="";
int wifiTryOrder[MAX_WIFI_NETS];
int wifiTryOrderCnt=0;
int wifiTryOrderPos=0;

enum WifiState{
  WS_IDLE,
  WS_WAIT_RECONNECT,
  WS_SCANNING,
  WS_TRYING
};
WifiState wifiState=WS_IDLE;
int wifiTryIdx=0;
unsigned long wifiStateMs=0;
unsigned long wifiRetryDelayMs=3000;
unsigned long wifiSuppressDisconnectUntil=0;

const unsigned long WIFI_TRY_MS             = 12000;
const unsigned long WIFI_RECONNECT_MS       = 2500;
const unsigned long WIFI_ROUND_WAIT_MS      = 5000;
const unsigned long WIFI_SCAN_TIMEOUT_MS    = 12000;
const unsigned long WIFI_SCAN_BACKOFF_MS    = 2000;
const int           NET_FAILS_BEFORE_RESCAN = 3;

const char* wifiStateName(){
  switch(wifiState){
    case WS_IDLE: return "IDLE";
    case WS_WAIT_RECONNECT: return "WAIT";
    case WS_SCANNING: return "SCAN";
    case WS_TRYING: return "TRY";
  }
  return "?";
}

void loadWifis(){
  savedNetCnt=0;

  if(!SPIFFS.exists(WIFI_FILE)){
    if(SPIFFS.exists("/wifi.json")){
      File f=SPIFFS.open("/wifi.json",FILE_READ);
      if(f){
        DynamicJsonDocument d(512);
        if(!deserializeJson(d,f)){
          String s=String((const char*)(d["ssid"]|"")); s.trim();
          String p=String((const char*)(d["pass"]|""));
          if(s.length()>0){
            savedNets[0]={s,p};
            savedNetCnt=1;
          }
        }
        f.close();
      }
    }
    return;
  }

  File f=SPIFFS.open(WIFI_FILE,FILE_READ);
  if(!f) return;
  DynamicJsonDocument d(2048);
  if(deserializeJson(d,f)){f.close();return;}
  f.close();

  JsonArray arr=d["nets"].as<JsonArray>();
  for(JsonObject o:arr){
    if(savedNetCnt>=MAX_WIFI_NETS) break;
    String s=String((const char*)(o["ssid"]|"")); s.trim();
    String p=String((const char*)(o["pass"]|""));
    if(s.length()>0){
      savedNets[savedNetCnt]={s,p};
      savedNetCnt++;
    }
  }
}
void saveWifis(){
  DynamicJsonDocument d(2048);
  JsonArray arr=d.createNestedArray("nets");
  for(int i=0;i<savedNetCnt;i++){
    JsonObject o=arr.createNestedObject();
    o["ssid"]=savedNets[i].ssid;
    o["pass"]=savedNets[i].pass;
  }
  File f=SPIFFS.open(WIFI_FILE,FILE_WRITE);
  if(!f) return;
  serializeJson(d,f);
  f.close();
}
void addOrUpdateWifi(const String& ssid,const String& pass){
  for(int i=0;i<savedNetCnt;i++){
    if(savedNets[i].ssid==ssid){
      savedNets[i].pass=pass;
      WifiNet tmp=savedNets[i];
      for(int j=i;j>0;j--) savedNets[j]=savedNets[j-1];
      savedNets[0]=tmp;
      saveWifis();
      return;
    }
  }
  if(savedNetCnt>=MAX_WIFI_NETS){
    for(int i=MAX_WIFI_NETS-1;i>0;i--) savedNets[i]=savedNets[i-1];
    savedNetCnt=MAX_WIFI_NETS-1;
  }
  for(int i=savedNetCnt;i>0;i--) savedNets[i]=savedNets[i-1];
  savedNets[0]={ssid,pass};
  savedNetCnt++;
  saveWifis();
}
bool tcpOk(){
  WiFiClient c;
  c.setTimeout(1500);
  bool ok=c.connect(IPAddress(1,1,1,1),443);
  if(ok) c.stop();
  return ok;
}
void wifiPromoteCurrent(){
  if(wifiTryIdx<0 || wifiTryIdx>=savedNetCnt) return;
  if(wifiTryIdx==0) return;
  WifiNet tmp=savedNets[wifiTryIdx];
  for(int j=wifiTryIdx;j>0;j--) savedNets[j]=savedNets[j-1];
  savedNets[0]=tmp;
  saveWifis();
}
void wifiStartTryIndex(int idx){
  if(idx<0 || idx>=savedNetCnt) return;
  wifiTryIdx=idx;
  WiFi.mode(WIFI_STA);
  wifiSuppressDisconnectUntil=millis()+1200;
  WiFi.disconnect(false,false);
  delay(25);
  WiFi.begin(savedNets[idx].ssid.c_str(), savedNets[idx].pass.c_str());
  wifiState=WS_TRYING;
  wifiStateMs=millis();
  Serial.printf("[WIFI] Trying saved[%d]: %s\n", idx, savedNets[idx].ssid.c_str());
}
void wifiClearTryOrder(){
  wifiTryOrderCnt=0;
  wifiTryOrderPos=0;
  for(int i=0;i<MAX_WIFI_NETS;i++) wifiTryOrder[i]=-1;
}
bool wifiScanContainsSaved(int savedIdx,int scanCnt){
  if(savedIdx<0 || savedIdx>=savedNetCnt) return false;
  for(int i=0;i<scanCnt;i++){
    if(WiFi.SSID(i)==savedNets[savedIdx].ssid) return true;
  }
  return false;
}
void wifiAddTryOrder(int savedIdx){
  if(savedIdx<0 || savedIdx>=savedNetCnt) return;
  for(int i=0;i<wifiTryOrderCnt;i++) if(wifiTryOrder[i]==savedIdx) return;
  if(wifiTryOrderCnt>=MAX_WIFI_NETS) return;
  wifiTryOrder[wifiTryOrderCnt++]=savedIdx;
}
void wifiBuildTryOrderFromScan(int scanCnt){
  wifiClearTryOrder();

  if(wifiLastGoodSSID.length()){
    for(int i=0;i<savedNetCnt;i++){
      if(savedNets[i].ssid==wifiLastGoodSSID && wifiScanContainsSaved(i,scanCnt)){
        wifiAddTryOrder(i);
        break;
      }
    }
  }
  for(int i=0;i<savedNetCnt;i++){
    if(wifiScanContainsSaved(i,scanCnt)) wifiAddTryOrder(i);
  }
}
void wifiBuildFallbackTryOrder(){
  wifiClearTryOrder();

  if(wifiLastGoodSSID.length()){
    for(int i=0;i<savedNetCnt;i++){
      if(savedNets[i].ssid==wifiLastGoodSSID){
        wifiAddTryOrder(i);
        break;
      }
    }
  }
  for(int i=0;i<savedNetCnt;i++) wifiAddTryOrder(i);
}
void wifiStartBgScan(){
  if(savedNetCnt<=0) return;
  if(userWifiScanRunning) return;
  if(wifiBgScanRunning) return;

  WiFi.scanDelete();
  WiFi.scanNetworks(true,true);
  wifiBgScanRunning=true;
  wifiBgScanMs=millis();
  wifiState=WS_SCANNING;
  wifiStateMs=millis();
  Serial.println("[WIFI] Background scan started");
}
void wifiStopBgScan(){
  if(!wifiBgScanRunning) return;
  WiFi.scanDelete();
  wifiBgScanRunning=false;
}
void onWifiGotIP(WiFiEvent_t event, WiFiEventInfo_t info){
  wifiState=WS_IDLE;
  wifiRetryDelayMs=WIFI_RECONNECT_MS;
  netOk=false;
  netFailStreak=0;
  wifiStopBgScan();
  wifiLastGoodSSID = WiFi.SSID();
  Serial.printf("[WIFI] GOT IP: %s (%s)\n", WiFi.localIP().toString().c_str(), wifiLastGoodSSID.c_str());
}
void onWifiDisconnect(WiFiEvent_t event, WiFiEventInfo_t info){
  netOk=false;
  if(millis()<wifiSuppressDisconnectUntil){
    return;
  }
  if(savedNetCnt>0){
    wifiState=WS_WAIT_RECONNECT;
    wifiRetryDelayMs=WIFI_RECONNECT_MS;
    wifiStateMs=millis();
  }
  Serial.println("[WIFI] Disconnected, background reconnect armed");
}
void wifiEventSetup(){
  WiFi.onEvent(onWifiDisconnect, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
  WiFi.onEvent(onWifiGotIP, ARDUINO_EVENT_WIFI_STA_GOT_IP);
}
void wifiLoop(){
  if(savedNetCnt<=0) return;

  if(WiFi.status()==WL_CONNECTED){
    wifiState=WS_IDLE;
    return;
  }

  switch(wifiState){
    case WS_IDLE:
      wifiState=WS_WAIT_RECONNECT;
      wifiRetryDelayMs=WIFI_RECONNECT_MS;
      wifiStateMs=millis();
      break;

    case WS_WAIT_RECONNECT:
      if(millis()-wifiStateMs < wifiRetryDelayMs) return;
      if(userWifiScanRunning) return;
      wifiStartBgScan();
      break;

    case WS_SCANNING:{
      if(!wifiBgScanRunning){
        wifiState=WS_WAIT_RECONNECT;
        wifiRetryDelayMs=WIFI_SCAN_BACKOFF_MS;
        wifiStateMs=millis();
        return;
      }

      int sc=WiFi.scanComplete();
      if(sc==-1){
        if(millis()-wifiBgScanMs < WIFI_SCAN_TIMEOUT_MS) return;
        Serial.println("[WIFI] Background scan timeout");
        wifiStopBgScan();
        wifiState=WS_WAIT_RECONNECT;
        wifiRetryDelayMs=WIFI_SCAN_BACKOFF_MS;
        wifiStateMs=millis();
        return;
      }

      if(sc>=0){
        Serial.printf("[WIFI] Background scan done, found %d AP(s)\n", sc);
        wifiBuildTryOrderFromScan(sc);
        wifiStopBgScan();

        if(wifiTryOrderCnt<=0){
          Serial.println("[WIFI] No saved SSID visible in scan, using fallback try order");
          wifiBuildFallbackTryOrder();
        }

        if(wifiTryOrderCnt<=0){
          wifiState=WS_WAIT_RECONNECT;
          wifiRetryDelayMs=WIFI_ROUND_WAIT_MS;
          wifiStateMs=millis();
          return;
        }

        wifiTryOrderPos=0;
        wifiStartTryIndex(wifiTryOrder[wifiTryOrderPos++]);
        return;
      }

      if(sc==-2){
        wifiState=WS_WAIT_RECONNECT;
        wifiRetryDelayMs=WIFI_SCAN_BACKOFF_MS;
        wifiStateMs=millis();
        return;
      }
      break;
    }

    case WS_TRYING:
      if(WiFi.status()==WL_CONNECTED){
        wifiPromoteCurrent();
        wifiState=WS_IDLE;
        wifiRetryDelayMs=WIFI_RECONNECT_MS;
        Serial.printf("[WIFI] Connected: %s\n", WiFi.SSID().c_str());
        return;
      }
      if(millis()-wifiStateMs < WIFI_TRY_MS) return;

      if(wifiTryOrderPos < wifiTryOrderCnt){
        wifiStartTryIndex(wifiTryOrder[wifiTryOrderPos++]);
        return;
      }

      wifiState=WS_WAIT_RECONNECT;
      wifiRetryDelayMs=WIFI_ROUND_WAIT_MS;
      wifiStateMs=millis();
      Serial.println("[WIFI] All saved tries failed, waiting before next scan round...");
      break;
  }
}
void netLoop(){
  if(WiFi.status()!=WL_CONNECTED){
    netOk=false;
    return;
  }
  if(millis()-lastNetChk<10000) return;
  lastNetChk=millis();

  bool ok=tcpOk();
  netOk=ok;

  if(ok){
    netFailStreak=0;
    if(!timeSynced || millis()-lastSyncMs>3600000UL){
      configureTimeZone();
      syncTime(4000);
    }
    return;
  }

  netFailStreak++;
  if(netFailStreak>=NET_FAILS_BEFORE_RESCAN && savedNetCnt>1){
    Serial.println("[NET] Internet unreachable on current WiFi, forcing background rescan");
    wifiSuppressDisconnectUntil=millis()+1200;
    WiFi.disconnect(false,false);
    wifiState=WS_WAIT_RECONNECT;
    wifiRetryDelayMs=WIFI_RECONNECT_MS;
    wifiStateMs=millis();
    netFailStreak=0;
  }
}

// ===================== HELPERS =====================
String urlEnc(const String& v){
  String e=""; char b[4];
  for(int i=0;i<(int)v.length();i++){
    char c=v[i];
    if(isalnum((unsigned char)c)) e+=c;
    else if(c==' ') e+="%20";
    else{sprintf(b,"%%%02X",(unsigned char)c);e+=b;}
  }
  return e;
}
String hexUID(byte* buf,byte len){
  String r="";
  for(byte i=0;i<len;i++){
    if(buf[i]<0x10) r+="0";
    r+=String(buf[i],HEX);
  }
  r.toUpperCase();
  return r;
}
String jsonEsc(const String& s){
  String r="";
  for(int i=0;i<(int)s.length();i++){
    char c=s[i];
    if(c=='"') r+="\\\"";
    else if(c=='\\') r+="\\\\";
    else if(c=='\n') r+="\\n";
    else if(c=='\r') r+="\\r";
    else if(c=='\t') r+="\\t";
    else r+=c;
  }
  return r;
}
String htmlEsc(const String& s){
  String r=s;
  r.replace("&","&amp;");
  r.replace("<","&lt;");
  r.replace(">","&gt;");
  r.replace("\"","&quot;");
  return r;
}
String normalizeTelegramToken(String v){
  v.trim();
  if(v.startsWith("https://api.telegram.org/bot")){
    int p=v.indexOf("/bot");
    if(p>=0){
      v=v.substring(p+4);
      int slash=v.indexOf('/');
      if(slash>0) v=v.substring(0,slash);
    }
  }
  if(v.startsWith("bot")) v=v.substring(3);
  v.trim();
  return v;
}
String normalizeUid(const String& s){
  String u=s;
  u.trim();
  u.replace(" ","");
  u.toUpperCase();
  return u;
}
String portalCopyCard(const String& title,const String& body,const String& id,const String& note){
  String h;
  h += "<div class='copy-card'>";
  h += "<div class='copy-head'><div><b>" + htmlEsc(title) + "</b>";
  if(note.length()) h += "<div class='muted'>" + htmlEsc(note) + "</div>";
  h += "</div><button type='button' class='copybtn' onclick=\"copyBlock('" + id + "',this)\">Copy</button></div>";
  h += "<pre id='" + id + "'>" + htmlEsc(body) + "</pre>";
  h += "</div>";
  return h;
}
String tgBotFatherCommandList(){
  String c;
  c += "start - Welcome message and first steps\n";
  c += "status - Show device, WiFi and time status\n";
  c += "list - Show employees and IN/OUT state\n";
  c += "add - Add employee with UID and name\n";
  c += "del - Delete employee by UID\n";
  c += "pin - Change the 4-digit admin PIN\n";
  c += "cloud - Show cloud endpoint status\n";
  c += "tg - Show Telegram bot status\n";
  c += "help - Show help and examples";
  return c;
}
String tgCommandExamples(){
  String c;
  c += "/start\n";
  c += "/status\n";
  c += "/list\n";
  c += "/add A1B2C3D4 John Doe\n";
  c += "/del A1B2C3D4\n";
  c += "/pin 2468\n";
  c += "/cloud\n";
  c += "/tg\n";
  c += "/help";
  return c;
}
String tgHelpText(){
  String h;
  h += "GateX commands:\n";
  h += "/start - welcome and quick start\n";
  h += "/status - device and network status\n";
  h += "/list - employee list\n";
  h += "/add UID NAME - add employee\n";
  h += "/del UID - delete employee\n";
  h += "/pin 1234 - change admin PIN\n";
  h += "/cloud - cloud status\n";
  h += "/tg - Telegram status\n";
  h += "/help - show this help\n\n";
  h += "Examples:\n";
  h += "/add A1B2C3D4 John Doe\n";
  h += "/del A1B2C3D4\n";
  h += "/pin 2468\n\n";
  h += "Only the saved chat ID can use admin commands.";
  return h;
}
String normalizeTelegramCommand(const String& txt,String &args){
  String s=txt;
  s.trim();
  args="";
  int sp=s.indexOf(' ');
  String cmd=(sp>=0)?s.substring(0,sp):s;
  if(sp>=0){
    args=s.substring(sp+1);
    args.trim();
  }
  int at=cmd.indexOf('@');
  if(at>0) cmd=cmd.substring(0,at);
  cmd.toLowerCase();
  return cmd;
}
bool tgParseAddArgs(const String& args,String &uid,String &name){
  String a=args;
  a.trim();
  if(!a.length()) return false;

  int sep=-1;
  for(int i=0;i<(int)a.length();i++){
    char c=a[i];
    if(c==' ' || c==';' || c=='|'){
      sep=i;
      break;
    }
  }
  if(sep<0) return false;

  uid=normalizeUid(a.substring(0,sep));
  name=a.substring(sep+1);
  name.trim();
  while(name.startsWith(";") || name.startsWith("|")){
    name.remove(0,1);
    name.trim();
  }
  return uid.length()>=4 && name.length()>=1;
}

// ===================== CLOUD ENDPOINT CONFIG =====================
const char* CLOUD_FILE="/cloud.json";

enum CloudAuthMode{
  CLOUD_AUTH_NONE=0,
  CLOUD_AUTH_BEARER=1,
  CLOUD_AUTH_CUSTOM=2
};

struct CloudCfg{
  bool enabled=false;
  String endpointUrl;
  uint8_t authMode=CLOUD_AUTH_NONE;
  String authHeader;
  String authToken;
  bool tokenInBody=false;
};

CloudCfg cloud;
bool portalActive=false;
bool portalRoutesReady=false;
unsigned long portalStartedMs=0;
const unsigned long PORTAL_TIMEOUT_MS=300000UL;

void cloudDefaults(){
  cloud.enabled = false;
  cloud.endpointUrl = DEFAULT_ENDPOINT_URL;
  cloud.authMode = DEFAULT_AUTH_MODE;
  cloud.authHeader = DEFAULT_AUTH_HEADER;
  cloud.authToken = DEFAULT_AUTH_TOKEN;
  cloud.tokenInBody = DEFAULT_TOKEN_IN_BODY;
}
const char* cloudModeName(){
  return cloud.enabled ? "ENDPOINT" : "OFF";
}
const char* cloudAuthModeName(){
  if(cloud.authMode==CLOUD_AUTH_BEARER) return "BEARER";
  if(cloud.authMode==CLOUD_AUTH_CUSTOM) return "CUSTOM";
  return "NONE";
}
bool cloudReady(){
  if(!cloud.enabled) return false;
  if(cloud.endpointUrl.length()<=7) return false;
  if((cloud.authMode!=CLOUD_AUTH_NONE || cloud.tokenInBody) && cloud.authToken.length()==0) return false;
  return true;
}
void saveCloudCfg(){
  DynamicJsonDocument d(1024);
  d["enabled"] = cloud.enabled;
  d["endpointUrl"] = cloud.endpointUrl;
  d["authMode"] = cloud.authMode;
  d["authHeader"] = cloud.authHeader;
  d["authToken"] = cloud.authToken;
  d["tokenInBody"] = cloud.tokenInBody;

  File f=SPIFFS.open(CLOUD_FILE,FILE_WRITE);
  if(!f) return;
  serializeJson(d,f);
  f.close();
}
void loadCloudCfg(){
  cloudDefaults();
  if(!SPIFFS.exists(CLOUD_FILE)) return;

  File f=SPIFFS.open(CLOUD_FILE,FILE_READ);
  if(!f) return;

  DynamicJsonDocument d(1024);
  if(deserializeJson(d,f)){
    f.close();
    return;
  }
  f.close();

  cloud.enabled = d["enabled"] | cloud.enabled;
  cloud.endpointUrl = String((const char*)(d["endpointUrl"] | cloud.endpointUrl.c_str()));
  cloud.authMode = d["authMode"] | cloud.authMode;
  cloud.authHeader = String((const char*)(d["authHeader"] | cloud.authHeader.c_str()));
  cloud.authToken = String((const char*)(d["authToken"] | cloud.authToken.c_str()));
  cloud.tokenInBody = d["tokenInBody"] | cloud.tokenInBody;

  if(cloud.authMode > CLOUD_AUTH_CUSTOM) cloud.authMode = CLOUD_AUTH_NONE;
  if(cloud.authHeader.length()==0) cloud.authHeader = DEFAULT_AUTH_HEADER;
}
void clearCloudCfg(){
  cloudDefaults();
  saveCloudCfg();
}
bool urlIsHttps(const String& url){
  return url.startsWith("https://");
}
String cloudPayloadJson(const String& uid,const String& name,const String& action,const String& ts){
  String json="{";
  if(cloud.tokenInBody && cloud.authToken.length()){
    json += "\"token\":\"" + jsonEsc(cloud.authToken) + "\",";
  }
  json += "\"device\":\"" + String(DEVICE_NAME) + "\",";
  json += "\"fw\":\"" + String(FW_VERSION) + "\",";
  json += "\"location\":\"" + jsonEsc(selectedLocationLabel()) + "\",";
  json += "\"wifi\":\"" + jsonEsc(WiFi.SSID()) + "\",";
  json += "\"ip\":\"" + jsonEsc(WiFi.localIP().toString()) + "\",";
  json += "\"uid\":\"" + jsonEsc(uid) + "\",";
  json += "\"name\":\"" + jsonEsc(name) + "\",";
  json += "\"action\":\"" + jsonEsc(action) + "\",";
  json += "\"timestamp\":\"" + jsonEsc(ts) + "\"";
  json += "}";
  return json;
}
void cloudBuildAuthHeaders(String &h1n,String &h1v,String &h2n,String &h2v){
  h1n=""; h1v=""; h2n=""; h2v="";
  if(cloud.authToken.length()==0) return;

  if(cloud.authMode==CLOUD_AUTH_BEARER){
    h1n="Authorization";
    h1v="Bearer " + cloud.authToken;
  }else if(cloud.authMode==CLOUD_AUTH_CUSTOM){
    h1n = cloud.authHeader.length() ? cloud.authHeader : String(DEFAULT_AUTH_HEADER);
    h1v = cloud.authToken;
  }
}
bool httpGetNowRaw(const String& url,int &code,String &resp){
  if(urlIsHttps(url)){
    WiFiClientSecure cl;
    cl.setInsecure();
    HTTPClient h;
    h.setTimeout(7000);
    if(!h.begin(cl,url)){
      code=-1;
      resp="HTTP begin failed";
      return false;
    }
    code=h.GET();
    if(code>0) resp=h.getString();
    else resp="GET failed";
    h.end();
    return code>0 && code<400;
  }

  HTTPClient h;
  h.setTimeout(7000);
  if(!h.begin(url)){
    code=-1;
    resp="HTTP begin failed";
    return false;
  }
  code=h.GET();
  if(code>0) resp=h.getString();
  else resp="GET failed";
  h.end();
  return code>0 && code<400;
}
bool cloudPostNowRaw(const String& url,
                     const String& body,
                     const String& contentType,
                     const String& h1n,const String& h1v,
                     const String& h2n,const String& h2v,
                     int &code,String &resp){
  if(urlIsHttps(url)){
    WiFiClientSecure cl;
    cl.setInsecure();
    HTTPClient h;
    h.setTimeout(7000);
    if(!h.begin(cl,url)){
      code=-1;
      resp="HTTP begin failed";
      return false;
    }
    if(h1n.length()) h.addHeader(h1n,h1v);
    if(h2n.length()) h.addHeader(h2n,h2v);
    if(contentType.length()) h.addHeader("Content-Type",contentType);
    h.addHeader("Accept","application/json");
    code=h.POST(body);
    if(code>0) resp=h.getString();
    else resp="POST failed";
    h.end();
    return code>0 && code<400;
  }

  HTTPClient h;
  h.setTimeout(7000);
  if(!h.begin(url)){
    code=-1;
    resp="HTTP begin failed";
    return false;
  }
  if(h1n.length()) h.addHeader(h1n,h1v);
  if(h2n.length()) h.addHeader(h2n,h2v);
  if(contentType.length()) h.addHeader("Content-Type",contentType);
  h.addHeader("Accept","application/json");
  code=h.POST(body);
  if(code>0) resp=h.getString();
  else resp="POST failed";
  h.end();
  return code>0 && code<400;
}
bool cloudTestNow(const String& reason, int &code, String &resp){
  if(WiFi.status()!=WL_CONNECTED){
    code=-900;
    resp="WiFi not connected";
    return false;
  }
  if(!cloudReady()){
    code=-901;
    resp="Cloud endpoint is not configured";
    return false;
  }

  String h1n,h1v,h2n,h2v;
  cloudBuildAuthHeaders(h1n,h1v,h2n,h2v);
  String body=cloudPayloadJson("TEST-UID","TEST USER","TEST:"+reason,timeFull());
  return cloudPostNowRaw(cloud.endpointUrl, body, "application/json", h1n,h1v,h2n,h2v, code, resp);
}
String cloudExampleJson(){
  String j="{\n";
  if(cloud.tokenInBody){
    j += "  \"token\": \"" + jsonEsc(cloud.authToken.length()?cloud.authToken:String("your-token")) + "\",\n";
  }
  j += "  \"device\": \"" + String(DEVICE_NAME) + "\",\n";
  j += "  \"fw\": \"" + String(FW_VERSION) + "\",\n";
  j += "  \"location\": \"" + jsonEsc(selectedLocationLabel()) + "\",\n";
  j += "  \"wifi\": \"YourWiFi\",\n";
  j += "  \"ip\": \"192.168.1.50\",\n";
  j += "  \"uid\": \"A1B2C3D4\",\n";
  j += "  \"name\": \"John Doe\",\n";
  j += "  \"action\": \"CHECK-IN\",\n";
  j += "  \"timestamp\": \"2026-04-06 20:10:00\"\n";
  j += "}";
  return j;
}
String cloudCurlExample(){
  String h1n,h1v,h2n,h2v;
  cloudBuildAuthHeaders(h1n,h1v,h2n,h2v);

  String url = cloud.endpointUrl.length() ? cloud.endpointUrl : String("https://example.com/ingest");
  String cmd = String("curl -X POST \"") + url + "\"";
  if(h1n.length()) cmd += String(" \\\n  -H \"") + h1n + ": " + h1v + "\"";
  if(h2n.length()) cmd += String(" \\\n  -H \"") + h2n + ": " + h2v + "\"";
  cmd += " \\\n  -H \"Content-Type: application/json\"";
  cmd += " \\\n  -H \"Accept: application/json\"";
  cmd += " \\\n  -d '" + cloudPayloadJson("A1B2C3D4","John Doe","CHECK-IN","2026-04-06 20:10:00") + "'";
  return cmd;
}

// ===================== TELEGRAM CONFIG =====================
const char* TG_FILE="/telegram.json";

struct TelegramCfg{
  bool enabled=false;
  String botToken;
  String chatId;
};

TelegramCfg tgCfg;

void telegramDefaults(){
  tgCfg.enabled = DEFAULT_TG_ENABLED;
  tgCfg.botToken = DEFAULT_TG_BOT_TOKEN;
  tgCfg.chatId = DEFAULT_TG_CHAT_ID;
}
void saveTelegramCfg(){
  DynamicJsonDocument d(512);
  d["enabled"] = tgCfg.enabled;
  d["botToken"] = tgCfg.botToken;
  d["chatId"] = tgCfg.chatId;

  File f=SPIFFS.open(TG_FILE,FILE_WRITE);
  if(!f) return;
  serializeJson(d,f);
  f.close();
}
void loadTelegramCfg(){
  telegramDefaults();
  if(!SPIFFS.exists(TG_FILE)) return;

  File f=SPIFFS.open(TG_FILE,FILE_READ);
  if(!f) return;

  DynamicJsonDocument d(512);
  if(deserializeJson(d,f)){
    f.close();
    return;
  }
  f.close();

  tgCfg.enabled = d["enabled"] | tgCfg.enabled;
  tgCfg.botToken = normalizeTelegramToken(String((const char*)(d["botToken"] | tgCfg.botToken.c_str())));
  tgCfg.chatId = String((const char*)(d["chatId"] | tgCfg.chatId.c_str()));
  tgCfg.chatId.trim();
}
void clearTelegramCfg(){
  telegramDefaults();
  saveTelegramCfg();
}
void clearRemoteCfg(){
  clearCloudCfg();
  clearTelegramCfg();
}
bool telegramReady(){
  if(!tgCfg.enabled) return false;
  if(tgCfg.botToken.length()<10) return false;
  if(tgCfg.chatId.length()<1) return false;
  return true;
}
String tgApiBase(){
  return String("https://api.telegram.org/bot") + tgCfg.botToken;
}
bool tgSendNow(const String& m,int &code,String &resp){
  if(WiFi.status()!=WL_CONNECTED){
    code=-900;
    resp="WiFi not connected";
    return false;
  }
  if(!telegramReady()){
    code=-902;
    resp="Telegram is not configured";
    return false;
  }

  String body="chat_id="+urlEnc(tgCfg.chatId)+"&text="+urlEnc(m);
  return cloudPostNowRaw(tgApiBase()+"/sendMessage",
                         body,
                         "application/x-www-form-urlencoded",
                         "",
                         "",
                         "",
                         "",
                         code,
                         resp);
}
bool tgTestNow(int &code, String &resp){
  String msg = String("[") + DEVICE_NAME + " TEST]\n" +
               "WiFi: " + WiFi.SSID() + "\n" +
               "Time: " + timeFull() + "\n" +
               "Zone: " + selectedLocationLabel();
  return tgSendNow(msg, code, resp);
}
bool tgDetectLatestChatIdNow(String &chatId, int &code, String &resp){
  chatId="";
  if(WiFi.status()!=WL_CONNECTED){
    code=-900;
    resp="WiFi not connected";
    return false;
  }

  String tok = normalizeTelegramToken(tgCfg.botToken);
  if(tok.length()<10){
    code=-903;
    resp="Save the bot token first";
    return false;
  }

  String url = String("https://api.telegram.org/bot") + tok + "/getUpdates?timeout=0";
  String pay;
  if(!httpGetNowRaw(url,code,pay)){
    resp=pay;
    return false;
  }

  DynamicJsonDocument doc(16384);
  if(deserializeJson(doc,pay) || !doc["ok"]){
    resp="Could not parse Telegram response";
    return false;
  }

  JsonArray arr=doc["result"].as<JsonArray>();
  if(arr.isNull() || arr.size()==0){
    code=-904;
    resp="No updates found. Open your bot and send /start first.";
    return false;
  }

  for(int i=(int)arr.size()-1;i>=0;i--){
    JsonObject u=arr[i];
    JsonObject msg=u["message"];
    if(msg.isNull()) msg=u["edited_message"];
    if(msg.isNull()) msg=u["channel_post"];
    if(msg.isNull()) msg=u["edited_channel_post"];
    if(msg.isNull()) continue;

    JsonObject chat=msg["chat"];
    if(chat.isNull() || !chat.containsKey("id")) continue;

    long long chatLong = chat["id"].as<long long>();
    char chatBuf[32];
    snprintf(chatBuf,sizeof(chatBuf),"%lld",chatLong);
    chatId=String(chatBuf);

    String label="";
    if(chat.containsKey("title")) label=String((const char*)chat["title"]);
    else if(chat.containsKey("username")) label="@"+String((const char*)chat["username"]);
    else{
      label=String((const char*)(chat["first_name"] | ""));
      String last=String((const char*)(chat["last_name"] | ""));
      if(last.length()){
        if(label.length()) label+=" ";
        label+=last;
      }
    }
    if(!label.length()) label="latest chat";

    resp="Detected chat id: " + chatId + " (" + label + ")";
    return true;
  }

  code=-905;
  resp="No usable chat id found in updates";
  return false;
}

// ===================== HTTP QUEUE =====================
struct HJob{
  String url;
  String body;
  String ct;
  bool sec;
  String h1n,h1v,h2n,h2v;
};
const int HQ=8;
HJob hQ[HQ];
int hHead=0,hTail=0;

bool hEmpty(){return hHead==hTail;}
bool hFull(){return ((hTail+1)%HQ)==hHead;}

void hEnq(const String& url,
          const String& body="",
          const String& ct="application/json",
          bool sec=false,
          const String& h1n="",
          const String& h1v="",
          const String& h2n="",
          const String& h2v=""){
  if(WiFi.status()!=WL_CONNECTED || !netOk || hFull()) return;
  hQ[hTail]={url,body,ct,sec,h1n,h1v,h2n,h2v};
  hTail=(hTail+1)%HQ;
}
void hRun(){
  if(WiFi.status()!=WL_CONNECTED || !netOk || hEmpty()) return;

  HJob& j=hQ[hHead];
  if(j.sec){
    WiFiClientSecure cl;
    cl.setInsecure();
    HTTPClient h;
    h.setTimeout(5000);
    if(h.begin(cl,j.url)){
      if(j.h1n.length()) h.addHeader(j.h1n,j.h1v);
      if(j.h2n.length()) h.addHeader(j.h2n,j.h2v);
      if(j.body.length()>0){
        if(j.ct.length()) h.addHeader("Content-Type",j.ct);
        h.addHeader("Accept","application/json");
        h.POST(j.body);
      }else{
        h.GET();
      }
      h.end();
    }
  }else{
    HTTPClient h;
    h.setTimeout(5000);
    if(h.begin(j.url)){
      if(j.h1n.length()) h.addHeader(j.h1n,j.h1v);
      if(j.h2n.length()) h.addHeader(j.h2n,j.h2v);
      if(j.body.length()>0){
        if(j.ct.length()) h.addHeader("Content-Type",j.ct);
        h.addHeader("Accept","application/json");
        h.POST(j.body);
      }else{
        h.GET();
      }
      h.end();
    }
  }
  hHead=(hHead+1)%HQ;
}

// ===================== CLOUD LOGGING =====================
void cloudLog(const String& uid,const String& name,const String& action,const String& ts){
  if(WiFi.status()!=WL_CONNECTED || !netOk) return;
  if(!cloudReady()) return;

  String h1n,h1v,h2n,h2v;
  cloudBuildAuthHeaders(h1n,h1v,h2n,h2v);
  String body=cloudPayloadJson(uid,name,action,ts);
  hEnq(cloud.endpointUrl,
       body,
       "application/json",
       urlIsHttps(cloud.endpointUrl),
       h1n,
       h1v,
       h2n,
       h2v);
}

// ===================== TELEGRAM =====================
void tgSend(const String& m){
  if(WiFi.status()!=WL_CONNECTED || !netOk) return;
  if(!telegramReady()) return;

  String url=tgApiBase()+"/sendMessage";
  String body="chat_id="+urlEnc(tgCfg.chatId)+"&text="+urlEnc(m);
  hEnq(url,body,"application/x-www-form-urlencoded",urlIsHttps(url));
}

// ===================== PORTAL / LOCAL WEB SETUP =====================
String portalInfoUrl(){
  if(WiFi.status()!=WL_CONNECTED) return "";
  return String("http://") + WiFi.localIP().toString() + "/";
}
void portalHandleRoot(){
  String html;
  html.reserve(24000);

  html += "<!doctype html><html><head><meta charset='utf-8'>";
  html += "<meta name='viewport' content='width=device-width,initial-scale=1'>";
  html += "<title>GateX Cloud + Telegram Setup</title>";
  html += "<style>";
  html += "body{font-family:Arial,sans-serif;background:#111;color:#eee;max-width:980px;margin:0 auto;padding:18px;line-height:1.45;}";
  html += "h1{margin:0 0 10px 0;font-size:24px;} h3{margin:0 0 8px 0;}";
  html += ".box{background:#1a1a1a;border:1px solid #333;border-radius:12px;padding:16px;margin:14px 0;}";
  html += "label{display:block;margin-top:12px;font-weight:700;}";
  html += "input,select,textarea{width:100%;padding:10px;border-radius:8px;border:1px solid #555;background:#0f0f0f;color:#fff;box-sizing:border-box;}";
  html += "button,.btn{display:inline-block;margin-top:14px;margin-right:8px;padding:12px 16px;border-radius:8px;border:none;background:#0b7dda;color:#fff;text-decoration:none;font-weight:700;cursor:pointer;}";
  html += ".copybtn{margin-top:0;background:#2e7d32;padding:10px 14px;}";
  html += ".warn{color:#ffd54f;} .ok{color:#7CFC00;} .muted{color:#aaa;font-size:14px;}";
  html += "code,pre{background:#000;padding:2px 6px;border-radius:6px;}";
  html += "pre{white-space:pre-wrap;padding:12px;}";
  html += ".steps{margin:10px 0 0 18px;padding:0;}";
  html += ".steps li{margin:6px 0;}";
  html += ".tip{margin-top:12px;background:#141d28;border:1px solid #29445d;border-left:4px solid #0b7dda;border-radius:10px;padding:12px;}";
  html += ".copy-card{background:#101010;border:1px solid #2f2f2f;border-radius:10px;padding:12px;margin-top:12px;}";
  html += ".copy-head{display:flex;justify-content:space-between;align-items:flex-start;gap:12px;margin-bottom:8px;}";
  html += ".pill{display:inline-block;padding:4px 10px;border-radius:20px;background:#222;border:1px solid #444;font-size:12px;margin:2px 6px 0 0;color:#ddd;}";
  html += "</style>";
  html += "<script>";
  html += "function copyBlock(id,btn){var el=document.getElementById(id);if(!el)return;var txt=el.innerText||el.textContent||'';";
  html += "var old=btn.innerText;function done(ok){btn.innerText=ok?'Copied':'Copy failed';setTimeout(function(){btn.innerText=old;},1200);}";
  html += "function fallback(){var ta=document.createElement('textarea');ta.value=txt;document.body.appendChild(ta);ta.focus();ta.select();var ok=false;try{ok=document.execCommand('copy');}catch(e){}document.body.removeChild(ta);done(ok);}";
  html += "if(navigator.clipboard&&window.isSecureContext){navigator.clipboard.writeText(txt).then(function(){done(true);}).catch(function(){fallback();});}else{fallback();}}";
  html += "</script></head><body>";

  html += "<h1>GateX - Cloud + Telegram Setup</h1>";

  html += "<div class='box'>";
  html += "<div><b>Device:</b> " + String(DEVICE_NAME) + " / " + String(FW_VERSION) + "</div>";
  html += "<div><b>Location:</b> " + htmlEsc(selectedLocationLabel()) + " (" + htmlEsc(selectedLocationNote()) + ")</div>";
  html += "<div><b>Local time:</b> " + htmlEsc(timeFull()) + "</div>";
  html += "<div><b>WiFi:</b> " + htmlEsc(WiFi.SSID()) + "</div>";
  html += "<div><b>IP:</b> " + htmlEsc(WiFi.localIP().toString()) + "</div>";
  html += "<div><b>Cloud:</b> " + String(cloudReady()?"READY":"OFF / INCOMPLETE") + "</div>";
  html += "<div><b>Telegram:</b> " + String(telegramReady()?"READY":"OFF / INCOMPLETE") + "</div>";
  html += "<p class='warn'>This page is made for non-technical customers. Follow the short steps below, copy the ready text blocks, and finish setup without changing firmware.</p>";
  html += "<div><span class='pill'>Copy buttons</span><span class='pill'>BotFather guide</span><span class='pill'>Database quick guide</span><span class='pill'>Chat ID detect</span></div>";
  html += "</div>";

  html += "<form method='POST' action='/save'>";

  html += "<div class='box'>";
  html += "<h3>Cloud / Database</h3>";
  html += "<p class='muted'>Paste one HTTP or HTTPS POST endpoint here. GateX will send a JSON record every time a card is used. Your backend can save it to D1, PostgreSQL, MySQL, Firebase, Supabase, Google Sheets or any other database.</p>";

  html += "<label><input type='checkbox' name='enabled' ";
  if(cloud.enabled) html += "checked";
  html += "> Enable cloud logging</label>";

  html += "<label>Endpoint URL</label>";
  html += "<input name='endpoint_url' placeholder='https://example.com/ingest' value='"+htmlEsc(cloud.endpointUrl)+"'>";

  html += "<label>Header auth mode</label><select name='auth_mode'>";
  html += "<option value='0'"; if(cloud.authMode==CLOUD_AUTH_NONE) html += " selected"; html += ">None</option>";
  html += "<option value='1'"; if(cloud.authMode==CLOUD_AUTH_BEARER) html += " selected"; html += ">Authorization: Bearer &lt;token&gt;</option>";
  html += "<option value='2'"; if(cloud.authMode==CLOUD_AUTH_CUSTOM) html += " selected"; html += ">Custom header</option>";
  html += "</select>";

  html += "<label>Custom header name</label>";
  html += "<input name='auth_header' placeholder='X-Device-Token' value='"+htmlEsc(cloud.authHeader)+"'>";

  html += "<label>Token / API key</label>";
  html += "<input name='auth_token' placeholder='optional token' value='"+htmlEsc(cloud.authToken)+"'>";

  html += "<label><input type='checkbox' name='token_in_body' ";
  if(cloud.tokenInBody) html += "checked";
  html += "> Also include token inside JSON body as <code>token</code></label>";

  html += "<div class='tip'><b>Simple backend rule:</b> accept one JSON POST request, save the fields into your database, then return HTTP 200. That is enough for GateX.</div>";
  html += "</div>";

  html += "<div class='box'>";
  html += "<h3>Telegram</h3>";
  html += "<p class='muted'>Paste your Telegram bot token and chat ID here. The setup guide below shows exactly what the customer must send to BotFather. The same page also gives ready-to-copy command text.</p>";

  html += "<label><input type='checkbox' name='tg_enabled' ";
  if(tgCfg.enabled) html += "checked";
  html += "> Enable Telegram alerts and commands</label>";

  html += "<label>Bot token</label>";
  html += "<input name='tg_bot_token' placeholder='123456789:ABCDEF...' value='"+htmlEsc(tgCfg.botToken)+"'>";

  html += "<label>Chat ID</label>";
  html += "<input name='tg_chat_id' placeholder='123456789 or -100xxxxxxxxxx' value='"+htmlEsc(tgCfg.chatId)+"'>";

  html += "<p class='muted'>After you save the bot token, open your bot in Telegram, send <code>/start</code>, then use the button below to detect the latest chat ID automatically.</p>";
  html += "<a class='btn' href='/detect_chat'>Detect Last Chat ID</a>";
  html += "<div class='tip'><b>Security note:</b> only the saved chat ID can use admin commands like add employee, delete employee or change the admin PIN.</div>";
  html += "</div>";

  html += "<div class='box'>";
  html += "<button type='submit'>Save Settings</button>";
  html += "<a class='btn' href='/test'>Send Cloud Test</a>";
  html += "<a class='btn' href='/test_tg'>Send Telegram Test</a>";
  html += "<a class='btn' href='/clear'>Clear All</a>";
  html += "</div>";

  html += "</form>";

  html += "<div class='box'>";
  html += "<h3>Cloud / Database quick guide</h3>";
  html += "<ol class='steps'>";
  html += "<li>Create one POST URL on your server.</li>";
  html += "<li>Save the incoming JSON body into your database.</li>";
  html += "<li>Return HTTP 200 with a small response like <code>{\"ok\":true}</code>.</li>";
  html += "</ol>";
  html += "<div class='tip'>You do not need a special GateX backend. Any endpoint that accepts JSON and replies with 200 OK is enough.</div>";
  html += portalCopyCard("Sample JSON payload", cloudExampleJson(), "cloud_payload", "This is the JSON GateX sends to your endpoint.");
  html += portalCopyCard("Sample cURL test", cloudCurlExample(), "cloud_curl", "Use this on your server or developer PC to test your endpoint quickly.");
  html += portalCopyCard("Sample success response", "{\"ok\":true}", "cloud_resp", "Your backend can reply with any 200 OK body. This is a simple example.");
  html += "</div>";

  html += "<div class='box'>";
  html += "<h3>Telegram quick guide for the customer</h3>";
  html += "<ol class='steps'>";
  html += "<li>Open Telegram and search for <b>BotFather</b>.</li>";
  html += "<li>Send <code>/newbot</code> to BotFather.</li>";
  html += "<li>Type a bot name, then type a username that ends with <code>bot</code>.</li>";
  html += "<li>Copy the bot token from BotFather and paste it into the Bot token field above.</li>";
  html += "<li>Open your new bot, press <code>Start</code>, then come back here and press <b>Detect Last Chat ID</b>.</li>";
  html += "<li>Save settings and send a Telegram test.</li>";
  html += "<li>Optional: open BotFather again, run <code>/setcommands</code>, and paste the command list from below so the customer sees a clean command menu.</li>";
  html += "</ol>";
  html += "<div class='tip'><b>Group setup:</b> add the bot to the group, send one message inside the group, then press <b>Detect Last Chat ID</b>. The detected group chat ID usually starts with <code>-100</code>.</div>";
  html += portalCopyCard("Send this to BotFather first", "/newbot", "tg_newbot", "Tap Copy, then paste it in BotFather.");
  html += portalCopyCard("Then send this to BotFather", "/setcommands", "tg_setcommands", "BotFather will ask which bot you want to edit.");
  html += portalCopyCard("Paste this command list into BotFather", tgBotFatherCommandList(), "tg_botfather_commands", "Paste these lines after BotFather asks for the command list. Do not add extra text.");
  html += portalCopyCard("Commands the customer can send to the GateX bot", tgCommandExamples(), "tg_live_commands", "These commands are handled by this firmware.");
  html += "</div>";

  html += "<div class='box'>";
  html += "<h3>Recommended setup flow</h3>";
  html += "1. Connect the device to WiFi.<br>";
  html += "2. Open this page on a phone or laptop in the same network.<br>";
  html += "3. Save the cloud endpoint.<br>";
  html += "4. Create a Telegram bot with the guide above.<br>";
  html += "5. Save the bot token, detect the chat ID, then run both tests.<br>";
  html += "</div>";

  html += "</body></html>";
  portal.send(200,"text/html; charset=utf-8",html);
}
void portalHandleSave(){
  cloud.enabled = portal.hasArg("enabled");
  cloud.endpointUrl = portal.arg("endpoint_url"); cloud.endpointUrl.trim();
  cloud.authMode = portal.arg("auth_mode").toInt();
  cloud.authHeader = portal.arg("auth_header"); cloud.authHeader.trim();
  cloud.authToken = portal.arg("auth_token"); cloud.authToken.trim();
  cloud.tokenInBody = portal.hasArg("token_in_body");

  if(cloud.authHeader.length()==0) cloud.authHeader = DEFAULT_AUTH_HEADER;
  if(cloud.authMode > CLOUD_AUTH_CUSTOM) cloud.authMode = CLOUD_AUTH_NONE;
  saveCloudCfg();

  tgCfg.enabled = portal.hasArg("tg_enabled");
  tgCfg.botToken = normalizeTelegramToken(portal.arg("tg_bot_token"));
  tgCfg.chatId = portal.arg("tg_chat_id"); tgCfg.chatId.trim();
  saveTelegramCfg();

  drawCloudSetup();

  String html="<html><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'></head><body style='font-family:Arial;background:#111;color:#fff;padding:24px'>";
  html += "<h2>Settings saved</h2>";
  html += "<p>Cloud: <b>" + String(cloudReady()?"READY":"OFF / INCOMPLETE") + "</b></p>";
  html += "<p>Telegram: <b>" + String(telegramReady()?"READY":"OFF / INCOMPLETE") + "</b></p>";
  html += "<p><a href='/' style='color:#7cf'>Back to setup</a></p>";
  html += "</body></html>";
  portal.send(200,"text/html; charset=utf-8",html);
}
void portalHandleTest(){
  int code=0;
  String resp;
  bool ok=cloudTestNow("PORTAL_TEST",code,resp);

  String html="<html><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'></head><body style='font-family:Arial;background:#111;color:#fff;padding:24px'>";
  html += "<h2>Cloud test result</h2>";
  html += "<p>Status: <b style='color:" + String(ok?"#7CFC00":"#ff6666") + "'>" + String(ok?"OK":"FAIL") + "</b></p>";
  html += "<p>HTTP code: <b>" + String(code) + "</b></p>";
  html += "<pre style='white-space:pre-wrap;background:#000;padding:12px;border-radius:8px'>" + htmlEsc(resp) + "</pre>";
  html += "<p><a href='/' style='color:#7cf'>Back to setup</a></p>";
  html += "</body></html>";
  portal.send(200,"text/html; charset=utf-8",html);
}
void portalHandleTestTg(){
  int code=0;
  String resp;
  bool ok=tgTestNow(code,resp);

  String html="<html><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'></head><body style='font-family:Arial;background:#111;color:#fff;padding:24px'>";
  html += "<h2>Telegram test result</h2>";
  html += "<p>Status: <b style='color:" + String(ok?"#7CFC00":"#ff6666") + "'>" + String(ok?"OK":"FAIL") + "</b></p>";
  html += "<p>HTTP code: <b>" + String(code) + "</b></p>";
  html += "<pre style='white-space:pre-wrap;background:#000;padding:12px;border-radius:8px'>" + htmlEsc(resp) + "</pre>";
  html += "<p><a href='/' style='color:#7cf'>Back to setup</a></p>";
  html += "</body></html>";
  portal.send(200,"text/html; charset=utf-8",html);
}
void portalHandleDetectChat(){
  int code=0;
  String resp;
  String chatId;
  bool ok=tgDetectLatestChatIdNow(chatId,code,resp);

  if(ok && chatId.length()){
    tgCfg.chatId = chatId;
    tgCfg.chatId.trim();
    saveTelegramCfg();
  }

  drawCloudSetup();

  String chatShow = chatId.length()?chatId:String("-");
  String html="<html><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'></head><body style='font-family:Arial;background:#111;color:#fff;padding:24px'>";
  html += "<h2>Chat ID detect result</h2>";
  html += "<p>Status: <b style='color:" + String(ok?"#7CFC00":"#ff6666") + "'>" + String(ok?"OK":"FAIL") + "</b></p>";
  html += "<p>HTTP code: <b>" + String(code) + "</b></p>";
  html += "<p>Detected Chat ID: <b>" + htmlEsc(chatShow) + "</b></p>";
  html += "<p class='muted' style='color:#aaa'>Before using this tool, save the bot token, open the bot or group in Telegram, and send at least one message like /start.</p>";
  html += "<pre style='white-space:pre-wrap;background:#000;padding:12px;border-radius:8px'>" + htmlEsc(resp) + "</pre>";
  html += "<p><a href='/' style='color:#7cf'>Back to setup</a></p>";
  html += "</body></html>";
  portal.send(200,"text/html; charset=utf-8",html);
}
void portalHandleClear(){
  clearRemoteCfg();
  drawCloudSetup();
  String html="<html><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'></head><body style='font-family:Arial;background:#111;color:#fff;padding:24px'>";
  html += "<h2>Cloud and Telegram settings cleared</h2>";
  html += "<p><a href='/' style='color:#7cf'>Back to setup</a></p>";
  html += "</body></html>";
  portal.send(200,"text/html; charset=utf-8",html);
}
void portalHandleNotFound(){
  portal.send(404,"text/plain","404");
}
void portalSetupRoutes(){
  if(portalRoutesReady) return;
  portal.on("/", HTTP_GET, portalHandleRoot);
  portal.on("/save", HTTP_POST, portalHandleSave);
  portal.on("/test", HTTP_GET, portalHandleTest);
  portal.on("/test_tg", HTTP_GET, portalHandleTestTg);
  portal.on("/detect_chat", HTTP_GET, portalHandleDetectChat);
  portal.on("/clear", HTTP_GET, portalHandleClear);
  portal.onNotFound(portalHandleNotFound);
  portalRoutesReady=true;
}
void startPortal(){
  if(portalActive) return;
  if(WiFi.status()!=WL_CONNECTED) return;
  portalSetupRoutes();
  portal.begin();
  portalActive=true;
  portalStartedMs=millis();
  Serial.printf("[PORTAL] started at %s\n", portalInfoUrl().c_str());
}
void stopPortal(){
  if(!portalActive) return;
  portal.stop();
  portalActive=false;
  Serial.println("[PORTAL] stopped");
}
void portalLoop(){
  if(!portalActive) return;
  if(WiFi.status()!=WL_CONNECTED){
    stopPortal();
    return;
  }
  portal.handleClient();
  if(millis()-portalStartedMs>PORTAL_TIMEOUT_MS){
    stopPortal();
  }
}

// ===================== TELEGRAM POLLING =====================
unsigned long lastTgMs=0;
long lastUpdId=0;
bool bootSent=false;
String tgSessionToken="";

void tgCheck(){
  if(!telegramReady()) return;
  if(WiFi.status()!=WL_CONNECTED || !netOk || millis()-lastTgMs<10000 || !hEmpty()) return;
  lastTgMs=millis();

  if(tgSessionToken != tgCfg.botToken){
    tgSessionToken = tgCfg.botToken;
    lastUpdId = 0;
  }

  String url=tgApiBase()+"/getUpdates?timeout=0";
  if(lastUpdId>0) url+="&offset="+String(lastUpdId+1);

  int code=0;
  String pay;
  if(!httpGetNowRaw(url,code,pay)) return;

  DynamicJsonDocument doc(12288);
  if(deserializeJson(doc,pay) || !doc["ok"]) return;

  long mx=lastUpdId;
  for(JsonObject u:doc["result"].as<JsonArray>()){
    long id=u["update_id"]|0;
    if(id>mx) mx=id;

    JsonObject msg=u["message"];
    if(msg.isNull() || !msg.containsKey("text")) continue;

    JsonObject chat=msg["chat"];
    long long chatLong=0;
    if(!chat.isNull() && chat.containsKey("id")) chatLong=chat["id"].as<long long>();
    char chatBuf[32];
    snprintf(chatBuf,sizeof(chatBuf),"%lld",chatLong);
    String fromChatId=String(chatBuf);
    if(tgCfg.chatId.length() && fromChatId!=tgCfg.chatId) continue;

    String txt=String((const char*)msg["text"]);
    txt.trim();

    String args="";
    String cmd=normalizeTelegramCommand(txt,args);

    if(cmd=="/start"){
      tgSend(String("GateX is ready.\n") + tgHelpText());
    }else if(cmd=="/list"){
      String out="Employees ("+String(eCnt)+"):\n";
      for(int i=0;i<eCnt;i++){
        out+=String(i+1)+") "+eName[i]+" ["+eUID[i]+"] "+(eIn[i]?"IN":"OUT")+"\n";
      }
      tgSend(eCnt?out:"No employees.");
    }else if(cmd=="/status"){
      int ins=0;
      for(int i=0;i<eCnt;i++) if(eIn[i]) ins++;
      String wl="";
      for(int i=0;i<savedNetCnt;i++) wl+="\n  "+String(i+1)+") "+savedNets[i].ssid;
      tgSend(String(DEVICE_NAME)+" "+String(FW_VERSION)+
             "\nWiFi:"+WiFi.SSID()+" ("+wifiStateName()+")"+
             "\nNet:"+(netOk?"OK":"FAIL")+
             "\nCloud:"+String(cloudModeName())+" "+(cloudReady()?"READY":"OFF")+
             "\nTG:"+(telegramReady()?"READY":"OFF")+
             "\nZone:"+selectedLocationLabel()+
             "\nEmp:"+String(eCnt)+" ("+String(ins)+" in)"+
             "\nTime:"+timeFull()+
             "\nNets:"+wl);
    }else if(cmd=="/help"){
      tgSend(tgHelpText());
    }else if(cmd=="/cloud"){
      tgSend(String("Cloud mode: ")+cloudModeName()+
             "\nEnabled: "+String(cloud.enabled?"YES":"NO")+
             "\nReady: "+String(cloudReady()?"YES":"NO")+
             "\nPortal: "+String(portalActive?"ACTIVE":"OFF"));
    }else if(cmd=="/tg"){
      tgSend(String("Telegram enabled: ")+(tgCfg.enabled?"YES":"NO")+
             "\nReady: "+String(telegramReady()?"YES":"NO")+
             "\nChat: "+tgCfg.chatId+
             "\nPortal: "+String(portalActive?"ACTIVE":"OFF"));
    }else if(cmd=="/add"){
      String uid,name;
      if(!tgParseAddArgs(args,uid,name)){
        tgSend("Usage:\n/add A1B2C3D4 John Doe");
      }else if(eCnt>=MAXEMP){
        tgSend("Employee memory is full.");
      }else if(empFind(uid)!=-1){
        tgSend("UID already exists: "+uid);
      }else{
        empAddLocal(uid,name);
        tgSend("Employee added:\n"+name+" ["+uid+"]");
        trigRedraw();
      }
    }else if(cmd=="/del"){
      String uid=normalizeUid(args);
      if(uid.length()<4){
        tgSend("Usage:\n/del A1B2C3D4");
      }else{
        int idx=empFind(uid);
        if(idx<0){
          tgSend("UID not found: "+uid);
        }else{
          String name=eName[idx];
          empDeleteAt(idx);
          tgSend("Employee deleted:\n"+name+" ["+uid+"]");
          trigRedraw();
        }
      }
    }else if(cmd=="/pin"){
      String newPin=args;
      newPin.trim();
      bool digits=(newPin.length()==4);
      for(int i=0;i<(int)newPin.length() && digits;i++){
        if(!isDigit((unsigned char)newPin[i])) digits=false;
      }
      if(!digits){
        tgSend("Usage:\n/pin 2468");
      }else{
        adminPIN=newPin;
        savePIN();
        tgSend("Admin PIN changed successfully.");
      }
    }
  }
  if(mx>lastUpdId) lastUpdId=mx;
}

// ===================== SCREENS =====================
enum RFIDMode{
  MD_IDLE,
  MD_ENROLL_CARD,
  MD_ENROLL_NAME
};
RFIDMode rfidMode=MD_IDLE;
String enrollUID="";

enum Scr{
  S_IDLE,S_WELCOME,S_ERROR,
  S_WLIST,S_WPASS,S_WCONN,
  S_EWAIT,S_ENAME,S_EMPLIST,
  S_PIN,S_SETTINGS,S_WIFIMGR,
  S_CLOUDSETUP,S_TIMESETUP
};
Scr scr=S_IDLE;
Scr pinReturnScr=S_IDLE;

String pinScreenTitle="Enter PIN";
unsigned long scrMs=0,lastIdleDraw=0;
int scanCnt=0;
bool scanning=false;
unsigned long scanMs=0;
String kbIn="",pSSID="";
int kbSh=0,wOff=0,eOff=0;
unsigned long lastCardMs=0,lastReinit=0,lastHB=0;

// ===================== USER WIFI SCAN CACHE =====================
struct UserScanAP{
  String ssid;
  int32_t rssi;
  uint8_t enc;
};
const int MAX_UI_SCAN_APS = 30;
UserScanAP userScanAps[MAX_UI_SCAN_APS];
int userScanCnt = 0;

void clearUserScanCache(){
  userScanCnt = 0;
  scanCnt = 0;
  for(int i=0;i<MAX_UI_SCAN_APS;i++){
    userScanAps[i].ssid = "";
    userScanAps[i].rssi = -127;
    userScanAps[i].enc  = WIFI_AUTH_OPEN;
  }
}
int userScanFindBySSID(const String& ssid){
  for(int i=0;i<userScanCnt;i++){
    if(userScanAps[i].ssid == ssid) return i;
  }
  return -1;
}
void userScanAddOrUpdate(const String& ssid, int32_t rssi, uint8_t enc){
  if(!ssid.length()) return;

  int idx = userScanFindBySSID(ssid);
  if(idx >= 0){
    if(rssi > userScanAps[idx].rssi){
      userScanAps[idx].rssi = rssi;
      userScanAps[idx].enc  = enc;
    }
    return;
  }

  if(userScanCnt >= MAX_UI_SCAN_APS) return;
  userScanAps[userScanCnt].ssid = ssid;
  userScanAps[userScanCnt].rssi = rssi;
  userScanAps[userScanCnt].enc  = enc;
  userScanCnt++;
}
void userScanSortByRSSI(){
  for(int i=0;i<userScanCnt-1;i++){
    for(int j=i+1;j<userScanCnt;j++){
      if(userScanAps[j].rssi > userScanAps[i].rssi){
        UserScanAP t = userScanAps[i];
        userScanAps[i] = userScanAps[j];
        userScanAps[j] = t;
      }
    }
  }
}
void captureUserScanResults(int rawCnt){
  clearUserScanCache();

  for(int i=0;i<rawCnt;i++){
    String s = WiFi.SSID(i);
    s.trim();
    if(!s.length()) continue;

    int32_t r = WiFi.RSSI(i);
    uint8_t e = (uint8_t)WiFi.encryptionType(i);
    userScanAddOrUpdate(s, r, e);
  }

  userScanSortByRSSI();
  scanCnt = userScanCnt;
}

// ===================== ANIMATION =====================
int animStep=0;
unsigned long lastAnimMs=0;
const unsigned long ANIM_MS=120;
#define ANIM_Y_TOP 158
#define CARD_CX    56
#define CARD_CY    218
#define RIPP_CX    152
#define RIPP_CY    226

// RFID card with radio waves. phase 0-3 = how many waves are lit
void drawRfidCard(int cx,int cy,int phase,uint16_t bgCol){
  tft.fillRect(cx-40,cy-46,110,92,bgCol);

  const int w=68,h=46;
  int x=cx-w/2,y=cy-h/2,edge=x+w;

  // waves leave the right edge of the card, the left half is covered again
  for(int i=0;i<3;i++){
    uint16_t col=(i<phase)?C_CYAN:C_BTN;
    int r=12+i*9;
    tft.drawCircle(edge+2,cy,r,col);
    tft.drawCircle(edge+2,cy,r+1,col);
  }
  tft.fillRect(cx-40,cy-46,edge+3-(cx-40),92,bgCol);

  // card body
  tft.fillRoundRect(x+3,y+3,w,h,6,C_BTN);
  tft.fillRoundRect(x,y,w,h,6,C_WHITE);
  tft.fillRoundRect(x+2,y+2,w-4,h-4,5,C_SETUP);
  tft.fillRect(x+2,y+8,w-4,6,C_CYAN);

  // chip
  tft.fillRoundRect(x+8,y+20,16,12,2,C_GOLD);
  tft.drawLine(x+8,y+26,x+23,y+26,C_GOLD2);
  tft.drawLine(x+16,y+20,x+16,y+31,C_GOLD2);

  // name lines
  tft.fillRect(x+30,y+22,28,3,C_WHITE);
  tft.fillRect(x+30,y+29,20,3,C_GRAY);
}

// ===================== RIGHT-BOTTOM RFID ARROW =====================
void drawClickRipple(int x,int y,int phase,uint16_t bgCol){
  // clean only the right-side indicator area
  tft.fillRect(128, 168, 100, 100, bgCol);

  // fixed chunky arrow that points to the bottom-right card area
  const int tipX   = 214;
  const int tipY   = 272;
  const int neckX  = 189;
  const int neckY  = 248;
  const int tailX  = 151;
  const int tailY  = 212;

  bool pulse = (phase % 10) < 5;

  uint16_t glowFar   = 0xC638;   // soft gray-white
  uint16_t glowNear  = C_WHITE;
  uint16_t greenMain = 0x07E0;
  uint16_t greenDark = 0x03E0;
  uint16_t greenLite = 0x87F0;

  // ===== outer white / glow silhouette =====
  tft.fillTriangle(tipX+1, tipY+1, neckX-7, neckY+6, neckX+6, neckY-7, glowFar);
  tft.fillTriangle(tipX,   tipY,   neckX-10, neckY+10, neckX+10, neckY-10, glowNear);

  for(int o=5;o>=1;o--){
    tft.drawLine(tailX-o, tailY+o, neckX-o, neckY+o, glowFar);
    tft.drawLine(tailX+o, tailY-o, neckX+o, neckY-o, glowFar);
  }
  for(int o=4;o>=1;o--){
    tft.drawLine(tailX-o, tailY+o-1, neckX-o, neckY+o-1, glowNear);
    tft.drawLine(tailX+o-1, tailY-o, neckX+o-1, neckY-o, glowNear);
  }
  tft.fillCircle(tailX, tailY, 9, glowFar);
  tft.fillCircle(tailX, tailY, 7, glowNear);

  // ===== 3D green arrow head =====
  tft.fillTriangle(tipX, tipY, neckX-8, neckY+8, neckX+8, neckY-8, greenMain);
  tft.fillTriangle(tipX-4, tipY-2, neckX-2, neckY+2, neckX+10, neckY-10, greenLite);
  tft.drawTriangle(tipX, tipY, neckX-8, neckY+8, neckX+8, neckY-8, C_WHITE);

  // ===== thick green shaft =====
  for(int o=4;o>=-4;o--){
    uint16_t col = (o <= -2) ? greenDark : (o >= 2 ? greenLite : greenMain);
    tft.drawLine(tailX, tailY+o, neckX-2, neckY+o, col);
  }

  // rounded tail cap
  tft.fillCircle(tailX, tailY, 6, greenMain);
  tft.fillCircle(tailX-1, tailY-1, 3, greenLite);

  // ===== small sparkle pulse =====
  if(pulse){
    tft.drawCircle(tailX, tailY, 11, glowNear);
    tft.drawLine(neckX+8, neckY-2, neckX+13, neckY-2, C_YELLOW);
    tft.drawLine(neckX+10, neckY-5, neckX+10, neckY+1, C_YELLOW);
  }else{
    tft.drawCircle(tailX, tailY, 10, glowFar);
  }
}

void drawScanText(int x,int y,uint16_t bgCol){
  bool visible=(animStep%8)<5;
  tft.fillRect(x,y,185,10,bgCol);
  if(visible){
    tft.setTextSize(1);
    tft.setTextColor(C_CYAN,bgCol);
    tft.setCursor(x,y);
    tft.print(">>> SCAN CARD >>>");
  }
}
void updateAnim(){
  if(scr!=S_IDLE) return;
  if(millis()-lastAnimMs<ANIM_MS) return;
  lastAnimMs=millis();
  animStep=(animStep+1)%24;
  int sm=animStep%10;
  int waves=(sm<3)?0:(sm<5)?1:(sm<7)?2:3;
  drawRfidCard(CARD_CX,CARD_CY,waves,C_BG);
  drawClickRipple(RIPP_CX,RIPP_CY,animStep,C_BG);
  drawScanText(30,272,C_BG);
}
void drawAnimZone(){
  tft.drawLine(0,ANIM_Y_TOP,240,ANIM_Y_TOP,C_HDR);
  tft.fillRect(0,ANIM_Y_TOP+1,240,122,C_BG);
  animStep=0; lastAnimMs=millis();
  drawRfidCard(CARD_CX,CARD_CY,0,C_BG);
  drawClickRipple(RIPP_CX,RIPP_CY,0,C_BG);
  drawScanText(30,272,C_BG);
}

// ===================== DRAW FUNCTIONS =====================
void drawStatus(){
  uint16_t wc;
  if(WiFi.status()==WL_CONNECTED) wc=C_DKGRN;
  else if(wifiState==WS_TRYING || wifiState==WS_SCANNING) wc=C_ORANGE;
  else wc=C_RED;
  tft.fillRoundRect(128,42,34,18,3,wc); tft.setTextColor(C_WHITE,wc); tft.setTextSize(1); tft.setCursor(132,49); tft.print("WiFi");

  uint16_t nc=netOk?C_DKGRN:C_ORANGE;
  tft.fillRoundRect(166,42,34,18,3,nc); tft.setTextColor(C_WHITE,nc); tft.setCursor(170,49); tft.print("NET");

  uint16_t tc=timeSynced?C_DKGRN:C_GRAY;
  tft.fillRoundRect(204,42,32,18,3,tc); tft.setTextColor(C_WHITE,tc); tft.setCursor(207,49); tft.print("NTP");
}
void drawHdr(const String& t,uint16_t c=C_HDR){
  tft.fillRect(0,0,240,38,c);
  tft.setTextColor(C_WHITE,c); tft.setTextSize(2);
  int x=(240-(int)t.length()*12)/2; if(x<4)x=4;
  tft.setCursor(x,11); tft.print(t);
}
void drawIdle(){
  tft.fillScreen(C_BG);
  drawHdr(String(DEVICE_NAME));

  tft.drawRoundRect(4,42,120,48,4,C_BTN2);
  tft.setTextSize(1);
  tft.setCursor(8,50);
  if(WiFi.status()==WL_CONNECTED){
    tft.setTextColor(C_GREEN,C_BG);
    String s=WiFi.SSID();
    if(s.length()>14) s=s.substring(0,14);
    tft.print(s);
    tft.setCursor(8,63);
    tft.setTextColor(C_GRAY,C_BG);
    tft.print(WiFi.localIP().toString());
  }else if(wifiState==WS_TRYING || wifiState==WS_SCANNING){
    tft.setTextColor(C_YELLOW,C_BG);
    tft.print("Auto reconnect...");
    tft.setCursor(8,63);
    tft.setTextColor(C_GRAY,C_BG);
    if(wifiTryIdx>=0 && wifiTryIdx<savedNetCnt){
      String s=savedNets[wifiTryIdx].ssid;
      if(s.length()>14) s=s.substring(0,14);
      tft.print(s);
    }else{
      tft.print("Background scan");
    }
  }else{
    tft.setTextColor(C_ORANGE,C_BG);
    tft.print("Not connected");
    tft.setCursor(8,63);
    tft.setTextColor(C_GRAY,C_BG);
    tft.print("Runs in background");
  }
  tft.setCursor(8,76);
  tft.setTextColor(C_GRAY,C_BG);
  tft.print(timeDisp());

  drawStatus();
  tft.drawLine(0,96,240,96,C_HDR);

  int ins=0;
  for(int i=0;i<eCnt;i++) if(eIn[i]) ins++;

  tft.fillRoundRect(4,100,110,38,4,C_BTN);
  tft.setTextColor(C_CYAN,C_BTN); tft.setTextSize(1); tft.setCursor(10,106); tft.print("Registered");
  tft.setTextColor(C_WHITE,C_BTN); tft.setTextSize(2); tft.setCursor(10,117); tft.print(eCnt);

  tft.fillRoundRect(120,100,116,38,4,C_BTN);
  tft.setTextColor(C_YELLOW,C_BTN); tft.setTextSize(1); tft.setCursor(126,106); tft.print("Inside now");
  tft.setTextColor(C_GREEN,C_BTN); tft.setTextSize(2); tft.setCursor(126,117); tft.print(ins);

  tft.setCursor(8,146); tft.setTextSize(1);
  if(rfidMode==MD_ENROLL_CARD){
    tft.setTextColor(C_YELLOW,C_BG);
    tft.print("Mode: ENROLL - Scan card");
  }else if(rfidMode==MD_ENROLL_NAME){
    tft.setTextColor(C_YELLOW,C_BG);
    tft.print("Mode: ENROLL - Enter name");
  }else{
    tft.setTextColor(C_CYAN,C_BG);
    String loc="Loc: "+cropText(selectedLocationLabel(),22);
    tft.print(loc);
  }

  drawAnimZone();

  tft.fillRoundRect(2,290,74,28,4,C_BTN2); tft.setTextColor(C_WHITE,C_BTN2); tft.setTextSize(1); tft.setCursor(8,300); tft.print("EMP. LIST");
  tft.fillRoundRect(80,290,74,28,4,C_BTN);  tft.setTextColor(C_WHITE,C_BTN);  tft.setCursor(86,300); tft.print("ADD PERSON");
  tft.fillRoundRect(158,290,80,28,4,C_SETUP); tft.setTextColor(C_WHITE,C_SETUP); tft.setCursor(178,300); tft.print("SETTINGS");

  lastIdleDraw=millis();
}
void drawWelcome(const String& name,const String& action){
  tft.fillScreen(C_BG);
  tft.fillRect(0,0,240,72,C_DKGRN);
  tft.setTextColor(C_WHITE,C_DKGRN); tft.setTextSize(3); tft.setCursor(22,8); tft.print("ACCESS OK");
  tft.setTextSize(1); tft.setCursor(60,52); tft.print("Identity verified");

  tft.setTextSize(4); tft.setTextColor(C_GREEN,C_BG); tft.setCursor(96,84); tft.print("OK");
  tft.setTextSize(2); tft.setTextColor(C_WHITE,C_BG); tft.setCursor(10,140); tft.print("Welcome,");
  int nx=(240-(int)name.length()*12)/2; if(nx<4) nx=4;
  tft.setTextColor(C_GREEN,C_BG); tft.setCursor(nx,165); tft.print(name);

  tft.setTextSize(1); tft.setTextColor(C_CYAN,C_BG); tft.setCursor(8,205);
  tft.print(action=="CHECK-IN"?"Checked IN - Have a great shift!":"Checked OUT - See you next time!");

  tft.setTextColor(C_GRAY,C_BG); tft.setCursor(8,220); tft.print(timeDisp());
  uint16_t bc=(action=="CHECK-IN")?C_DKGRN:C_DKBLU;
  tft.fillRoundRect(50,240,140,32,6,bc);
  tft.setTextColor(C_WHITE,bc); tft.setTextSize(2); tft.setCursor(60,248); tft.print(action);

  tft.fillRect(0,295,240,25,C_DKGRN); tft.setTextColor(C_WHITE,C_DKGRN); tft.setTextSize(1); tft.setCursor(76,303); tft.print("GateX System");
  scrMs=millis(); scr=S_WELCOME;
}
void drawError(const String& l1,const String& l2){
  tft.fillScreen(C_BG);
  tft.fillRect(0,0,240,72,C_RED);
  tft.setTextColor(C_WHITE,C_RED); tft.setTextSize(2); tft.setCursor(18,6); tft.print("ACCESS DENIED");
  tft.setTextSize(1); tft.setCursor(60,50); tft.print("Not authorized");

  tft.setTextSize(4); tft.setTextColor(C_RED,C_BG); tft.setCursor(96,84); tft.print("X");
  tft.setTextSize(2); tft.setTextColor(C_WHITE,C_BG); tft.setCursor(8,152); tft.print(l1);
  tft.setTextSize(1); tft.setTextColor(C_ORANGE,C_BG); tft.setCursor(8,178); tft.print(l2);
  tft.setTextColor(C_GRAY,C_BG); tft.setCursor(8,196); tft.print(timeDisp());
  tft.setCursor(8,215); tft.print("Tap screen to dismiss");

  tft.fillRect(0,295,240,25,C_RED);
  tft.setTextColor(C_WHITE,C_RED); tft.setTextSize(1); tft.setCursor(76,303); tft.print("GateX System");
  scrMs=millis(); scr=S_ERROR;
}
void drawEnroll(){
  tft.fillScreen(C_BG);
  tft.fillRect(0,0,240,40,C_ORANGE);
  tft.setTextColor(C_BG,C_ORANGE); tft.setTextSize(2); tft.setCursor(30,11); tft.print("ENROLL MODE");
  tft.setTextSize(1); tft.setTextColor(C_WHITE,C_BG);
  tft.setCursor(8,56); tft.print("Scan a new card to register.");
  tft.setCursor(8,72); tft.print("Or press Cancel.");
  tft.drawRoundRect(80,110,80,55,8,C_ORANGE); tft.setTextColor(C_ORANGE,C_BG); tft.setTextSize(3); tft.setCursor(98,124); tft.print("<<");
  tft.setTextSize(1); tft.setTextColor(C_GRAY,C_BG); tft.setCursor(40,186); tft.print("Waiting for RFID card...");
  tft.fillRoundRect(70,220,100,34,6,C_RED); tft.setTextColor(C_WHITE,C_RED); tft.setTextSize(2); tft.setCursor(88,228); tft.print("Cancel");
}
void drawInfoScreen(const String& title,uint16_t col,const String& l1,const String& l2="",int waitMs=1200){
  tft.fillScreen(C_BG);
  drawHdr(title,col);
  tft.setTextColor(C_WHITE,C_BG); tft.setTextSize(1);
  tft.setCursor(8,90); tft.print(l1);
  if(l2.length()){
    tft.setTextColor(C_GRAY,C_BG);
    tft.setCursor(8,108); tft.print(l2);
  }
  delay(waitMs);
}

// ===================== KEYBOARD =====================
const char* kLo[]={"qwertyuiop","asdfghjkl","zxcvbnm"};
const char* kUp[]={"QWERTYUIOP","ASDFGHJKL","ZXCVBNM"};
const char* kNm[]={"1234567890","!@#$%^&*()","-.,:;'\" "};

void drawKb(){
  const char** rows=(kbSh==0)?kLo:(kbSh==1)?kUp:kNm;
  int sY=114,kH=34,kW=22,gap=2;
  for(int r=0;r<3;r++){
    int len=strlen(rows[r]);
    int sX=(240-(len*(kW+gap)-gap))/2;
    for(int k=0;k<len;k++){
      int kx=sX+k*(kW+gap),ky=sY+r*(kH+gap);
      tft.fillRoundRect(kx,ky,kW,kH,3,C_BTN);
      tft.setTextColor(C_WHITE,C_BTN); tft.setTextSize(2);
      tft.setCursor(kx+5,ky+9); tft.print(rows[r][k]);
    }
  }
  int bY=sY+3*(kH+gap);
  tft.fillRoundRect(2,bY,38,kH,3,kbSh>0?C_ORANGE:C_BTN2); tft.setTextColor(C_WHITE,kbSh>0?C_ORANGE:C_BTN2); tft.setTextSize(1);
  tft.setCursor(5,bY+13); tft.print(kbSh==2?"123":(kbSh==1?"ABC":"SFT"));
  tft.fillRoundRect(44,bY,80,kH,3,C_BTN); tft.setTextColor(C_WHITE,C_BTN); tft.setCursor(68,bY+13); tft.print("SPACE");
  tft.fillRoundRect(128,bY,46,kH,3,C_BTN2); tft.setTextColor(C_WHITE,C_BTN2); tft.setCursor(133,bY+13); tft.print("DEL");
  tft.fillRoundRect(178,bY,58,kH,3,C_DKGRN); tft.setTextColor(C_WHITE,C_DKGRN); tft.setCursor(185,bY+13); tft.print("SAVE");
}
char kbHit(uint16_t tx,uint16_t ty){
  const char** rows=(kbSh==0)?kLo:(kbSh==1)?kUp:kNm;
  int sY=114,kH=34,kW=22,gap=2;
  for(int r=0;r<3;r++){
    int len=strlen(rows[r]);
    int sX=(240-(len*(kW+gap)-gap))/2;
    for(int k=0;k<len;k++){
      int kx=sX+k*(kW+gap),ky=sY+r*(kH+gap);
      if(inBox(tx,ty,kx,ky,kW,kH)) return rows[r][k];
    }
  }
  int bY=sY+3*(kH+gap);
  if(inBox(tx,ty,2,bY,38,kH)) return '\t';
  if(inBox(tx,ty,44,bY,80,kH)) return ' ';
  if(inBox(tx,ty,128,bY,46,kH)) return '\b';
  if(inBox(tx,ty,178,bY,58,kH)) return '\n';
  return 0;
}
void drawEnrollName(const String& uid){
  tft.fillScreen(C_BG);
  tft.fillRect(0,0,240,40,C_ORANGE);
  tft.setTextColor(C_BG,C_ORANGE); tft.setTextSize(2); tft.setCursor(42,11); tft.print("NEW CARD");
  tft.setTextSize(1); tft.setTextColor(C_CYAN,C_BG); tft.setCursor(8,48); tft.print("UID: "); tft.print(uid);
  tft.setTextColor(C_WHITE,C_BG); tft.setCursor(8,64); tft.print("Enter person name:");
  tft.drawRoundRect(6,76,228,28,4,C_GRAY);
  tft.setTextColor(C_WHITE,C_BG); tft.setTextSize(1); tft.setCursor(12,86);
  String d=kbIn; if(d.length()>18) d=d.substring(d.length()-18);
  tft.print(d); tft.print("_");
  drawKb();
}
void drawWList(){
  tft.fillScreen(C_BG);
  drawHdr("Select WiFi",C_DKBLU);

  tft.fillRoundRect(4,44,44,22,4,C_BTN2); tft.setTextColor(C_WHITE,C_BTN2); tft.setTextSize(1); tft.setCursor(10,51); tft.print("< Back");
  tft.fillRoundRect(54,44,60,22,4,C_BTN); tft.setTextColor(C_WHITE,C_BTN); tft.setCursor(62,51); tft.print("Rescan");

  if(scanning){
    tft.setTextColor(C_YELLOW,C_BG);
    tft.setCursor(30,120); tft.print("Scanning...");
    return;
  }
  if(scanCnt<=0){
    tft.setTextColor(C_GRAY,C_BG);
    tft.setCursor(30,120); tft.print("No networks found.");
    tft.setCursor(30,136); tft.print("Press Rescan.");
    return;
  }

  for(int i=0;i<7;i++){
    int idx=i+wOff;
    if(idx>=scanCnt) break;
    int iy=72+i*32;

    bool saved=false;
    for(int j=0;j<savedNetCnt;j++){
      if(savedNets[j].ssid==userScanAps[idx].ssid){saved=true;break;}
    }
    bool isConn=(WiFi.status()==WL_CONNECTED && WiFi.SSID()==userScanAps[idx].ssid);
    uint16_t col=isConn?C_DKGRN:(saved?C_ROWIN:C_BTN);

    tft.fillRoundRect(4,iy,232,30,4,col);
    tft.setTextColor(C_WHITE,col); tft.setTextSize(1); tft.setCursor(10,iy+5);
    String s=userScanAps[idx].ssid; if(s.length()>18) s=s.substring(0,18); tft.print(s);
    if(saved){ tft.setTextColor(C_CYAN,col); tft.print(" [saved]"); }

    tft.setCursor(10,iy+17); tft.setTextColor(C_GRAY,col);
    tft.print(String(userScanAps[idx].rssi)+"dBm  "+((userScanAps[idx].enc==WIFI_AUTH_OPEN)?"OPEN":"LOCK"));
  }
  if(wOff>0) tft.fillTriangle(120,70,110,80,130,80,C_GRAY);
  if(wOff+7<scanCnt) tft.fillTriangle(120,316,110,306,130,306,C_GRAY);
}
void drawWPass(){
  tft.fillScreen(C_BG);
  drawHdr("Enter Password",C_DKBLU);
  tft.setTextSize(1); tft.setTextColor(C_CYAN,C_BG); tft.setCursor(8,46); tft.print("SSID: "); tft.print(pSSID.substring(0,22));
  tft.drawRoundRect(6,60,228,28,4,C_GRAY);
  tft.setTextColor(C_WHITE,C_BG); tft.setCursor(12,70);

  String d="";
  for(int i=0;i<(int)kbIn.length()-2;i++) d+="*";
  if((int)kbIn.length()>=2) d+=kbIn.substring(kbIn.length()-2);
  else if(kbIn.length()==1) d=kbIn;
  if(d.length()>22) d=d.substring(d.length()-22);
  tft.print(d); tft.print("_");

  tft.fillRoundRect(4,94,50,22,4,C_BTN2);
  tft.setTextColor(C_WHITE,C_BTN2); tft.setCursor(10,101); tft.print("< Back");
  drawKb();
}
void drawEmpList(){
  tft.fillScreen(C_BG);
  drawHdr("Employees",C_DKBLU);
  tft.fillRoundRect(4,42,44,22,4,C_BTN2); tft.setTextColor(C_WHITE,C_BTN2); tft.setTextSize(1); tft.setCursor(10,49); tft.print("< Back");
  tft.fillRoundRect(54,42,60,22,4,C_DKGRN); tft.setTextColor(C_WHITE,C_DKGRN); tft.setCursor(62,49); tft.print("+ Add New");

  if(!eCnt){
    tft.setTextColor(C_GRAY,C_BG);
    tft.setCursor(30,140); tft.print("No employees.");
    return;
  }

  for(int i=0;i<7;i++){
    int idx=i+eOff;
    if(idx>=eCnt) break;
    int iy=70+i*34;
    uint16_t col=eIn[idx]?C_ROWIN:C_BTN;
    tft.fillRoundRect(4,iy,232,32,4,col);
    tft.setTextColor(C_WHITE,col); tft.setTextSize(1); tft.setCursor(10,iy+5);
    String nm=eName[idx]; if(nm.length()>20) nm=nm.substring(0,20); tft.print(nm);
    tft.setTextColor(C_GRAY,col); tft.setCursor(10,iy+17); tft.print(eUID[idx]);
    tft.setCursor(168,iy+5); tft.setTextColor(eIn[idx]?C_GREEN:C_ORANGE,col); tft.print(eIn[idx]?"IN":"OUT");
    tft.fillRoundRect(216,iy+2,16,16,3,C_RED); tft.setTextColor(C_WHITE,C_RED); tft.setCursor(219,iy+6); tft.print("X");
  }
  if(eOff>0) tft.fillTriangle(120,68,110,78,130,78,C_GRAY);
  if(eOff+7<eCnt) tft.fillTriangle(120,316,110,306,130,306,C_GRAY);
}
void drawSettings(){
  tft.fillScreen(C_BG);
  drawHdr("Settings",C_SETUP);
  tft.setTextSize(1);
  tft.setTextColor(C_GRAY,C_BG);
  tft.setCursor(8,46); tft.print("Protected actions need the admin PIN");

  tft.fillRoundRect(8,64,224,38,6,C_BTN2);
  tft.setTextColor(C_WHITE,C_BTN2);
  tft.setCursor(16,74); tft.print("WiFi Networks");
  tft.setCursor(16,86); tft.setTextColor(C_GRAY,C_BTN2); tft.print("Manage saved WiFi ("); tft.print(savedNetCnt); tft.print(" saved)");

  tft.fillRoundRect(8,108,224,38,6,C_BTN2);
  tft.setTextColor(C_WHITE,C_BTN2);
  tft.setCursor(16,118); tft.print("Cloud & Telegram");
  tft.setCursor(16,130); tft.setTextColor(C_GRAY,C_BTN2); tft.print("Endpoint + customer Telegram bot");

  tft.fillRoundRect(8,152,224,38,6,C_BTN2);
  tft.setTextColor(C_WHITE,C_BTN2);
  tft.setCursor(16,162); tft.print("Location & Time");
  tft.setCursor(16,174); tft.setTextColor(C_GRAY,C_BTN2); tft.print(cropText(selectedLocationLabel(),28));

  tft.fillRoundRect(8,196,224,38,6,C_BTN2);
  tft.setTextColor(C_WHITE,C_BTN2);
  tft.setCursor(16,206); tft.print("Change Admin PIN");
  tft.setCursor(16,218); tft.setTextColor(C_GRAY,C_BTN2); tft.print("Requires current PIN");

  tft.fillRoundRect(8,240,224,38,6,C_BTN);
  tft.setTextColor(C_WHITE,C_BTN);
  tft.setCursor(16,250); tft.print("Recalibrate Touch");
  tft.setCursor(16,262); tft.setTextColor(C_GRAY,C_BTN); tft.print("Run touch calibration");

  tft.fillRoundRect(8,290,100,28,4,C_BTN2);
  tft.setTextColor(C_WHITE,C_BTN2);
  tft.setCursor(16,300); tft.print("< Back");
}
void drawWifiMgr(){
  tft.fillScreen(C_BG);
  drawHdr("WiFi Manager",C_DKBLU);
  tft.setTextSize(1); tft.setTextColor(C_GRAY,C_BG);
  tft.setCursor(8,46); tft.print("Saved networks (max 5):");

  if(savedNetCnt==0){
    tft.setTextColor(C_ORANGE,C_BG);
    tft.setCursor(8,80); tft.print("No networks saved.");
  }else{
    for(int i=0;i<savedNetCnt&&i<5;i++){
      int iy=62+i*34;
      bool active=(WiFi.status()==WL_CONNECTED&&WiFi.SSID()==savedNets[i].ssid);
      uint16_t col=active?C_DKGRN:C_BTN;
      tft.fillRoundRect(4,iy,200,30,4,col);
      tft.setTextColor(C_WHITE,col);
      String nm=savedNets[i].ssid; if(nm.length()>18) nm=nm.substring(0,18);
      tft.setCursor(10,iy+5); tft.print(nm);
      tft.setCursor(10,iy+17); tft.setTextColor(C_GRAY,col); tft.print(active?"CONNECTED":"saved");

      tft.fillRoundRect(208,iy+2,28,26,4,C_RED);
      tft.setTextColor(C_WHITE,C_RED); tft.setCursor(212,iy+10); tft.print("Del");
    }
  }

  tft.fillRoundRect(4,240,224,36,6,C_DKGRN);
  tft.setTextColor(C_WHITE,C_DKGRN); tft.setTextSize(1);
  tft.setCursor(44,252); tft.print("+ Add New Network");
  tft.setCursor(68,264); tft.setTextColor(C_BG,C_DKGRN); tft.print("Scan & connect");

  tft.fillRoundRect(4,284,100,28,4,C_BTN2);
  tft.setTextColor(C_WHITE,C_BTN2); tft.setCursor(12,294); tft.print("< Back");
}
void drawCloudSetup(){
  tft.fillScreen(C_BG);
  drawHdr("Cloud + Telegram", C_DKBLU);
  tft.setTextSize(1);

  tft.setTextColor(C_CYAN,C_BG);
  tft.setCursor(8,44); tft.print("Cloud: "); tft.print(cloudReady()?"READY":"OFF / INCOMPLETE");

  tft.setTextColor(telegramReady()?C_GREEN:C_ORANGE,C_BG);
  tft.setCursor(8,58); tft.print("Telegram: "); tft.print(telegramReady()?"READY":"OFF / INCOMPLETE");

  tft.setTextColor(WiFi.status()==WL_CONNECTED?C_GREEN:C_RED,C_BG);
  tft.setCursor(8,72); tft.print("WiFi: ");
  String ws = WiFi.status()==WL_CONNECTED ? WiFi.SSID() : String("NOT CONNECTED");
  if(ws.length()>22) ws = ws.substring(0,22);
  tft.print(ws);

  tft.setTextColor(portalActive?C_GREEN:C_ORANGE,C_BG);
  tft.setCursor(8,86); tft.print("Portal: "); tft.print(portalActive?"ACTIVE (5 min)":"STOPPED");

  tft.setTextColor(C_GRAY,C_BG);
  tft.setCursor(8,102);
  String ep = cloud.endpointUrl.length()?cloud.endpointUrl:String("No endpoint saved");
  if(ep.length()>34) ep = ep.substring(0,34);
  tft.print(ep);

  tft.setCursor(8,116);
  String tgLine = tgCfg.chatId.length()?String("Chat: ")+tgCfg.chatId:String("No Telegram chat saved");
  if(tgLine.length()>34) tgLine=tgLine.substring(0,34);
  tft.print(tgLine);

  tft.fillRoundRect(8,148,108,38,6,C_DKGRN);
  tft.setTextColor(C_WHITE,C_DKGRN); tft.setCursor(23,162); tft.print("START");

  tft.fillRoundRect(124,148,108,38,6,C_RED);
  tft.setTextColor(C_WHITE,C_RED); tft.setCursor(149,162); tft.print("STOP");

  tft.fillRoundRect(8,198,70,34,6,C_BTN);
  tft.setTextColor(C_WHITE,C_BTN); tft.setCursor(22,211); tft.print("CLOUD");

  tft.fillRoundRect(85,198,70,34,6,C_BTN2);
  tft.setTextColor(C_WHITE,C_BTN2); tft.setCursor(111,211); tft.print("TG");

  tft.fillRoundRect(162,198,70,34,6,C_ORANGE);
  tft.setTextColor(C_WHITE,C_ORANGE); tft.setCursor(175,211); tft.print("CLEAR");

  if(WiFi.status()==WL_CONNECTED){
    tft.setTextColor(C_GRAY,C_BG);
    tft.setCursor(8,250);
    String p=portalInfoUrl();
    if(p.length()>34) p=p.substring(0,34);
    tft.print(p);
  }else{
    tft.setTextColor(C_GRAY,C_BG);
    tft.setCursor(8,250); tft.print("Connect WiFi before portal setup");
  }

  tft.setCursor(8,266); tft.setTextColor(C_CYAN,C_BG); tft.print("Portal guide: BotFather + DB setup");

  tft.fillRoundRect(8,290,100,28,4,C_BTN2);
  tft.setTextColor(C_WHITE,C_BTN2);
  tft.setCursor(16,300); tft.print("< Back");
}
void drawTimeSetup(){
  tft.fillScreen(C_BG);
  drawHdr("Location & Time", C_SETUP);
  tft.setTextSize(1);

  tft.fillRoundRect(4,42,52,22,4,C_BTN2);
  tft.setTextColor(C_WHITE,C_BTN2);
  tft.setCursor(10,49); tft.print("< Back");

  tft.fillRoundRect(180,42,56,22,4,C_DKGRN);
  tft.setTextColor(C_WHITE,C_DKGRN);
  tft.setCursor(193,49); tft.print("Sync");

  tft.setTextColor(C_CYAN,C_BG);
  tft.setCursor(8,72); tft.print("Selected:");
  tft.setTextColor(C_WHITE,C_BG);
  tft.setCursor(66,72); tft.print(cropText(selectedLocationLabel(),22));

  tft.setTextColor(C_GRAY,C_BG);
  tft.setCursor(8,88); tft.print(cropText(selectedLocationNote(),28));

  tft.setTextColor(timeSynced?C_GREEN:C_ORANGE,C_BG);
  tft.setCursor(8,104); tft.print(timeFull());

  int startY=124;
  for(int i=0;i<TZ_VISIBLE;i++){
    int idx=tzOffset+i;
    if(idx>=TZ_COUNT) break;
    int iy=startY+i*36;
    bool selected=(idx==tzIndex);
    uint16_t col=selected?C_DKGRN:C_BTN;

    tft.fillRoundRect(4,iy,232,32,4,col);
    tft.setTextColor(C_WHITE,col); tft.setTextSize(1);
    tft.setCursor(10,iy+5); tft.print(cropText(String(tzOptions[idx].label),24));
    tft.setTextColor(C_GRAY,col);
    tft.setCursor(10,iy+18); tft.print(tzOptions[idx].note);
  }

  if(tzOffset>0) tft.fillTriangle(120,118,110,128,130,128,C_GRAY);
  if(tzOffset+TZ_VISIBLE<TZ_COUNT) tft.fillTriangle(120,316,110,306,130,306,C_GRAY);
}

// ===================== PIN SCREEN =====================
void drawPin(const String& title,const String& subtitle){
  tft.fillScreen(C_BG);
  tft.fillRect(0,0,240,44,C_PURPLE);
  tft.setTextColor(C_WHITE,C_PURPLE); tft.setTextSize(2);
  int tx=(240-(int)title.length()*12)/2; if(tx<4) tx=4;
  tft.setCursor(tx,13); tft.print(title);

  if(subtitle.length()>0){
    tft.setTextSize(1); tft.setTextColor(C_YELLOW,C_BG); tft.setCursor(8,52); tft.print(subtitle);
  }

  tft.drawRoundRect(60,66,120,36,6,C_GRAY);
  for(int i=0;i<4;i++){
    int dx=84+i*26;
    if(i<(int)pinInput.length()) tft.fillCircle(dx,84,9,C_GREEN);
    else tft.drawCircle(dx,84,9,C_GRAY);
  }

  int bW=64,bH=46,bGap=4,sX=8,sY=116;
  const char* labels[]={"1","2","3","4","5","6","7","8","9","<","0","X"};
  for(int r=0;r<4;r++) for(int c=0;c<3;c++){
    int idx=r*3+c,bx=sX+c*(bW+bGap),by=sY+r*(bH+bGap);
    uint16_t col=(idx==9)?C_ORANGE:(idx==11)?C_RED:C_BTN;
    tft.fillRoundRect(bx,by,bW,bH,6,col);
    tft.setTextColor(C_WHITE,col); tft.setTextSize(2);
    tft.setCursor(bx+(bW-(int)strlen(labels[idx])*12)/2,by+16); tft.print(labels[idx]);
  }
}
char pinPadHit(uint16_t tx,uint16_t ty){
  int bW=64,bH=46,bGap=4,sX=8,sY=116;
  const char keys[]={'1','2','3','4','5','6','7','8','9','B','0','C'};
  for(int r=0;r<4;r++) for(int c=0;c<3;c++){
    int idx=r*3+c,bx=sX+c*(bW+bGap),by=sY+r*(bH+bGap);
    if(inBox(tx,ty,bx,by,bW,bH)) return keys[idx];
  }
  return 0;
}
void enterPin(PinAction action,Scr returnTo,const String& title,const String& sub=""){
  pinAction=action;
  pinReturnScr=returnTo;
  pinInput="";
  pinScreenTitle=title;
  drawPin(title,sub);
  scr=S_PIN;
}
void pinSuccess(){
  buzzPinOk();
  PinAction act=pinAction;
  String acceptedPin=pinInput;
  pinAction=PIN_NONE;

  switch(act){
    case PIN_WIFI:
      drawWifiMgr();
      scr=S_WIFIMGR;
      break;

    case PIN_ADDPERSON:
      rfidMode=MD_ENROLL_CARD;
      kbIn="";
      drawEnroll();
      scr=S_EWAIT;
      break;

    case PIN_EMPLIST:
      eOff=0;
      drawEmpList();
      scr=S_EMPLIST;
      break;

    case PIN_CLOUD:
      drawCloudSetup();
      scr=S_CLOUDSETUP;
      break;

    case PIN_CHANGE_OLD:
      pinInput="";
      pinScreenTitle="New PIN";
      pinAction=PIN_CHANGE_NEW;
      drawPin("New PIN","Enter your new 4-digit PIN");
      scr=S_PIN;
      break;

    case PIN_CHANGE_NEW:
      adminPIN=acceptedPin;
      savePIN();
      tgSend("Admin PIN changed at "+timeFull());
      tft.fillScreen(C_BG); tft.fillRect(0,100,240,60,C_DKGRN);
      tft.setTextColor(C_WHITE,C_DKGRN); tft.setTextSize(2); tft.setCursor(30,118); tft.print("PIN Changed!");
      delay(1200);
      drawSettings();
      scr=S_SETTINGS;
      break;

    default:
      drawIdle();
      scr=S_IDLE;
      break;
  }
}
void pinWrong(){
  buzzPinErr();
  pinInput="";
  tft.drawRoundRect(60,66,120,36,6,C_RED);
  for(int i=0;i<4;i++) tft.fillCircle(84+i*26,84,9,C_RED);
  delay(400);
  drawPin(pinScreenTitle,"Wrong PIN - try again");
  scr=S_PIN;
}

// ===================== TOUCH HANDLER =====================
void handleTouch(){
  uint16_t tx,ty;
  if(!touchPress(tx,ty)) return;

  if(scr==S_PIN){
    char k=pinPadHit(tx,ty);
    if(k=='C'){
      pinAction=PIN_NONE;
      pinInput="";
      drawIdle();
      scr=S_IDLE;
      return;
    }
    if(k=='B'){
      if(pinInput.length()>0) pinInput.remove(pinInput.length()-1);
      drawPin(pinScreenTitle);
      return;
    }
    if(k>='0'&&k<='9'){
      if(pinInput.length()<4){
        pinInput+=k;
        drawPin(pinScreenTitle);
        if(pinInput.length()==4){
          bool ok=(pinAction==PIN_CHANGE_NEW)?true:(pinInput==adminPIN);
          if(ok) pinSuccess();
          else pinWrong();
        }
      }
      return;
    }
    return;
  }

  if(scr==S_SETTINGS){
    if(inBox(tx,ty,8,290,100,28)){ drawIdle(); scr=S_IDLE; return; }
    if(inBox(tx,ty,8,64,224,38)){ enterPin(PIN_WIFI,S_SETTINGS,"Enter PIN","WiFi Manager requires PIN"); return; }
    if(inBox(tx,ty,8,108,224,38)){ enterPin(PIN_CLOUD,S_SETTINGS,"Enter PIN","Cloud + Telegram setup requires PIN"); return; }
    if(inBox(tx,ty,8,152,224,38)){ tzOffset=(tzIndex/TZ_VISIBLE)*TZ_VISIBLE; drawTimeSetup(); scr=S_TIMESETUP; return; }
    if(inBox(tx,ty,8,196,224,38)){ enterPin(PIN_CHANGE_OLD,S_SETTINGS,"Current PIN","Enter current PIN first"); return; }
    if(inBox(tx,ty,8,240,224,38)){
      SPIFFS.remove(CAL_FILE);
      tft.fillScreen(C_BG); drawHdr("Calibrating...");
      tft.setTextColor(C_YELLOW,C_BG); tft.setTextSize(1);
      tft.setCursor(20,140); tft.print("Touch calibration starting...");
      delay(600);
      runCal();
      drawIdle(); scr=S_IDLE;
      return;
    }
    return;
  }

  if(scr==S_TIMESETUP){
    if(inBox(tx,ty,4,42,52,22)){
      drawSettings();
      scr=S_SETTINGS;
      return;
    }
    if(inBox(tx,ty,180,42,56,22)){
      bool ok=false;
      if(WiFi.status()==WL_CONNECTED){
        applyTimezone(true);
        ok=timeSynced;
      }
      drawInfoScreen(ok?"Time synced":"Sync pending",
                     ok?C_DKGRN:C_ORANGE,
                     ok?timeFull():"Connect WiFi to sync",
                     cropText(selectedLocationLabel(),26),
                     1400);
      drawTimeSetup();
      scr=S_TIMESETUP;
      return;
    }
    if(inBox(tx,ty,104,112,32,18) && tzOffset>0){
      tzOffset-=TZ_VISIBLE;
      if(tzOffset<0) tzOffset=0;
      drawTimeSetup();
      return;
    }
    if(inBox(tx,ty,104,300,32,18) && tzOffset+TZ_VISIBLE<TZ_COUNT){
      tzOffset+=TZ_VISIBLE;
      if(tzOffset>=TZ_COUNT) tzOffset=TZ_COUNT-TZ_VISIBLE;
      if(tzOffset<0) tzOffset=0;
      drawTimeSetup();
      return;
    }
    int startY=124;
    for(int i=0;i<TZ_VISIBLE;i++){
      int idx=tzOffset+i;
      if(idx>=TZ_COUNT) break;
      int iy=startY+i*36;
      if(inBox(tx,ty,4,iy,232,32)){
        tzIndex=idx;
        saveTimezone();
        applyTimezone(true);
        buzzOk();
        drawTimeSetup();
        scr=S_TIMESETUP;
        return;
      }
    }
    return;
  }

  if(scr==S_CLOUDSETUP){
    if(inBox(tx,ty,8,290,100,28)){
      stopPortal();
      drawSettings();
      scr=S_SETTINGS;
      return;
    }
    if(inBox(tx,ty,8,148,108,38)){
      if(WiFi.status()!=WL_CONNECTED){
        drawInfoScreen("No WiFi",C_RED,"Connect WiFi first","Phone must use same network",1400);
      }else{
        startPortal();
        drawInfoScreen("Portal ON",C_DKGRN,portalInfoUrl(),"Open on phone",1200);
      }
      drawCloudSetup();
      scr=S_CLOUDSETUP;
      return;
    }
    if(inBox(tx,ty,124,148,108,38)){
      stopPortal();
      drawInfoScreen("Portal OFF",C_ORANGE,"Local setup closed","",900);
      drawCloudSetup();
      scr=S_CLOUDSETUP;
      return;
    }
    if(inBox(tx,ty,8,198,70,34)){
      int code=0;
      String resp;
      bool ok=cloudTestNow("SCREEN_TEST",code,resp);
      drawInfoScreen(ok?"Cloud OK":"Cloud FAIL",
                     ok?C_DKGRN:C_RED,
                     "HTTP: "+String(code),
                     resp.length()?resp.substring(0,28):"",
                     1800);
      drawCloudSetup();
      scr=S_CLOUDSETUP;
      return;
    }
    if(inBox(tx,ty,85,198,70,34)){
      int code=0;
      String resp;
      bool ok=tgTestNow(code,resp);
      drawInfoScreen(ok?"TG OK":"TG FAIL",
                     ok?C_DKGRN:C_RED,
                     "HTTP: "+String(code),
                     resp.length()?resp.substring(0,28):"",
                     1800);
      drawCloudSetup();
      scr=S_CLOUDSETUP;
      return;
    }
    if(inBox(tx,ty,162,198,70,34)){
      clearRemoteCfg();
      drawInfoScreen("Cleared",C_ORANGE,"Cloud + Telegram removed","",1000);
      drawCloudSetup();
      scr=S_CLOUDSETUP;
      return;
    }
    return;
  }

  if(scr==S_WIFIMGR){
    if(inBox(tx,ty,4,284,100,28)){ drawSettings(); scr=S_SETTINGS; return; }
    if(inBox(tx,ty,4,240,224,36)){
      wifiStopBgScan();
      if(wifiState==WS_SCANNING){
        wifiState=WS_WAIT_RECONNECT;
        wifiRetryDelayMs=WIFI_SCAN_BACKOFF_MS;
        wifiStateMs=millis();
      }
      wOff=0;
      clearUserScanCache();
      scanning=true;
      userWifiScanRunning=true;
      scanMs=millis();
      WiFi.scanDelete();
      WiFi.scanNetworks(true,false);
      drawWList(); scr=S_WLIST;
      return;
    }
    for(int i=0;i<savedNetCnt&&i<5;i++){
      int iy=62+i*34;
      if(inBox(tx,ty,208,iy+2,28,26)){
        String rn=savedNets[i].ssid;
        for(int j=i;j<savedNetCnt-1;j++) savedNets[j]=savedNets[j+1];
        savedNetCnt--;
        saveWifis();
        tgSend("WiFi removed: "+rn);
        drawWifiMgr();
        return;
      }
    }
    return;
  }

  if(scr==S_IDLE){
    if(inBox(tx,ty,2,290,74,28)){ enterPin(PIN_EMPLIST,S_IDLE,"Enter PIN","Employee List access"); return; }
    if(inBox(tx,ty,80,290,74,28)){ enterPin(PIN_ADDPERSON,S_IDLE,"Enter PIN","Add Person access"); return; }
    if(inBox(tx,ty,158,290,80,28)){ drawSettings(); scr=S_SETTINGS; return; }
    return;
  }

  if(scr==S_WELCOME || scr==S_ERROR){
    drawIdle(); scr=S_IDLE; return;
  }

  if(scr==S_WLIST){
    if(inBox(tx,ty,4,44,44,22)){
      if(scanning){
        scanning=false;
        userWifiScanRunning=false;
        WiFi.scanDelete();
      }
      drawWifiMgr(); scr=S_WIFIMGR; return;
    }
    if(inBox(tx,ty,54,44,60,22)){
      wifiStopBgScan();
      if(wifiState==WS_SCANNING){
        wifiState=WS_WAIT_RECONNECT;
        wifiRetryDelayMs=WIFI_SCAN_BACKOFF_MS;
        wifiStateMs=millis();
      }
      clearUserScanCache();
      scanning=true;
      userWifiScanRunning=true;
      scanMs=millis();
      WiFi.scanDelete();
      WiFi.scanNetworks(true,false);
      drawWList();
      return;
    }
    if(!scanning && scanCnt>0){
      for(int i=0;i<7;i++){
        int idx=i+wOff;
        if(idx>=scanCnt) break;
        if(inBox(tx,ty,4,72+i*32,232,30)){
          pSSID=userScanAps[idx].ssid;
          kbIn="";
          kbSh=0;
          drawWPass();
          scr=S_WPASS;
          return;
        }
      }
    }
    return;
  }

  if(scr==S_WPASS){
    if(inBox(tx,ty,4,94,50,22)){ kbIn=""; drawWList(); scr=S_WLIST; return; }

    char k=kbHit(tx,ty);
    if(k=='\t') kbSh=(kbSh+1)%3;
    else if(k=='\b'){ if(kbIn.length()>0) kbIn.remove(kbIn.length()-1); }
    else if(k=='\n'){
      addOrUpdateWifi(pSSID,kbIn);
      wifiRetryDelayMs=WIFI_RECONNECT_MS;
      wifiLastGoodSSID=pSSID;
      wifiBuildFallbackTryOrder();
      wifiStartTryIndex(0);

      tft.fillScreen(C_BG);
      drawHdr("Connecting...",C_DKBLU);
      tft.setTextColor(C_WHITE,C_BG); tft.setTextSize(1);
      tft.setCursor(8,60); tft.print("SSID: "); tft.print(pSSID);
      tft.setCursor(8,80); tft.setTextColor(C_YELLOW,C_BG); tft.print("Please wait...");
      tft.setCursor(8,100); tft.setTextColor(C_GRAY,C_BG); tft.print("Will auto-return in 12s");
      scrMs=millis();
      scr=S_WCONN;
      return;
    }
    else if(k!=0){
      if(kbIn.length()<63) kbIn+=k;
      if(kbSh==1) kbSh=0;
    }
    drawWPass();
    return;
  }

  if(scr==S_EWAIT){
    if(inBox(tx,ty,70,220,100,34)){
      rfidMode=MD_IDLE;
      drawIdle();
      scr=S_IDLE;
    }
    return;
  }

  if(scr==S_ENAME){
    char k=kbHit(tx,ty);
    if(k=='\t') kbSh=(kbSh+1)%3;
    else if(k=='\b'){ if(kbIn.length()>0) kbIn.remove(kbIn.length()-1); }
    else if(k=='\n'){
      if(kbIn.length()>0 && eCnt<MAXEMP){
        String savedName=kbIn;
        String savedUid=enrollUID;
        empAddLocal(savedUid,savedName);
        enrollUID=""; kbIn=""; rfidMode=MD_IDLE;
        tgSend("New employee: "+savedName+" ["+savedUid+"] "+timeFull());
        buzzOk();
        tft.fillScreen(C_BG); tft.fillRect(0,100,240,60,C_DKGRN);
        tft.setTextColor(C_WHITE,C_DKGRN); tft.setTextSize(2); tft.setCursor(30,118); tft.print("Saved!");
        tft.setTextColor(C_WHITE,C_BG); tft.setTextSize(1); tft.setCursor(8,180); tft.print(savedName);
        delay(1200);
        drawIdle(); scr=S_IDLE;
      }
      return;
    }
    else if(k!=0){
      if(kbIn.length()<30) kbIn+=k;
      if(kbSh==1) kbSh=0;
    }
    drawEnrollName(enrollUID);
    return;
  }

  if(scr==S_EMPLIST){
    if(inBox(tx,ty,4,42,44,22)){ drawIdle(); scr=S_IDLE; return; }
    if(inBox(tx,ty,54,42,60,22)){ enterPin(PIN_ADDPERSON,S_EMPLIST,"Enter PIN","Add Person access"); return; }
    for(int i=0;i<7;i++){
      int idx=i+eOff;
      if(idx>=eCnt) break;
      if(inBox(tx,ty,216,70+i*34+2,16,16)){
        String rn=eName[idx];
        empDeleteAt(idx);
        tgSend("Deleted: "+rn);
        buzzErr();
        drawEmpList();
        return;
      }
    }
    return;
  }
}

// ===================== RFID =====================
void rfidReinit(){
  digitalWrite(TOUCH_CS,HIGH);
  delay(5);
  rfid.PCD_Init();
  delay(20);
  rfid.PCD_SetAntennaGain(rfid.RxGain_max);
  lastReinit=millis();
}
void handleRFID(){
  if(millis()-lastCardMs<2000) return;

  digitalWrite(TOUCH_CS,HIGH);
  delayMicroseconds(20);
  if(!rfid.PICC_IsNewCardPresent()) return;
  if(!rfid.PICC_ReadCardSerial()){
    rfid.PICC_HaltA();
    return;
  }

  lastCardMs=millis();
  String uid=hexUID(rfid.uid.uidByte,rfid.uid.size);
  rfid.PICC_HaltA();
  rfid.PCD_StopCrypto1();
  digitalWrite(RFID_SS,HIGH);

  if(rfidMode==MD_ENROLL_CARD){
    int idx=empFind(uid);
    if(idx!=-1){
      drawError("ALREADY REG.",eName[idx]);
      buzzErr();
      tgSend("Already registered: "+eName[idx]+" ["+uid+"]");
      rfidMode=MD_IDLE;
    }else{
      enrollUID=uid;
      rfidMode=MD_ENROLL_NAME;
      kbIn="";
      kbSh=0;
      drawEnrollName(uid);
      scr=S_ENAME;
    }
  }else if(rfidMode==MD_IDLE){
    int idx=empFind(uid);
    if(idx==-1){
      drawError("UNKNOWN CARD",uid);
      buzzErr();
      tgSend("Unknown card: "+uid+" - "+timeFull());
    }else{
      String name=eName[idx];
      String act=eIn[idx]?"CHECK-OUT":"CHECK-IN";
      eIn[idx]=!eIn[idx];
      String ts=timeFull();
      drawWelcome(name,act);
      buzzOk();
      tgSend(name+" "+(act=="CHECK-IN"?"checked IN":"checked OUT")+"\n"+ts+"\n"+selectedLocationLabel());
      cloudLog(eUID[idx],name,act,ts);
      trigRedraw();
    }
  }
}

// ===================== SETUP =====================
void setup(){
  Serial.begin(115200);
  delay(300);
  Serial.println("[BOOT] GateX");

  pinMode(RFID_SS,OUTPUT);  digitalWrite(RFID_SS,HIGH);
  pinMode(RFID_RST,OUTPUT); digitalWrite(RFID_RST,HIGH);
  pinMode(TOUCH_CS,OUTPUT); digitalWrite(TOUCH_CS,HIGH);
  pinMode(TOUCH_IRQ,INPUT_PULLUP);

  SPI.begin(18,19,23);

  tft.init();
  tft.setRotation(2);
  tft.fillScreen(C_BG);
  drawHdr(String(DEVICE_NAME));
  tft.setTextColor(C_GRAY,C_BG); tft.setTextSize(1);
  tft.setCursor(40,140); tft.print("Initializing...");

  buzzInit();
  clearUserScanCache();

  if(!SPIFFS.begin(true)){
    Serial.println("[ERR] SPIFFS!");
  }else{
    empLoad();
    loadWifis();
    loadPIN();
    loadCloudCfg();
    loadTelegramCfg();
    loadTimezone();
  }

  if(!loadCal()){
    tft.setCursor(40,160); tft.setTextColor(C_YELLOW,C_BG); tft.print("Touch calibration...");
    delay(400);
    runCal();
    tft.fillScreen(C_BG);
    drawHdr(String(DEVICE_NAME));
    tft.setTextColor(C_GRAY,C_BG); tft.setTextSize(1);
    tft.setCursor(40,140); tft.print("Initializing...");
  }

  WiFi.persistent(false);
  WiFi.setAutoReconnect(true);
  WiFi.setSleep(false);
  WiFi.mode(WIFI_STA);
  wifiEventSetup();

  initTime();

  if(savedNetCnt>0){
    tft.setCursor(40,160); tft.setTextColor(C_YELLOW,C_BG); tft.print("WiFi background connect...");
    wifiState=WS_WAIT_RECONNECT;
    wifiRetryDelayMs=WIFI_RECONNECT_MS;
    wifiStateMs=millis()-WIFI_RECONNECT_MS;
  }else{
    tft.setCursor(40,160); tft.setTextColor(C_ORANGE,C_BG); tft.print("No WiFi saved.");
  }

  tft.setCursor(40,176); tft.setTextColor(C_CYAN,C_BG); tft.print(cropText(selectedLocationLabel(),24));

  tft.setCursor(40,250); tft.setTextColor(C_CYAN,C_BG); tft.print("Init RFID...");
  digitalWrite(TOUCH_CS,HIGH);
  rfid.PCD_Init();
  delay(50);
  rfid.PCD_SetAntennaGain(rfid.RxGain_max);

  byte v=rfid.PCD_ReadRegister(MFRC522::VersionReg);
  digitalWrite(RFID_SS,HIGH);
  if(v==0x00||v==0xFF){
    tft.setCursor(40,268); tft.setTextColor(C_RED,C_BG); tft.print("RFID NOT FOUND!");
    delay(2000);
  }else{
    tft.setCursor(40,268); tft.setTextColor(C_GREEN,C_BG); tft.print("RFID OK!");
  }

  lastReinit=millis();
  delay(600);

  drawIdle();
  scr=S_IDLE;
  lastHB=millis();
  buzzBeep(200);

  Serial.println("[BOOT] Ready!");
}

// ===================== LOOP =====================
void trigRedraw(){lastIdleDraw=0;}

void loop(){
  unsigned long now=millis();

  wifiLoop();
  netLoop();
  portalLoop();

  if(!bootSent && WiFi.status()==WL_CONNECTED && netOk){
    String nets="";
    for(int i=0;i<savedNetCnt;i++) nets+="\n  "+String(i+1)+") "+savedNets[i].ssid;
    tgSend(String(DEVICE_NAME)+" "+String(FW_VERSION)+" online\n"+timeFull()+
           "\nZone: "+selectedLocationLabel()+
           "\nEmployees: "+String(eCnt)+"\nNets:"+nets+
           "\nCloud:"+String(cloudModeName())+
           "\nTG:"+(telegramReady()?"READY":"OFF"));
    bootSent=true;
  }

  hRun();
  tgCheck();

  if(scanning && scr==S_WLIST){
    int sc=WiFi.scanComplete();
    if(sc>=0){
      captureUserScanResults(sc);
      scanning=false;
      userWifiScanRunning=false;
      WiFi.scanDelete();
      drawWList();
    }else if(now-scanMs>12000){
      scanning=false;
      userWifiScanRunning=false;
      clearUserScanCache();
      WiFi.scanDelete();
      drawWList();
    }
  }

  if(scr==S_WCONN){
    if(WiFi.status()==WL_CONNECTED){
      netOk=false;
      lastNetChk=0;
      wifiState=WS_IDLE;
      tft.fillScreen(C_BG);
      drawHdr("Connected!",C_DKGRN);
      tft.setTextColor(C_WHITE,C_BG); tft.setTextSize(1);
      tft.setCursor(8,60); tft.print("SSID: "); tft.print(WiFi.SSID());
      tft.setCursor(8,76); tft.print("IP: "); tft.print(WiFi.localIP().toString());
      tft.setTextColor(C_CYAN,C_BG); tft.setCursor(8,92); tft.print(cropText(selectedLocationLabel(),26));
      tft.setCursor(8,108); tft.setTextColor(C_CYAN,C_BG); tft.print("Syncing time...");
      if(syncTime(5000)){
        tft.setTextColor(C_GREEN,C_BG);
        tft.setCursor(8,124); tft.print(timeFull());
      }
      tft.setCursor(8,144); tft.setTextColor(C_GRAY,C_BG);
      tft.print("Saved: "); tft.print(savedNetCnt); tft.print(" networks");
      buzzOk();
      delay(1500);
      drawIdle();
      scr=S_IDLE;
    }else if(now-scrMs>12000){
      wifiState=WS_WAIT_RECONNECT;
      wifiRetryDelayMs=WIFI_RECONNECT_MS;
      wifiStateMs=millis();
      tft.fillScreen(C_BG);
      drawHdr("Timed out",C_ORANGE);
      tft.setTextColor(C_WHITE,C_BG); tft.setTextSize(1);
      tft.setCursor(8,80); tft.print("Could not connect.");
      tft.setCursor(8,96); tft.print("Background retry is active.");
      tft.setCursor(8,112); tft.setTextColor(C_GRAY,C_BG); tft.print("Check password if new network.");
      buzzErr();
      delay(1500);
      drawWifiMgr();
      scr=S_WIFIMGR;
    }
  }

  if(scr==S_WELCOME && now-scrMs>=3000){ drawIdle(); scr=S_IDLE; }
  if(scr==S_ERROR   && now-scrMs>=3500){ drawIdle(); scr=S_IDLE; }
  if(scr==S_IDLE    && now-lastIdleDraw>=10000) drawIdle();

  if(now-lastReinit>=20000 && scr==S_IDLE && rfidMode==MD_IDLE) rfidReinit();
  if(scr==S_IDLE) updateAnim();

  handleTouch();
  handleRFID();

  if(now-lastHB>15000){
    Serial.printf("[H] up=%lus wifi=%s(%s) net=%s ntp=%s emp=%d nets=%d cloud=%s tg=%s portal=%s zone=%s\n",
      now/1000,
      WiFi.status()==WL_CONNECTED?"OK":"NO",
      wifiStateName(),
      netOk?"OK":"NO",
      timeSynced?"OK":"NO",
      eCnt,
      savedNetCnt,
      cloudModeName(),
      telegramReady()?"READY":"OFF",
      portalActive?"ON":"OFF",
      selectedLocationLabel().c_str());
    lastHB=now;
  }

  delay(5);
}
