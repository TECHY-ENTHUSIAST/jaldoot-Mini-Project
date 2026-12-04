/* JalDoot GATEWAY - ESP32 DevKit V1 + Ra-02 (SX1278) LoRa
   Receives water measurements from the node, picks the warning level and drives
   LEDs, buzzer, (optional) relay and Telegram alerts.

   Packet format from the node:  JD,<node id>,<sequence>,<distance cm>,<rise cm/min>,<OK|FAULT>

   Library needed: "LoRa" by Sandeep Mistry (install from Library Manager).
   Board: ESP32 Dev Module.  Serial Monitor: 115200 baud.

   Changes compared with the first version:
     - sync word is set AFTER LoRa.begin() (begin() resets the radio)
     - 3 bad readings in a row are needed before FAULT
     - 2 matching packets are needed to raise an alert; lowering waits (hold-down)
     - RED stays latched if the node is lost (alarm does not switch off by itself)
     - Telegram only sends on a change, plus a RED reminder every 5 minutes
     - relay is OFF by default (RELAY_ENABLED 0) until you have tested your module
*/
#include <SPI.h>
#include <LoRa.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>

// ---------- Gateway pin table (matches the wiring PDF) ----------
#define LORA_SCK        18
#define LORA_MISO       19
#define LORA_MOSI       23
#define LORA_NSS         5
#define LORA_RST        14
#define LORA_DIO0       26
#define RELAY_PIN       25  // CW-020 IN: LOW = relay ON
#define BUZZER_PIN      13
#define LED_GREEN_PIN   32
#define LED_YELLOW_PIN  33
#define LED_RED_PIN     27

// ---------- Hardware options ----------
#define RELAY_ENABLED    0  // 0 = never touch GPIO25 (safe). Set 1 only after testing the relay.
#define BUZZER_PASSIVE   0  // 0 = active buzzer (beeps by itself when HIGH), 1 = passive (needs tone)

// ---------- Site and radio settings (node must use the same values) ----------
#define LORA_FREQUENCY_HZ       433000000L
#define LORA_SYNC_WORD          0x34
#define EXPECTED_NODE_ID        1
#define BASELINE_CM             200.0f  // sensor-to-water distance when the channel is EMPTY (measure it!)
#define YELLOW_LEVEL_CM          80.0f  // water height above empty level
#define RED_LEVEL_CM            120.0f
#define YELLOW_RISE_CM_PER_MIN    5.0f
#define RED_RISE_CM_PER_MIN      10.0f
#define NODE_LOST_TIMEOUT_MS    15000UL // 15 s timeout

// ---------- Filtering (Fast for Live Demo) ----------
#define BAD_READINGS_BEFORE_FAULT 3
#define CONFIRM_PACKETS           1     // Instant reaction: triggers alarm immediately on 1st packet!
#define HOLD_DOWN_FROM_RED_MS   10000UL // Recovers from RED in 10 s (was 2 minutes)
#define HOLD_DOWN_OTHER_MS       5000UL // Recovers to GREEN in 5 s (was 30 s)

// ---------- Telegram (fill in before deploying) ----------
#define TELEGRAM_MIN_INTERVAL_MS 60000UL
#define RED_REMINDER_MS         300000UL
#define WIFI_SSID     ""
#define WIFI_PASSWORD ""
#define TELEGRAM_BOT_TOKEN ""
#define TELEGRAM_CHAT_ID   ""

enum AlertLevel { LEVEL_GREEN = 0, LEVEL_YELLOW = 1, LEVEL_RED = 2, LEVEL_FAULT = 3 };
AlertLevel currentLevel = LEVEL_GREEN;       // setup() calls applyOutputs(LEVEL_FAULT) to force first update
AlertLevel lastTelegramLevel = LEVEL_FAULT;
unsigned long lastPacketMs = 0;
unsigned long lastTelegramMs = 0;
unsigned long buzzerToggleMs = 0;
bool buzzerOn = false;
uint8_t badCount = 0;
AlertLevel candidate = LEVEL_GREEN;
uint8_t candidateCount = 0;
unsigned long belowSinceMs = 0;
AlertLevel holdMax = LEVEL_GREEN;

bool telegramConfigured() {
  return strlen(WIFI_SSID) > 0 &&
         strlen(TELEGRAM_BOT_TOKEN) > 0 &&
         strlen(TELEGRAM_CHAT_ID) > 0;
}

String urlEncode(const String &text) {
  const char *hex = "0123456789ABCDEF";
  String out;
  for (size_t i = 0; i < text.length(); ++i) {
    const char c = text[i];
    if (isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' || c == '.' || c == '~') out += c;
    else if (c == ' ') out += "%20";
    else { out += '%'; out += hex[(c >> 4) & 0x0F]; out += hex[c & 0x0F]; }
  }
  return out;
}

const char *levelName(AlertLevel level) {
  switch (level) {
    case LEVEL_GREEN:  return "GREEN / SAFE";
    case LEVEL_YELLOW: return "YELLOW / WATCH";
    case LEVEL_RED:    return "RED / DANGER";
    default:           return "FAULT / NODE LOST";
  }
}

// ---------- Buzzer ----------
void buzzerInit() {
#if BUZZER_PASSIVE
  #if ESP_ARDUINO_VERSION_MAJOR >= 3
    ledcAttach(BUZZER_PIN, 2500, 8);
  #else
    ledcSetup(0, 2500, 8);
    ledcAttachPin(BUZZER_PIN, 0);
  #endif
#else
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, LOW);
#endif
}

void buzzerWrite(bool on) {
#if BUZZER_PASSIVE
  #if ESP_ARDUINO_VERSION_MAJOR >= 3
    ledcWriteTone(BUZZER_PIN, on ? 2500 : 0);
  #else
    ledcWriteTone(0, on ? 2500 : 0);
  #endif
#else
  digitalWrite(BUZZER_PIN, on ? HIGH : LOW);
#endif
}

void setBuzzer(bool on) {
  if (on == buzzerOn) return;
  buzzerOn = on;
  buzzerWrite(on);
}

void serviceBuzzer() {
  const unsigned long now = millis();
  if (currentLevel == LEVEL_RED) {
    if (now - buzzerToggleMs >= 500UL) {
      buzzerToggleMs = now;
      setBuzzer(!buzzerOn);
    }
  } else {
    setBuzzer(false);
  }
}

// ---------- Outputs ----------
void applyOutputs(AlertLevel level) {
  if (level == currentLevel) return;
  currentLevel = level;
  digitalWrite(LED_GREEN_PIN,  level == LEVEL_GREEN ? HIGH : LOW);
  digitalWrite(LED_YELLOW_PIN, (level == LEVEL_YELLOW || level == LEVEL_FAULT) ? HIGH : LOW);
  digitalWrite(LED_RED_PIN,    (level == LEVEL_RED    || level == LEVEL_FAULT) ? HIGH : LOW);
#if RELAY_ENABLED
  digitalWrite(RELAY_PIN, level == LEVEL_RED ? LOW : HIGH);  // active-low relay
#endif
  setBuzzer(false);
  buzzerToggleMs = millis();
  candidateCount = 0;
  belowSinceMs = 0;
  holdMax = LEVEL_GREEN;
  Serial.printf("Alert state: %s\n", levelName(level));
}

// ---------- Wi-Fi and Telegram ----------
void connectWiFiIfNeeded() {
  if (!telegramConfigured()) return;
  static wl_status_t lastStatus = WL_IDLE_STATUS;
  wl_status_t currentStatus = WiFi.status();

  if (currentStatus != lastStatus) {
    if (currentStatus == WL_CONNECTED) {
      Serial.printf("[Wi-Fi] Connected! Gateway IP: %s\n", WiFi.localIP().toString().c_str());
    } else if (currentStatus == WL_CONNECT_FAILED || currentStatus == WL_NO_SSID_AVAIL) {
      Serial.println("[Wi-Fi] Failed to connect or SSID not found (Ensure Wi-Fi is 2.4 GHz!)");
    }
    lastStatus = currentStatus;
  }

  if (currentStatus == WL_CONNECTED) return;

  static unsigned long lastAttemptMs = 0;
  if (lastAttemptMs != 0 && millis() - lastAttemptMs < 20000UL) return;
  lastAttemptMs = millis();
  Serial.printf("[Wi-Fi] Connecting to '%s'...\n", WIFI_SSID);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
}

void sendTelegramIfAllowed(AlertLevel level, const String &detail) {
  if (!telegramConfigured() || WiFi.status() != WL_CONNECTED) return;
  static unsigned long lastTryMs = 0;
  const unsigned long now = millis();
  if (lastTryMs != 0 && now - lastTryMs < 10000UL) return;   // throttle retries

  const bool changed    = (level != lastTelegramLevel);
  const bool escalating = changed && level >= LEVEL_YELLOW;                    // YELLOW, RED, FAULT: send at once
  const bool settled    = changed && (now - lastTelegramMs >= TELEGRAM_MIN_INTERVAL_MS);  // back to GREEN
  const bool reminder   = !changed && level == LEVEL_RED && (now - lastTelegramMs >= RED_REMINDER_MS);
  if (!(escalating || settled || reminder)) return;
  lastTryMs = now;

  String message = "JalDoot: " + String(levelName(level)) + "\n" + detail;
  String url = "https://api.telegram.org/bot" + String(TELEGRAM_BOT_TOKEN) +
               "/sendMessage?chat_id=" + String(TELEGRAM_CHAT_ID) +
               "&text=" + urlEncode(message);
  WiFiClientSecure client;
  client.setInsecure();            // demo only: does not check the server certificate
  HTTPClient http;
  http.setConnectTimeout(3000);
  http.setTimeout(3000);
  if (!http.begin(client, url)) return;
  int result = http.GET();
  Serial.printf("Telegram HTTP result: %d\n", result);
  http.end();
  if (result == 200) {
    lastTelegramMs = millis();
    lastTelegramLevel = level;
  }
}

// ---------- Decision logic ----------
AlertLevel decideLevel(float distanceCm, float rateCmPerMin) {
  const float levelCm = BASELINE_CM - distanceCm;
  if (levelCm >= RED_LEVEL_CM    || rateCmPerMin >= RED_RISE_CM_PER_MIN)    return LEVEL_RED;
  if (levelCm >= YELLOW_LEVEL_CM || rateCmPerMin >= YELLOW_RISE_CM_PER_MIN) return LEVEL_YELLOW;
  return LEVEL_GREEN;
}

// Raising an alert (or recovering from FAULT) needs CONFIRM_PACKETS matching packets in a row.
// Lowering an alert waits until the lower reading has lasted for the hold-down time.
void processLevel(AlertLevel d) {
  const unsigned long now = millis();
  if (d == currentLevel) {
    candidateCount = 0;
    belowSinceMs = 0;
    holdMax = LEVEL_GREEN;
    return;
  }
  if (currentLevel == LEVEL_FAULT || d > currentLevel) {
    belowSinceMs = 0;
    holdMax = LEVEL_GREEN;
    if (d == candidate) candidateCount++;
    else { candidate = d; candidateCount = 1; }
    if (candidateCount >= CONFIRM_PACKETS) applyOutputs(d);
    return;
  }
  candidateCount = 0;
  if (belowSinceMs == 0) { belowSinceMs = now; holdMax = d; }
  if (d > holdMax) holdMax = d;
  const unsigned long hold = (currentLevel == LEVEL_RED) ? HOLD_DOWN_FROM_RED_MS : HOLD_DOWN_OTHER_MS;
  if (now - belowSinceMs >= hold) applyOutputs(holdMax);
}

void handlePacket() {
  String packet;
  while (LoRa.available() && packet.length() < 80) packet += static_cast<char>(LoRa.read());
  while (LoRa.available()) LoRa.read();

  int nodeId = -1;
  long sequence = -1;
  float distanceCm = -1.0f, rateCmPerMin = 0.0f;
  char flag[12] = {0};
  if (sscanf(packet.c_str(), "JD,%d,%ld,%f,%f,%11s", &nodeId, &sequence, &distanceCm, &rateCmPerMin, flag) != 5 ||
      nodeId != EXPECTED_NODE_ID) {
    Serial.printf("Rejected packet: %s\n", packet.c_str());
    return;
  }

  lastPacketMs = millis();
  Serial.printf("Node %d seq %ld: distance %.1f cm, level %.1f cm, rise %.2f cm/min, %s, RSSI %d dBm, SNR %.1f dB\n",
                nodeId, sequence, distanceCm, BASELINE_CM - distanceCm, rateCmPerMin, flag,
                LoRa.packetRssi(), LoRa.packetSnr());

  if (strcmp(flag, "OK") != 0 || distanceCm < 0.0f) {
    if (badCount < 250) badCount++;
    if (badCount >= BAD_READINGS_BEFORE_FAULT) {
      if (currentLevel != LEVEL_RED) applyOutputs(LEVEL_FAULT);   // never cancel a RED alarm
      sendTelegramIfAllowed(LEVEL_FAULT, "Sensor fault reported by node " + String(nodeId));
    }
    return;
  }
  badCount = 0;

  processLevel(decideLevel(distanceCm, rateCmPerMin));
  String detail = "Node " + String(nodeId) + ", level " + String(BASELINE_CM - distanceCm, 1) +
                  " cm, rising " + String(rateCmPerMin, 2) + " cm/min.";
  sendTelegramIfAllowed(currentLevel, detail);
}

void setup() {
  Serial.begin(115200);
#if RELAY_ENABLED
  pinMode(RELAY_PIN, OUTPUT);
  digitalWrite(RELAY_PIN, HIGH);   // OFF (active-low), set immediately after pinMode
#endif
  pinMode(LED_GREEN_PIN, OUTPUT);
  pinMode(LED_YELLOW_PIN, OUTPUT);
  pinMode(LED_RED_PIN, OUTPUT);
  digitalWrite(LED_GREEN_PIN, LOW);
  digitalWrite(LED_YELLOW_PIN, LOW);
  digitalWrite(LED_RED_PIN, LOW);
  buzzerInit();

  SPI.begin(LORA_SCK, LORA_MISO, LORA_MOSI, LORA_NSS);
  LoRa.setPins(LORA_NSS, LORA_RST, LORA_DIO0);
  if (!LoRa.begin(LORA_FREQUENCY_HZ)) {
    Serial.println("LoRa init failed: check 3V3, GND, SPI wires and antenna.");
    while (true) { delay(1000); }
  }
  LoRa.setSyncWord(LORA_SYNC_WORD);   // must come AFTER begin(), which resets the radio
  LoRa.enableCrc();
  LoRa.receive();

  WiFi.mode(WIFI_STA);
  applyOutputs(LEVEL_FAULT);          // start in FAULT until the node is heard
  Serial.println("JalDoot gateway ready.");
}

void loop() {
  connectWiFiIfNeeded();
  int packetSize = LoRa.parsePacket();
  if (packetSize) handlePacket();

  static unsigned long lastHeartbeatMs = 0;
  if (millis() - lastHeartbeatMs >= 10000UL) {
    lastHeartbeatMs = millis();
    if (lastPacketMs == 0) {
      Serial.println("[Gateway] Listening on 433 MHz... Waiting for Node 1 first packet.");
    } else if (millis() - lastPacketMs > NODE_LOST_TIMEOUT_MS) {
      Serial.printf("[Gateway] Waiting for packets (Last heard %lu s ago)...\n", (millis() - lastPacketMs) / 1000);
    }
  }

  const bool nodeLost = (lastPacketMs == 0) || (millis() - lastPacketMs > NODE_LOST_TIMEOUT_MS);
  if (nodeLost) {
    if (currentLevel != LEVEL_RED) applyOutputs(LEVEL_FAULT);   // RED stays latched if the node dies
    sendTelegramIfAllowed(LEVEL_FAULT, currentLevel == LEVEL_RED
        ? "Node lost. The RED alarm stays on."
        : "No valid node packet within timeout.");
  }
  serviceBuzzer();
  delay(10);
}
