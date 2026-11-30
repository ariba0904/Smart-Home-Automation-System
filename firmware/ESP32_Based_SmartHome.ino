#include <Wire.h>
#include <SPI.h>
#include <MFRC522.h>
#include <ESP32Servo.h>
#include <U8g2lib.h>
#include <WiFi.h>
#include <WebServer.h>
#include <DHT.h>

// ======================= PINS =======================
#define RFID_SS_PIN    16
#define RFID_RST_PIN   17
#define RFID_SCK_PIN   18
#define RFID_MISO_PIN  19
#define RFID_MOSI_PIN  23
#define SERVO_PIN      25
#define BUZZER_PIN     26
#define GREEN_LED_PIN  33  
#define FLAME_PIN      27
#define LED_PIN        14
#define DHT_PIN        32
#define DHT_TYPE       DHT22
#define OLED_SDA_PIN   21
#define OLED_SCL_PIN   22

// ======================= SETTINGS =======================
const char* AUTHORIZED_UIDS[] = {
  "REPLACE_WITH_YOUR_CARD_UID", // Configure your authorized card UID
  "REPLACE_WITH_ANOTHER_CARD_UID" // Optional second authorized card
};
const int NUM_AUTHORIZED = sizeof(AUTHORIZED_UIDS) / sizeof(AUTHORIZED_UIDS[0]);

const int DOOR_CLOSED_ANGLE = 0;
const int DOOR_OPEN_ANGLE   = 90;
const unsigned long DOOR_OPEN_TIME_MS = 5000;
const unsigned long MESSAGE_TIME_MS   = 2500;
const unsigned long BEEP_ON_MS  = 200;
const unsigned long BEEP_OFF_MS = 200;
const unsigned long LED_BLINK_ON_MS  = 200;   // green / red LED blink speed for card result
const unsigned long LED_BLINK_OFF_MS = 200;

const bool FLAME_ACTIVE_LOW = true;         // set false if alarm triggers with no fire
const unsigned long FIRE_BLINK_MS = 300;
const unsigned long FIRE_CLEAR_MS = 2000;

const unsigned long DHT_INTERVAL_MS = 2500; // DHT22 needs at least 2 seconds between reads

// ======================= OBJECTS =======================
MFRC522 mfrc522(RFID_SS_PIN, RFID_RST_PIN);
Servo doorServo;
DHT dht(DHT_PIN, DHT_TYPE);

U8G2_SH1106_128X64_NONAME_F_HW_I2C u8g2(U8G2_R0, U8X8_PIN_NONE);
// U8G2_SSD1306_128X64_NONAME_F_HW_I2C u8g2(U8G2_R0, U8X8_PIN_NONE);   // use if SH1106 looks wrong

// ======================= STATE =======================
// Types must come BEFORE the first function (Arduino IDE auto-creates function prototypes)
enum ScreenMode { SCREEN_IDLE, SCREEN_GRANTED, SCREEN_DENIED, SCREEN_WEB };

// ======================= ACCESS LOG + NETWORK ADDRESSES =======================
struct AccessEvent {
  String uid;
  bool granted;
  unsigned long ms;
};
const int MAX_EVENTS = 8;
AccessEvent events[MAX_EVENTS];      // newest first
int eventCount = 0;
int grantedCount = 0;
int deniedCount = 0;

String staIP = "";                   // address on your local Wi-Fi ("" = not connected)
String apIP  = "";                   // address on the ESP32's own Wi-Fi (always 192.168.4.1)

void addEvent(const String& uid, bool granted) {
  for (int i = MAX_EVENTS - 1; i > 0; i--) events[i] = events[i - 1];
  events[0].uid = uid;
  events[0].granted = granted;
  events[0].ms = millis();
  if (eventCount < MAX_EVENTS) eventCount++;
  if (granted) grantedCount++; else deniedCount++;
}

ScreenMode screenMode = SCREEN_IDLE;
unsigned long screenUntil = 0;

bool doorOpen = false;
unsigned long doorCloseAt = 0;

bool fireActive = false;
bool fireBlink = false;
unsigned long lastFlameSeen = 0;
unsigned long lastFireToggle = 0;

float temperature = NAN;
float humidity = NAN;
bool dhtError = false;

int  beepsLeft = 0;
bool buzzerOn = false;
unsigned long buzzerTimer = 0;

// ======================= HELPERS =======================
bool reached(unsigned long t) { return (long)(millis() - t) >= 0; }

// ---------- Buzzer (non-blocking) ----------
void buzzerWrite(bool on) { digitalWrite(BUZZER_PIN, on ? HIGH : LOW); }

void startBeeps(int n) {
  if (fireActive) return;
  beepsLeft = n;
  buzzerOn = true;
  buzzerWrite(true);
  buzzerTimer = millis();
}

void updateBuzzer() {
  if (fireActive || beepsLeft <= 0) return;
  unsigned long now = millis();
  if (buzzerOn && now - buzzerTimer >= BEEP_ON_MS) {
    buzzerWrite(false);
    buzzerOn = false;
    buzzerTimer = now;
    beepsLeft--;
  } else if (!buzzerOn && now - buzzerTimer >= BEEP_OFF_MS) {
    buzzerWrite(true);
    buzzerOn = true;
    buzzerTimer = now;
  }
}

// ---------- Card-result LEDs (non-blocking) ----------
// Green LED blinks twice for a valid card, red LED blinks twice for a wrong card.
int  greenLeft = 0, redLeft = 0;
bool greenOn = false, redOn = false;
unsigned long greenT = 0, redT = 0;

void stepBlink(uint8_t pin, int &left, bool &on, unsigned long &t) {
  if (left <= 0) return;
  unsigned long now = millis();
  if (on && now - t >= LED_BLINK_ON_MS) {
    digitalWrite(pin, LOW);
    on = false;
    t = now;
    left--;
  } else if (!on && now - t >= LED_BLINK_OFF_MS) {
    digitalWrite(pin, HIGH);
    on = true;
    t = now;
  }
}

void startGreenBlink(int n) {
  greenLeft = n;
  greenOn = true;
  greenT = millis();
  digitalWrite(GREEN_LED_PIN, HIGH);
}

void startRedBlink(int n) {
  if (fireActive) return;      // fire alarm owns the red LED
  redLeft = n;
  redOn = true;
  redT = millis();
  digitalWrite(LED_PIN, HIGH);
}

void updateLedBlinks() {
  stepBlink(GREEN_LED_PIN, greenLeft, greenOn, greenT);
  if (fireActive) return;      // fire alarm owns the red LED
  stepBlink(LED_PIN, redLeft, redOn, redT);
}

// ---------- Door ----------
void openDoor() {
  doorServo.write(DOOR_OPEN_ANGLE);
  doorOpen = true;
  doorCloseAt = millis() + DOOR_OPEN_TIME_MS;
}

void updateDoor() {
  if (doorOpen && reached(doorCloseAt)) {
    doorServo.write(DOOR_CLOSED_ANGLE);
    doorOpen = false;
  }
}

// ---------- Fire ----------
bool flameDetected() {
  return digitalRead(FLAME_PIN) == (FLAME_ACTIVE_LOW ? LOW : HIGH);
}

void setFireOutputs(bool on) {
  digitalWrite(LED_PIN, on ? HIGH : LOW);
  buzzerWrite(on);
}

void updateFire() {
  unsigned long now = millis();

  if (flameDetected()) {
    lastFlameSeen = now;
    if (!fireActive) {
      fireActive = true;
      redLeft = 0;                 // cancel card-result red blink
      beepsLeft = 0;
      fireBlink = true;
      lastFireToggle = now;
      setFireOutputs(true);
      Serial.println("!!! FIRE DETECTED !!!");
    }
  } else if (fireActive && now - lastFlameSeen >= FIRE_CLEAR_MS) {
    fireActive = false;
    setFireOutputs(false);
    Serial.println("Fire cleared - back to normal");
  }

  if (fireActive && now - lastFireToggle >= FIRE_BLINK_MS) {
    lastFireToggle = now;
    fireBlink = !fireBlink;
    setFireOutputs(fireBlink);
  }
}

// ---------- DHT22 ----------
void updateDHT() {
  static unsigned long lastRead = 0;
  if (millis() - lastRead < DHT_INTERVAL_MS) return;
  lastRead = millis();

  float h = dht.readHumidity();
  float t = dht.readTemperature();   // Celsius

  if (isnan(h) || isnan(t)) {
    dhtError = true;
    Serial.println("DHT22 read failed - check the data wire on D32 and 3.3V");
    return;
  }
  dhtError = false;
  temperature = t;
  humidity = h;
  Serial.print("Temp: ");
  Serial.print(temperature, 1);
  Serial.print(" C   Humidity: ");
  Serial.print(humidity, 1);
  Serial.println(" %");
}

// ---------- OLED ----------
void drawCentered(const char* text, int y) {
  int w = u8g2.getStrWidth(text);
  u8g2.drawStr((128 - w) / 2, y, text);
}

void showBoot(const char* line1, const char* line2) {
  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_helvB10_tr);
  drawCentered(line1, 28);
  u8g2.setFont(u8g2_font_6x10_tr);
  drawCentered(line2, 48);
  u8g2.sendBuffer();
}

void showMessage(ScreenMode mode) {
  screenMode = mode;
  screenUntil = millis() + MESSAGE_TIME_MS;
}

void updateScreenMode() {
  if (screenMode != SCREEN_IDLE && reached(screenUntil)) screenMode = SCREEN_IDLE;
}

void drawScreen() {
  static unsigned long lastDraw = 0;
  if (millis() - lastDraw < 200) return;
  lastDraw = millis();

  char line[24];
  u8g2.clearBuffer();

  if (fireActive) {                       // fire screen always wins
    if (fireBlink) u8g2.drawFrame(0, 0, 128, 64);
    u8g2.setFont(u8g2_font_helvB14_tr);
    drawCentered("!! FIRE !!", 24);
    u8g2.setFont(u8g2_font_helvB10_tr);
    drawCentered("Fire Detected", 42);
    u8g2.setFont(u8g2_font_6x10_tr);
    if (!isnan(temperature)) snprintf(line, sizeof(line), "Room temp: %.1f C", temperature);
    else snprintf(line, sizeof(line), "Alarm ON - Evacuate");
    drawCentered(line, 58);
    u8g2.sendBuffer();
    return;
  }

  switch (screenMode) {
    case SCREEN_GRANTED:
      u8g2.setFont(u8g2_font_helvB14_tr);
      drawCentered("Give Access", 30);
      u8g2.setFont(u8g2_font_helvB10_tr);
      drawCentered("Welcome Home", 54);
      break;

    case SCREEN_DENIED:
      u8g2.setFont(u8g2_font_helvB14_tr);
      drawCentered("WRONG CARD", 30);
      u8g2.setFont(u8g2_font_helvB10_tr);
      drawCentered("Access Denied", 54);
      break;

    case SCREEN_WEB:
      u8g2.setFont(u8g2_font_helvB14_tr);
      drawCentered("Web Access", 30);
      u8g2.setFont(u8g2_font_helvB10_tr);
      drawCentered("Door Opening", 54);
      break;

    default:  // SCREEN_IDLE
      u8g2.setFont(u8g2_font_helvB10_tr);
      drawCentered("SMART HOME", 12);

      u8g2.setFont(u8g2_font_7x13_tr);
      if (dhtError && isnan(temperature)) {
        drawCentered("Sensor error", 27);
        drawCentered("Check DHT22", 41);
      } else {
        if (isnan(temperature)) snprintf(line, sizeof(line), "Temp: --.- C");
        else snprintf(line, sizeof(line), "Temp: %.1f C", temperature);
        drawCentered(line, 27);
        if (isnan(humidity)) snprintf(line, sizeof(line), "Humi: --.- %%");
        else snprintf(line, sizeof(line), "Humi: %.1f %%", humidity);
        drawCentered(line, 41);
      }

      u8g2.setFont(u8g2_font_6x10_tr);
      snprintf(line, sizeof(line), "Door:%s Fire:OK", doorOpen ? "OPEN" : "CLOSED");
      drawCentered(line, 53);
      // bottom line alternates between the card prompt and the web address
      if ((millis() / 3000) % 2 == 0) drawCentered("Scan your card", 63);
      else drawCentered((staIP.length() ? staIP : apIP).c_str(), 63);
      break;
  }
  u8g2.sendBuffer();
}

// ---------- RFID ----------
String uidToString() {
  String s = "";
  for (byte i = 0; i < mfrc522.uid.size; i++) {
    if (mfrc522.uid.uidByte[i] < 0x10) s += "0";
    s += String(mfrc522.uid.uidByte[i], HEX);
    if (i < mfrc522.uid.size - 1) s += " ";
  }
  s.toUpperCase();
  return s;
}

bool isAuthorized(const String& uid) {
  for (int i = 0; i < NUM_AUTHORIZED; i++) {
    if (uid.equalsIgnoreCase(AUTHORIZED_UIDS[i])) return true;
  }
  return false;
}

void handleRFID() {
  if (!mfrc522.PICC_IsNewCardPresent()) return;
  if (!mfrc522.PICC_ReadCardSerial()) return;

  String uid = uidToString();
  Serial.print("Card UID: ");
  Serial.println(uid);

  if (isAuthorized(uid)) {
    Serial.println(">> ACCESS GRANTED");
    addEvent(uid, true);
    showMessage(SCREEN_GRANTED);
    startBeeps(1);
    startGreenBlink(2);
    openDoor();
  } else {
    Serial.println(">> ACCESS DENIED");
    addEvent(uid, false);
    showMessage(SCREEN_DENIED);
    startBeeps(2);
    startRedBlink(2);
  }

  mfrc522.PICC_HaltA();
  mfrc522.PCD_StopCrypto1();
}

// ======================= WEB DASHBOARD (own Wi-Fi + local Wi-Fi) =======================
// The ESP32 ALWAYS creates its own Wi-Fi network (AP_SSID / AP_PASS) so the dashboard works
// anywhere. If you also enter your router's name and password, it joins that network too,
// and the dashboard opens on the local IP shown on the OLED.
const char* WIFI_SSID = "";       // Optional: enter your router Wi-Fi name
const char* WIFI_PASS = "";   // Optional: enter your router Wi-Fi password
const char* AP_SSID   = "SmartHome-ESP32";      // the ESP32's own Wi-Fi name
const char* AP_PASS   = "ChangeMe123";             // Change this to a private password (at least 8 characters)
const char* WEB_PIN   = "ChangeThisPIN";           // Set a private PIN for the web "Open door" button

WebServer server(80);
bool localWanted = false;

const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<meta name="theme-color" content="#f8bbd0">
<title>Smart Home</title>
<style>
:root{--bg:#f8bbd0;--panel:#ffffff;--ink:#2a1020;--muted:#7a5568;--onbg:#4a1530;--line:#f4dbe5;--accent:#c2185b;--tint:#fde7ef;--good:#1f7a4d;--warn:#a65b00;--bad:#c62828;color-scheme:light}
*{box-sizing:border-box}
body{margin:0;background:var(--bg);color:var(--ink);font:16px/1.5 system-ui,-apple-system,"Segoe UI",Roboto,sans-serif}
main{max-width:640px;margin:0 auto;padding:22px 16px 40px}
header{display:flex;justify-content:space-between;align-items:flex-start;gap:12px;margin-bottom:18px}
h1{font-size:1.35rem;margin:0;color:var(--onbg)}
.sub{font-size:.9rem;color:#6a2a47}
.live{display:flex;align-items:center;gap:6px;font-size:.85rem;color:var(--onbg);white-space:nowrap;padding-top:4px}
.dot{width:9px;height:9px;border-radius:50%;background:var(--good)}
body.off .dot{background:var(--bad)}
svg.i{width:22px;height:22px;fill:none;stroke:currentColor;stroke-width:2;stroke-linecap:round;stroke-linejoin:round;flex:none}
.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(150px,1fr));gap:12px;margin-bottom:12px}
.tile,.card{background:var(--panel);border-radius:16px;padding:16px}
.card{margin-bottom:12px}
.ic{display:inline-flex;align-items:center;justify-content:center;width:40px;height:40px;border-radius:50%;background:var(--tint);color:var(--accent);margin-bottom:8px}
.lab{font-size:.85rem;color:var(--muted)}
.val{font-size:1.7rem;font-weight:650;line-height:1.2}
.val small{font-size:1rem;font-weight:500;color:var(--muted);margin-left:3px}
.tile.alert .ic{background:#fdecea;color:var(--bad)}
.tile.alert .val{color:var(--bad)}
.good{color:var(--good)} .bad{color:var(--bad)} .warn{color:var(--warn)}
.card h2{display:flex;align-items:center;gap:8px;font-size:1rem;margin:0 0 6px}
.counts{margin-left:auto;display:flex;gap:12px;font-size:.9rem;font-weight:500}
.counts span{display:inline-flex;align-items:center;gap:4px}
.counts svg.i{width:16px;height:16px}
ul{list-style:none;margin:0;padding:0}
li{display:flex;align-items:center;gap:10px;padding:10px 0;border-top:1px solid var(--line);font-size:.95rem}
li:first-child{border-top:0}
li svg.i{width:18px;height:18px}
li .u{font-variant-numeric:tabular-nums}
li .t{margin-left:auto;color:var(--muted);font-size:.85rem}
li.empty{color:var(--muted)}
.row{display:flex;align-items:center;justify-content:space-between;gap:12px}
.rowl{display:flex;align-items:center;gap:12px}
.rowl .ic{margin:0}
.rowl .val{font-size:1.05rem}
button{font:inherit;font-weight:600;border:0;border-radius:12px;padding:11px 18px;background:var(--accent);color:#fff;cursor:pointer}
button:focus-visible{outline:3px solid var(--ink);outline-offset:2px}
#banner{display:none;align-items:center;gap:10px;background:#b71c1c;color:#fff;font-weight:600;padding:14px 16px;border-radius:16px;margin-bottom:12px;animation:pulse 1s ease-in-out infinite}
@keyframes pulse{50%{opacity:.65}}
@media (prefers-reduced-motion:reduce){#banner{animation:none}}
footer{margin-top:6px;font-size:.8rem;color:var(--onbg);display:grid;gap:4px}
footer div{display:flex;align-items:center;gap:6px}
footer svg.i{width:14px;height:14px}
#toast{position:fixed;left:50%;bottom:24px;transform:translateX(-50%);background:#2a1020;color:#fff;padding:10px 16px;border-radius:10px;opacity:0;transition:opacity .25s;pointer-events:none}
</style>
</head>
<body>
<svg width="0" height="0" style="position:absolute" aria-hidden="true"><defs><symbol id="i-door" viewBox="0 0 24 24"><path d="M18 20V6a2 2 0 0 0-2-2H8a2 2 0 0 0-2 2v14"/><path d="M2 20h20"/><path d="M14 12v.01"/></symbol><symbol id="i-flame" viewBox="0 0 24 24"><path d="M8.5 14.5A2.5 2.5 0 0 0 11 12c0-1.38-.5-2-1-3-1.072-2.143-.224-4.054 2-6 .5 2.5 2 4.9 4 6.5 2 1.6 3 3.5 3 5.5a7 7 0 1 1-14 0c0-1.153.433-2.294 1-3a2.5 2.5 0 0 0 2.5 2.5z"/></symbol><symbol id="i-thermo" viewBox="0 0 24 24"><path d="M14 4v10.54a4 4 0 1 1-4 0V4a2 2 0 0 1 4 0Z"/></symbol><symbol id="i-drop" viewBox="0 0 24 24"><path d="M12 22a7 7 0 0 0 7-7c0-2-1-3.9-3-5.5s-3.5-4-4-6.5c-.5 2.5-2 4.9-4 6.5C6 11.1 5 13 5 15a7 7 0 0 0 7 7z"/></symbol><symbol id="i-card" viewBox="0 0 24 24"><rect x="2" y="5" width="20" height="14" rx="2"/><path d="M2 10h20"/></symbol><symbol id="i-check" viewBox="0 0 24 24"><path d="M20 6 9 17l-5-5"/></symbol><symbol id="i-x" viewBox="0 0 24 24"><path d="M18 6 6 18"/><path d="m6 6 12 12"/></symbol><symbol id="i-wifi" viewBox="0 0 24 24"><path d="M5 12.55a11 11 0 0 1 14.08 0"/><path d="M1.42 9a16 16 0 0 1 21.16 0"/><path d="M8.53 16.11a6 6 0 0 1 6.95 0"/><path d="M12 20h.01"/></symbol><symbol id="i-unlock" viewBox="0 0 24 24"><rect width="18" height="11" x="3" y="11" rx="2"/><path d="M7 11V7a5 5 0 0 1 9.9-1"/></symbol></defs></svg>
<main>
  <header>
    <div><h1>Smart Home</h1><div class="sub">Week 4: full IoT smart home</div></div>
    <div class="live"><span class="dot"></span><span id="state">Connecting</span></div>
  </header>
  <div id="banner"><svg class="i"><use href="#i-flame"/></svg><span>Fire detected! The alarm is sounding.</span></div>
  <section class="grid"><div class="tile"><span class="ic"><svg class="i"><use href="#i-thermo"/></svg></span><div class="lab">Temperature</div><div class="val"><span id="temp">--</span><small>&deg;C</small></div></div><div class="tile"><span class="ic"><svg class="i"><use href="#i-drop"/></svg></span><div class="lab">Humidity</div><div class="val"><span id="hum">--</span><small>%</small></div></div><div class="tile"><span class="ic"><svg class="i"><use href="#i-door"/></svg></span><div class="lab">Front door</div><div class="val" id="door">--</div></div><div class="tile" id="fireTile"><span class="ic"><svg class="i"><use href="#i-flame"/></svg></span><div class="lab">Fire sensor</div><div class="val" id="fire">--</div></div></section>
  <section class="card">
    <h2><svg class="i"><use href="#i-card"/></svg>Card activity
      <span class="counts"><span class="good"><svg class="i"><use href="#i-check"/></svg><b id="granted">0</b></span><span class="bad"><svg class="i"><use href="#i-x"/></svg><b id="denied">0</b></span></span>
    </h2>
    <ul id="log"></ul>
  </section>
  <section class="card row"><div class="rowl"><span class="ic"><svg class="i"><use href="#i-unlock"/></svg></span><div><div class="lab">Remote control</div><div class="val">Open the front door</div></div></div><button id="openBtn" type="button">Open door</button></section>
  <footer>
    <div><svg class="i"><use href="#i-wifi"/></svg><span id="apinfo"></span></div>
    <div><svg class="i"><use href="#i-wifi"/></svg><span id="stainfo"></span></div>
    <div id="upinfo"></div>
  </footer>
</main>
<div id="toast"></div>
<script>
const $=id=>document.getElementById(id);
const set=(id,t)=>{const e=$(id);if(e)e.textContent=t;};
const cls=(id,c)=>{const e=$(id);if(e)e.className=c;};
const ago=s=>s<60?s+' s ago':s<3600?Math.floor(s/60)+' min ago':Math.floor(s/3600)+' h ago';
const up=s=>Math.floor(s/3600)+' h '+Math.floor(s%3600/60)+' min';
const svg=n=>'<svg class="i"><use href="#i-'+n+'"/></svg>';

async function refresh(){
  try{
    const r=await fetch('/data',{cache:'no-store'});
    const d=await r.json();
    set('temp',d.temp==null?'--':d.temp.toFixed(1));
    set('hum',d.hum==null?'--':d.hum.toFixed(1));
    set('door',d.door==='OPEN'?'Open':'Closed');
    cls('door','val'+(d.door==='OPEN'?' warn':''));
    if(d.fire!==undefined){
      set('fire',d.fire?'Fire!':'Clear');
      cls('fire','val'+(d.fire?'':' good'));
      $('fireTile').classList.toggle('alert',d.fire);
      $('banner').style.display=d.fire?'flex':'none';
    }
    set('granted',d.granted);
    set('denied',d.denied);
    if($('last')){
      set('last',d.events.length?(d.events[0].ok?'Allowed':'Denied'):'None');
      cls('last','val'+(d.events.length?(d.events[0].ok?' good':' bad'):''));
    }
    const ul=$('log');
    ul.textContent='';
    if(!d.events.length){
      const li=document.createElement('li');
      li.className='empty';
      li.textContent='No card scans yet. Tap a card on the reader.';
      ul.appendChild(li);
    }
    d.events.forEach(e=>{
      const li=document.createElement('li');
      li.innerHTML='<span class="'+(e.ok?'good':'bad')+'">'+svg(e.ok?'check':'x')+'</span>';
      const u=document.createElement('span'); u.className='u'; u.textContent=e.uid;
      const t=document.createElement('span'); t.className='t'; t.textContent=ago(e.ago);
      li.append(u,t);
      ul.appendChild(li);
    });
    set('apinfo','Own Wi-Fi: '+d.ssid+'  http://'+d.ap+'  ('+d.clients+' connected)');
    set('stainfo',d.sta?'Local Wi-Fi: http://'+d.sta+'  ('+d.rssi+' dBm)':'Local Wi-Fi: not connected');
    set('upinfo','Running for '+up(d.uptime));
    document.body.classList.remove('off');
    set('state','Live');
  }catch(err){
    document.body.classList.add('off');
    set('state','Connection lost');
  }
}

function toast(m){
  const t=$('toast');
  t.textContent=m;
  t.style.opacity=1;
  setTimeout(()=>{t.style.opacity=0;},2500);
}

async function openDoor(){
  const pin=prompt('Enter the door PIN');
  if(pin===null||pin==='')return;
  try{
    const r=await fetch('/open?pin='+encodeURIComponent(pin),{cache:'no-store'});
    const d=await r.json();
    toast(d.msg);
    refresh();
  }catch(err){
    toast('Could not reach the controller');
  }
}

if($('openBtn'))$('openBtn').addEventListener('click',openDoor);
setInterval(refresh,1500);
refresh();
</script>
</body>
</html>
)rawliteral";

String jsonNum(float v) { return isnan(v) ? String("null") : String(v, 1); }

void handleRoot() {
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "text/html", INDEX_HTML);
}

void handleData() {
  String j;
  j.reserve(900);
  j += "{\"door\":\"";   j += (doorOpen ? "OPEN" : "CLOSED"); j += "\"";
  j += ",\"fire\":";   j += (fireActive ? "true" : "false");
  j += ",\"temp\":";   j += jsonNum(temperature);
  j += ",\"hum\":";    j += jsonNum(humidity);
  j += ",\"granted\":"; j += grantedCount;
  j += ",\"denied\":";  j += deniedCount;
  j += ",\"uptime\":";  j += (unsigned long)(millis() / 1000);
  j += ",\"ssid\":\"";  j += AP_SSID; j += "\"";
  j += ",\"ap\":\"";    j += apIP;    j += "\"";
  j += ",\"clients\":"; j += (int)WiFi.softAPgetStationNum();
  j += ",\"sta\":\"";   j += staIP;   j += "\"";
  j += ",\"rssi\":";    j += (staIP.length() ? (int)WiFi.RSSI() : 0);
  j += ",\"events\":[";
  for (int i = 0; i < eventCount; i++) {
    if (i > 0) j += ",";
    j += "{\"uid\":\"";  j += events[i].uid;
    j += "\",\"ok\":";   j += (events[i].granted ? "true" : "false");
    j += ",\"ago\":";    j += (unsigned long)((millis() - events[i].ms) / 1000);
    j += "}";
  }
  j += "]}";

  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", j);
}

// ---------- Remote "Open door" button (PIN protected) ----------
int failedPins = 0;
unsigned long pinLockUntil = 0;

void handleOpenDoor() {
  server.sendHeader("Cache-Control", "no-store");

  if (failedPins >= 3 && !reached(pinLockUntil)) {
    server.send(429, "application/json", "{\"ok\":false,\"msg\":\"Too many wrong PINs. Wait 30 seconds.\"}");
    return;
  }
  if (server.arg("pin") != WEB_PIN) {
    failedPins++;
    if (failedPins >= 3) pinLockUntil = millis() + 30000;
    server.send(403, "application/json", "{\"ok\":false,\"msg\":\"Wrong PIN\"}");
    return;
  }

  failedPins = 0;
  Serial.println(">> DOOR OPENED FROM WEB");
  addEvent("WEB REMOTE", true);
  showMessage(SCREEN_WEB);
  startBeeps(1);
  startGreenBlink(2);
  openDoor();
  server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Door is opening\"}");
}

void handleNotFound() {
  server.send(404, "text/plain", "Not found");
}

void startNetwork() {
  WiFi.persistent(false);
  WiFi.mode(WIFI_AP_STA);              // own Wi-Fi + local Wi-Fi at the same time
  WiFi.setAutoReconnect(true);

  // 1) The ESP32's own Wi-Fi (always on)
  WiFi.softAP(AP_SSID, AP_PASS);
  apIP = WiFi.softAPIP().toString();

  // 2) Your local Wi-Fi (only if you entered its name above)
  localWanted = (strcmp(WIFI_SSID, "YOUR_WIFI_NAME") != 0);
  if (localWanted) {
    showBoot("Local Wi-Fi", WIFI_SSID);
    Serial.print("Connecting to local Wi-Fi: ");
    Serial.println(WIFI_SSID);
    WiFi.begin(WIFI_SSID, WIFI_PASS);
    unsigned long start = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start < 12000) {
      delay(300);
      Serial.print(".");
    }
    Serial.println();
    if (WiFi.status() == WL_CONNECTED) {
      staIP = WiFi.localIP().toString();
      WiFi.setSleep(false);
    }
  }

  server.on("/", HTTP_GET, handleRoot);
  server.on("/data", HTTP_GET, handleData);
  server.on("/open", HTTP_GET, handleOpenDoor);
  server.onNotFound(handleNotFound);
  server.begin();

  Serial.println();
  Serial.println("========= Web dashboard =========");
  Serial.print("Own Wi-Fi   : ");
  Serial.print(AP_SSID);
  Serial.print("  (password ");
  Serial.print(AP_PASS);
  Serial.print(")  ->  http://");
  Serial.println(apIP);
  if (staIP.length()) {
    Serial.print("Local Wi-Fi : http://");
    Serial.println(staIP);
  } else {
    Serial.println("Local Wi-Fi : not connected");
  }
  Serial.println("=================================");

  // Show the addresses on the OLED
  if (staIP.length()) showBoot("Local WiFi IP", staIP.c_str());
  else showBoot("No local WiFi", "Using own WiFi");
  delay(2000);
  showBoot("Own WiFi ON", AP_SSID);
  delay(1500);
  showBoot("Open in browser", apIP.c_str());
  delay(1500);
}

void networkLoop() {
  server.handleClient();

  static unsigned long lastCheck = 0;
  if (!localWanted || millis() - lastCheck < 5000) return;
  lastCheck = millis();
  staIP = (WiFi.status() == WL_CONNECTED) ? WiFi.localIP().toString() : String("");
}

// ======================= SETUP =======================
void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println();
  Serial.println("=== Smart Home - Week 4 (Full IoT system) ===");

  pinMode(BUZZER_PIN, OUTPUT);
  pinMode(LED_PIN, OUTPUT);
  pinMode(FLAME_PIN, INPUT);
  buzzerWrite(false);
  pinMode(GREEN_LED_PIN, OUTPUT);
  digitalWrite(GREEN_LED_PIN, LOW);
  digitalWrite(LED_PIN, LOW);

  Wire.begin(OLED_SDA_PIN, OLED_SCL_PIN);
  u8g2.begin();
  u8g2.setBusClock(400000);
  showBoot("SMART HOME", "Starting...");

  dht.begin();

  ESP32PWM::allocateTimer(0);
  doorServo.setPeriodHertz(50);
  doorServo.attach(SERVO_PIN, 500, 2400);
  doorServo.write(DOOR_CLOSED_ANGLE);

  SPI.begin(RFID_SCK_PIN, RFID_MISO_PIN, RFID_MOSI_PIN, RFID_SS_PIN);
  mfrc522.PCD_Init();
  delay(50);

  byte v = mfrc522.PCD_ReadRegister(MFRC522::VersionReg);
  Serial.print("RC522 version register: 0x");
  Serial.println(v, HEX);
  if (v == 0x00 || v == 0xFF) {
    Serial.println("ERROR: RC522 not responding - check the 7 wires and 3.3V power!");
    showBoot("RFID ERROR", "Check wiring");
    delay(3000);
  } else {
    showBoot("System Ready", "RFID + Fire + DHT22");
    delay(1200);
  }

  startNetwork();
}

// ======================= LOOP =======================
void loop() {
  networkLoop();
  updateFire();
  handleRFID();
  updateDHT();
  updateDoor();
  updateBuzzer();
  updateLedBlinks();
  updateScreenMode();
  drawScreen();
}
