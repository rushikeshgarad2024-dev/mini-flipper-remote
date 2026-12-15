// ============================================================
//  MINI FLIPPER  -  ESP32
//  Universal IR remote with 2 profiles: TV and Projector.
//  12 buttons each, learn from ANY remote, saved in flash.
//  433MHz record / replay | Wi-Fi scan | Motion sensor
//  Phone UI: connect to Wi-Fi "MiniFlipper" -> open 192.168.4.1
// ============================================================
#include <WiFi.h>
#include <WebServer.h>
#include <IRremote.hpp>
#include <Preferences.h>
#include <LittleFS.h>
#include "ircodes.h"

#define IR_SEND_PIN 4    // IR LED (with 220 ohm resistor)
#define IR_RECV_PIN 15   // IR receiver OUT
#define RF_RX_PIN   27   // 433MHz receiver data
#define RF_TX_PIN   26   // 433MHz transmitter data
#define SENSOR_PIN  13   // IR proximity sensor OUT

#define NSLOTS    12
#define NPROFILES 3     // 0 = TV, 1 = Projector, 2 = Set Top Box

const char *profileNames[NPROFILES] = { "TV", "Projector", "Set Top Box" };
const char *defaultNames[NSLOTS] = {
  "Power", "Vol+", "Vol-", "Mute", "Ch+/Source", "Ch-",
  "Up", "Down", "Left", "Right", "OK", "Back"
};

struct Slot {
  String   name;
  uint8_t  proto;
  uint16_t addr;
  uint16_t cmd;
  bool     valid;
};

Slot slots[NPROFILES][NSLOTS];
WebServer server(80);
Preferences prefs;

// try-all-brands state
int           tryIdx[NPROFILES]   = {};
bool          autoRun[NPROFILES]  = {};
int           autoIdx[NPROFILES]  = {};
unsigned long autoLast[NPROFILES] = {};
int           autoMode[NPROFILES] = {};   // 0 = Power, 1 = Ch+

struct SentCode { String brand; uint8_t proto; uint16_t addr; uint16_t cmd; int mode; };
SentCode sent[NPROFILES][6];
int      sentCount[NPROFILES] = {};

// [profile][mode] -> code library
const LibCode *const libs[NPROFILES][2] = {
  { libTV, libTVCh },
  { libPROJECTOR, libPROJECTORCh },
  { libSTB, libSTBCh },
};
const unsigned int libCounts[NPROFILES][2] = {
  { libTVCount, libTVChCount },
  { libPROJECTORCount, libPROJECTORChCount },
  { libSTBCount, libSTBChCount },
};

String keyFor(int p, int i, const char *prefix) {
  return String(prefix) + String(p) + "_" + String(i);
}

// ---------------- slots (saved in flash) ----------------
void loadSlots() {
  prefs.begin("flipper", false);
  for (int p = 0; p < NPROFILES; p++) {
    for (int i = 0; i < NSLOTS; i++) {
      slots[p][i].name  = prefs.getString(keyFor(p, i, "n").c_str(), defaultNames[i]);
      slots[p][i].proto = prefs.getUChar (keyFor(p, i, "p").c_str(), 0);
      slots[p][i].addr  = prefs.getUShort(keyFor(p, i, "a").c_str(), 0);
      slots[p][i].cmd   = prefs.getUShort(keyFor(p, i, "c").c_str(), 0);
      slots[p][i].valid = prefs.getBool  (keyFor(p, i, "v").c_str(), false);
    }
  }
  prefs.end();
}

void saveSlot(int p, int i) {
  prefs.begin("flipper", false);
  prefs.putString(keyFor(p, i, "n").c_str(), slots[p][i].name);
  prefs.putUChar (keyFor(p, i, "p").c_str(), slots[p][i].proto);
  prefs.putUShort(keyFor(p, i, "a").c_str(), slots[p][i].addr);
  prefs.putUShort(keyFor(p, i, "c").c_str(), slots[p][i].cmd);
  prefs.putBool  (keyFor(p, i, "v").c_str(), slots[p][i].valid);
  prefs.end();
}

String slotInfo(int p, int i) {
  if (!slots[p][i].valid) return "empty";
  return "proto " + String((unsigned int)slots[p][i].proto) +
         " / addr 0x" + String((unsigned int)slots[p][i].addr, HEX) +
         " / cmd 0x" + String((unsigned int)slots[p][i].cmd, HEX);
}

void sendIR(uint8_t proto, uint16_t a, uint16_t c) {
  switch (proto) {
    case NEC:       IrSender.sendNEC(a, c, 1);       break;
    case SAMSUNG:   IrSender.sendSamsung(a, c, 1);   break;
    case SONY:      IrSender.sendSony(a, c, 1);      break;
    case PANASONIC: IrSender.sendPanasonic(a, c, 1); break;
    case RC5:       IrSender.sendRC5(a, c, 1);       break;
    case RC6:       IrSender.sendRC6(a, c, 1);       break;
    case LG:        IrSender.sendLG(a, c, 1);        break;
    default:        Serial.println("protocol not supported for replay");
  }
}

// ---------------- 433 MHz ----------------
volatile uint32_t rfBuf[256];
volatile uint16_t rfLen  = 0;
volatile uint32_t rfPrev = 0;
volatile bool     rfArmed = false;

void IRAM_ATTR rfISR() {
  uint32_t now = micros();
  uint32_t d   = now - rfPrev;
  rfPrev = now;
  if (rfArmed && rfLen < 256 && d > 80 && d < 25000) rfBuf[rfLen++] = d;
}

// ---------------- page ----------------
void handleRoot() {
  String p =
    "<!doctype html><html><head><meta charset='utf-8'>"
    "<meta name='viewport' content='width=device-width,initial-scale=1'>"
    "<title>Mini Flipper</title></head>"
    "<body style='background:#111;color:#eee;font-family:sans-serif;margin:16px'>"
    "<h1>Mini Flipper</h1>";
  for (int pr = 0; pr < NPROFILES; pr++) {
    p += "<h3>" + String(profileNames[pr]) + "</h3>";
    p += "<a style='color:#f8c' href='/tryall?p=" + String(pr) + "'>[ Try ALL brands Power ]</a> ";
    p += "<a style='color:#f8c' href='/tryauto?p=" + String(pr) + "&m=0'>[ AUTO Power ]</a> ";
    p += "<a style='color:#f8c' href='/tryauto?p=" + String(pr) + "&m=1'>[ AUTO Ch+ ]</a> ";
    p += "<a style='color:#888' href='/trystop?p=" + String(pr) + "'>[ stop ]</a> ";
    p += "<a style='color:#888' href='/tryreset?p=" + String(pr) + "'>[ reset ]</a><br>";
    int shown = sentCount[pr] < 6 ? sentCount[pr] : 6;
    for (int k = 0; k < shown; k++) {
      int idx = (sentCount[pr] - 1 - k) % 6;
      if (idx < 0) idx += 6;
      p += "<div style='color:#9f9;font-size:13px'>#" + String(sentCount[pr] - k) + " " + sent[pr][idx].brand +
           " <a style='color:#6f6' href='/savs?p=" + String(pr) + "&k=" + String(k) + "'>[save as " +
           (sent[pr][idx].mode ? "Ch+ ]" : "Power ]") + "</a></div>";
    }
    for (int i = 0; i < NSLOTS; i++) {
      p += "<div style='margin:6px 0'><b>" + slots[pr][i].name + "</b> ";
      p += slots[pr][i].valid ? "<span style='color:#6f6'>&#10003;</span> " : "<span style='color:#555'>-</span> ";
      p += "<a style='color:#8cf' href='/send?p=" + String(pr) + "&i=" + String(i) + "'>[SEND]</a> ";
      p += "<a style='color:#fc8' href='/learn?p=" + String(pr) + "&i=" + String(i) + "'>[LEARN]</a></div>";
    }
  }
  p +=
    "<h3>Tools</h3>"
    "<a style='color:#9f9' href='/app'>[ Open the Remote App ]</a><br><br>"
    "<a style='color:#8cf' href='/irpower'>[ Try TV Power - all brands ]</a><br><br>"
    "<a style='color:#9f9' href='/selftest'>[ Self-test IR receiver ]</a><br><br>"
    "<a style='color:#8cf' href='/rfrec'>[ 433MHz Record 5s ]</a> "
    "<a style='color:#8cf' href='/rfsend'>[ Replay ]</a><br><br>"
    "<a style='color:#8cf' href='/scan'>[ Wi-Fi Scan ]</a> "
    "<a style='color:#8cf' href='/alarm'>[ Motion ]</a>"
    "</body></html>";
  server.send(200, "text/html", p);
}

// ---------------- IR handlers ----------------
void handleLearn() {
  int p = server.arg("p").toInt();
  int i = server.arg("i").toInt();
  if (p < 0 || p >= NPROFILES || i < 0 || i >= NSLOTS) { server.send(400, "text/plain", "bad slot"); return; }
  unsigned long t = millis();
  bool got = false;
  while (millis() - t < 6000) {
    if (IrReceiver.decode()) {
      if (!(IrReceiver.decodedIRData.flags & IRDATA_FLAGS_IS_REPEAT)) {
        slots[p][i].proto = IrReceiver.decodedIRData.protocol;
        slots[p][i].addr  = IrReceiver.decodedIRData.address;
        slots[p][i].cmd   = IrReceiver.decodedIRData.command;
        slots[p][i].valid = true;
        saveSlot(p, i);
        IrReceiver.resume();
        got = true;
        break;
      }
      IrReceiver.resume();
    }
    delay(5);
  }
  server.send(200, "text/plain",
    got ? ("saved " + String(profileNames[p]) + " " + slots[p][i].name + ": " + slotInfo(p, i))
        : "no signal - try again closer to the black receiver");
}

void handleSend() {
  int p = server.arg("p").toInt();
  int i = server.arg("i").toInt();
  if (p < 0 || p >= NPROFILES || i < 0 || i >= NSLOTS) { server.send(400, "text/plain", "bad slot"); return; }
  if (!slots[p][i].valid) { server.send(200, "text/plain", "nothing saved in " + slots[p][i].name); return; }
  sendIR(slots[p][i].proto, slots[p][i].addr, slots[p][i].cmd);
  server.send(200, "text/plain", "sent " + String(profileNames[p]) + " " + slots[p][i].name + " (" + slotInfo(p, i) + ")");
}

void handleIRPower() {
  IrSender.sendSamsung(0x0707, 0x02, 1); delay(250);
  IrSender.sendNEC(0x04, 0x08, 1);        delay(250);
  IrSender.sendSony(0x01, 0x15, 1);       delay(250);
  IrSender.sendPanasonic(0x4004, 0x0100, 1);
  server.send(200, "text/plain", "sent power codes: Samsung, LG, Sony, Panasonic\nIf TV reacted, the last brand before it changed is yours.\nBetter: learn the exact code with [LEARN] next to Power.");
}

// ---------------- try-all-brands (codes from Flipper-IRDB) ----------------
// remember the last sent codes (6 per profile)
void addSent(int p, const String &brand, uint8_t proto, uint16_t addr, uint16_t cmd, int mode) {
  int idx = sentCount[p] % 6;
  sent[p][idx].brand = brand;
  sent[p][idx].proto = proto;
  sent[p][idx].addr  = addr;
  sent[p][idx].cmd   = cmd;
  sent[p][idx].mode  = mode;
  sentCount[p]++;
}

String sentList(int p) {
  String s;
  int shown = sentCount[p] < 6 ? sentCount[p] : 6;
  for (int k = 0; k < shown; k++) {
    int idx = (sentCount[p] - 1 - k) % 6;
    if (idx < 0) idx += 6;
    s += "#" + String(sentCount[p] - k) + " " + sent[p][idx].brand + "\n";
  }
  return s;
}

void handleTryAll() {
  int p = server.arg("p").toInt();
  if (p < 0 || p >= NPROFILES) { server.send(400, "text/plain", "bad profile"); return; }
  const LibCode   *lib = libs[p][0];
  unsigned int     n   = libCounts[p][0];
  if (n == 0) { server.send(200, "text/plain", "library empty"); return; }
  if (tryIdx[p] >= (int)n) tryIdx[p] = 0;
  sendIR(lib[tryIdx[p]].proto, lib[tryIdx[p]].addr, lib[tryIdx[p]].cmd);
  String msg = "try " + String(tryIdx[p] + 1) + "/" + String(n) + ": " + lib[tryIdx[p]].brand;
  addSent(p, lib[tryIdx[p]].brand, lib[tryIdx[p]].proto, lib[tryIdx[p]].addr, lib[tryIdx[p]].cmd, 0);
  tryIdx[p]++;
  msg += "\nDevice reacted? -> that brand is yours. Otherwise press again.";
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "text/plain", msg);
}

void handleTryReset() {
  int p = server.arg("p").toInt();
  if (p >= 0 && p < NPROFILES) tryIdx[p] = 0;
  server.send(200, "text/plain", "reset to first brand");
}

void handleTryAuto() {
  int p = server.arg("p").toInt();
  int m = server.arg("m").toInt();
  if (p < 0 || p >= NPROFILES) { server.send(400, "text/plain", "bad profile"); return; }
  autoMode[p]  = (m == 1) ? 1 : 0;
  autoRun[p]   = true;
  autoIdx[p]   = 0;
  autoLast[p]  = 0;
  sentCount[p] = 0;
  server.send(200, "text/plain",
    String("AUTO STARTED (") + (autoMode[p] ? "Ch+" : "Power") + ") - watch the device!\nEvery 3 seconds it sends the next brand's code.\nWhen the device reacts: open [ stop ] and read the last brands.");
}

void handleTryStop() {
  int p = server.arg("p").toInt();
  if (p < 0 || p >= NPROFILES) { server.send(400, "text/plain", "bad profile"); return; }
  autoRun[p] = false;
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "text/plain", "stopped.\n\nLast brands sent (newest first):\n" + sentList(p) +
    "\nNow open the main page and tap [save] on the brand that worked.");
}

// save one of the last sent codes into the matching slot of that profile
void handleSaveSent() {
  int p = server.arg("p").toInt();
  int k = server.arg("k").toInt();
  if (p < 0 || p >= NPROFILES || k < 0 || k >= 6) { server.send(400, "text/plain", "bad args"); return; }
  int shown = sentCount[p] < 6 ? sentCount[p] : 6;
  if (k >= shown) { server.send(200, "text/plain", "no code there"); return; }
  int idx = (sentCount[p] - 1 - k) % 6;
  if (idx < 0) idx += 6;
  int slot = sent[p][idx].mode ? 4 : 0;   // Ch+ -> slot 4, Power -> slot 0
  slots[p][slot].proto = sent[p][idx].proto;
  slots[p][slot].addr  = sent[p][idx].addr;
  slots[p][slot].cmd   = sent[p][idx].cmd;
  slots[p][slot].valid = true;
  saveSlot(p, slot);
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "text/plain", "saved " + sent[p][idx].brand + " as " + String(profileNames[p]) + " " + slots[p][slot].name + ".\nPress [SEND] next to it to test!");
}

// send with the LED and listen with the receiver - checks the receiver wiring
void handleSelfTest() {
  delay(200);
  IrSender.sendSamsung(0x0707, 0x02, 1);
  unsigned long t = millis();
  bool got = false;
  while (millis() - t < 1500) {
    if (IrReceiver.decode()) {
      got = true;
      IrReceiver.resume();
      break;
    }
    delay(5);
  }
  server.send(200, "text/plain",
    got ? "IR receiver OK - it saw the LED's signal. Wiring is correct!"
        : "The receiver did NOT see the signal.\nCheck: point the IR LED directly into the black dome, very close (2-5 cm).\nIf still no: swap the two outer legs (15 <-> 3V3) and try again.");
}

// serve the phone app from flash
void handleApp() {
  File f = LittleFS.open("/app.html", "r");
  if (!f) { server.send(404, "text/plain", "app not uploaded"); return; }
  server.streamFile(f, "text/html");
  f.close();
}

// send an arbitrary code: /code?p=7&a=1799&c=2
void handleCode() {
  int      proto = server.arg("p").toInt();
  uint16_t addr  = (uint16_t)server.arg("a").toInt();
  uint16_t cmd   = (uint16_t)server.arg("c").toInt();
  sendIR(proto, addr, cmd);
  server.sendHeader("Access-Control-Allow-Origin", "*");
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "text/plain", "sent");
}

// ---------------- 433 handlers ----------------
void handleRFRec() {
  rfLen = 0;
  rfPrev = micros();
  rfArmed = true;
  delay(5000);              // press the gate remote now
  rfArmed = false;
  server.send(200, "text/plain", "recorded " + String((unsigned int)rfLen) + " pulses");
}

void handleRFSend() {
  static uint32_t tmp[256];
  noInterrupts();
  uint16_t n = rfLen;
  for (uint16_t i = 0; i < n; i++) tmp[i] = rfBuf[i];
  interrupts();
  if (n == 0) { server.send(200, "text/plain", "nothing recorded"); return; }
  for (uint16_t i = 0; i < n; i++) {
    digitalWrite(RF_TX_PIN, (i % 2) ? LOW : HIGH);
    delayMicroseconds(tmp[i]);
  }
  digitalWrite(RF_TX_PIN, LOW);
  server.send(200, "text/plain", "replayed " + String((unsigned int)n) + " pulses");
}

// ---------------- Wi-Fi / motion ----------------
void handleScan() {
  int n = WiFi.scanNetworks();
  String s;
  for (int i = 0; i < n; i++)
    s += WiFi.SSID(i) + "  (" + String(WiFi.RSSI(i)) + " dBm)\n";
  WiFi.scanDelete();
  server.send(200, "text/plain", s.length() ? s : "no networks found");
}

void handleAlarm() {
  int v = digitalRead(SENSOR_PIN);
  server.send(200, "text/plain", v == LOW ? "OBJECT DETECTED" : "clear");
}

// ---------------- setup ----------------
void setup() {
  Serial.begin(115200);
  loadSlots();
  LittleFS.begin(true);

  pinMode(RF_TX_PIN, OUTPUT);
  pinMode(RF_RX_PIN, INPUT);
  pinMode(SENSOR_PIN, INPUT);
  attachInterrupt(digitalPinToInterrupt(RF_RX_PIN), rfISR, CHANGE);

  IrSender.begin(IR_SEND_PIN, DISABLE_LED_FEEDBACK);
  IrReceiver.begin(IR_RECV_PIN, DISABLE_LED_FEEDBACK);

  WiFi.mode(WIFI_AP);
  WiFi.softAP("MiniFlipper");
  Serial.print("Open http://");
  Serial.println(WiFi.softAPIP());

  server.on("/", handleRoot);
  server.on("/send", handleSend);
  server.on("/learn", handleLearn);
  server.on("/irpower", handleIRPower);
  server.on("/selftest", handleSelfTest);
  server.on("/code", handleCode);
  server.on("/app", handleApp);
  server.on("/tryall", handleTryAll);
  server.on("/tryreset", handleTryReset);
  server.on("/tryauto", handleTryAuto);
  server.on("/trystop", handleTryStop);
  server.on("/savs", handleSaveSent);
  server.on("/rfrec", handleRFRec);
  server.on("/rfsend", handleRFSend);
  server.on("/scan", handleScan);
  server.on("/alarm", handleAlarm);
  server.begin();
}

void loop() {
  server.handleClient();
  for (int p = 0; p < NPROFILES; p++) {
    if (autoRun[p] && millis() - autoLast[p] > 3000) {
      autoLast[p] = millis();
      const LibCode *lib = libs[p][autoMode[p]];
      unsigned int   n   = libCounts[p][autoMode[p]];
      if (n == 0) { autoRun[p] = false; continue; }
      if (autoIdx[p] >= (int)n) autoIdx[p] = 0;
      sendIR(lib[autoIdx[p]].proto, lib[autoIdx[p]].addr, lib[autoIdx[p]].cmd);
      addSent(p, lib[autoIdx[p]].brand, lib[autoIdx[p]].proto, lib[autoIdx[p]].addr, lib[autoIdx[p]].cmd, autoMode[p]);
      autoIdx[p]++;
    }
  }
}
