/* JalDoot sensor NODE - ESP32 DevKit V1 + SR04M-2 + Ra-02 (SX1278) LoRa
   Measures water distance every 5 s (median of 5 readings), works out how fast
   the water is rising, and sends one small LoRa packet to the gateway:

       JD,<node id>,<sequence>,<distance cm>,<rise cm/min>,<OK or FAULT>

   Library needed: "LoRa" by Sandeep Mistry (install from Library Manager).
   Board: ESP32 Dev Module.  Serial Monitor: 115200 baud.
*/
#include <SPI.h>
#include <LoRa.h>

// ---------- Node pin table (matches the wiring PDF) ----------
#define LORA_SCK    18
#define LORA_MISO   19
#define LORA_MOSI   23
#define LORA_NSS     5
#define LORA_RST    14
#define LORA_DIO0   26
#define TRIG_PIN    27   // SR04M-2 label "RX"  (trigger input of the sensor)
#define ECHO_PIN    34   // SR04M-2 label "TX"  (echo output) via 10k/20k divider

// ---------- Settings (must match the gateway) ----------
#define NODE_ID               1
#define LORA_FREQUENCY_HZ     433000000L
#define LORA_SYNC_WORD        0x34

// ---------- Measurement settings ----------
#define SEND_INTERVAL_MS      2000UL  // 2 s update for fast live demonstration
#define SAMPLES_PER_CYCLE     5
#define MIN_VALID_SAMPLES     1       // accept valid samples even if single bounce hits floor
#define MIN_VALID_CM          25.0f   // SR04M-2 blind zone is about 20-25 cm
#define MAX_VALID_CM          450.0f
#define RATE_WINDOW_MS        30000UL // rise rate window responsive for demo
#define RATE_MIN_SPAN_MS      10000UL // rise rate starts showing after 10 s
#define HISTORY_SIZE          14

unsigned long histMs[HISTORY_SIZE];
float         histCm[HISTORY_SIZE];
int           histCount = 0;
unsigned long sequenceNo = 0;
unsigned long lastCycleMs = 0;

// One reading in cm, or -1 if no valid echo.
float readOnceCm() {
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(5);
  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(20);
  digitalWrite(TRIG_PIN, LOW);
  unsigned long us = pulseIn(ECHO_PIN, HIGH, 50000UL);
  if (us == 0) return -1.0f;
  float cm = us * 0.0343f / 2.0f;
  if (cm < MIN_VALID_CM || cm > MAX_VALID_CM) return -1.0f;
  return cm;
}

// Median of several readings. Returns -1 if too few were valid.
float measureMedianCm() {
  float v[SAMPLES_PER_CYCLE];
  int n = 0;
  Serial.print("[Sensor Pings] ");

  for (int i = 0; i < SAMPLES_PER_CYCLE; i++) {
    digitalWrite(TRIG_PIN, LOW);
    delayMicroseconds(10);
    digitalWrite(TRIG_PIN, HIGH);
    delayMicroseconds(25);
    digitalWrite(TRIG_PIN, LOW);

    unsigned long us = pulseIn(ECHO_PIN, HIGH, 60000UL);
    if (us == 0) {
      Serial.print("X(timeout) ");
    } else {
      float cm = us * 0.0343f / 2.0f;
      if (cm < MIN_VALID_CM) {
        Serial.printf("<25(%.1f) ", cm);
      } else if (cm > MAX_VALID_CM) {
        Serial.printf(">450(%.1f) ", cm);
      } else {
        Serial.printf("%.1fcm ", cm);
        v[n++] = cm;
      }
    }
    delay(60);
  }
  Serial.printf("=> %d/5 valid\n", n);

  if (n < 1) {
    Serial.println("  -> Reason: No echo returned. (Tip: Place a mat, box or bucket under the probe on smooth tile floors)");
    return -1.0f;
  }

  for (int i = 1; i < n; i++) {            // tiny insertion sort
    float key = v[i];
    int j = i - 1;
    while (j >= 0 && v[j] > key) { v[j + 1] = v[j]; j--; }
    v[j + 1] = key;
  }
  if (n % 2 == 1) return v[n / 2];
  return (v[n / 2 - 1] + v[n / 2]) / 2.0f;
}

void pushHistory(unsigned long ms, float cm) {
  if (histCount == HISTORY_SIZE) {
    for (int i = 1; i < HISTORY_SIZE; i++) { histMs[i - 1] = histMs[i]; histCm[i - 1] = histCm[i]; }
    histCount--;
  }
  histMs[histCount] = ms;
  histCm[histCount] = cm;
  histCount++;
}

// Water rise in cm per minute. Water rising = distance getting smaller.
float riseRateCmPerMin(unsigned long now, float cm) {
  for (int i = 0; i < histCount; i++) {
    unsigned long age = now - histMs[i];
    if (age <= RATE_WINDOW_MS + 1000UL) {
      if (age < RATE_MIN_SPAN_MS) return 0.0f;
      float rate = (histCm[i] - cm) * 60000.0f / (float)age;
      if (rate > 99.0f) rate = 99.0f;
      if (rate < -99.0f) rate = -99.0f;
      return rate;
    }
  }
  return 0.0f;
}

void setup() {
  Serial.begin(115200);
  pinMode(TRIG_PIN, OUTPUT);
  digitalWrite(TRIG_PIN, LOW);
  pinMode(ECHO_PIN, INPUT);

  SPI.begin(LORA_SCK, LORA_MISO, LORA_MOSI, LORA_NSS);
  LoRa.setPins(LORA_NSS, LORA_RST, LORA_DIO0);
  if (!LoRa.begin(LORA_FREQUENCY_HZ)) {
    Serial.println("LoRa init failed: check 3V3, GND, SPI wires and antenna.");
    while (true) { delay(1000); }
  }
  LoRa.setSyncWord(LORA_SYNC_WORD);   // must come AFTER begin(), which resets the radio
  LoRa.enableCrc();
  lastCycleMs = millis() - SEND_INTERVAL_MS;  // first measurement right away
  Serial.println("JalDoot node ready.");
}

void loop() {
  unsigned long now = millis();
  if (now - lastCycleMs < SEND_INTERVAL_MS) return;
  lastCycleMs = now;

  float cm = measureMedianCm();
  static float lastGoodCm = -1.0f;
  static uint8_t consecutiveFails = 0;

  if (cm > 0.0f) {
    lastGoodCm = cm;
    consecutiveFails = 0;
  } else {
    consecutiveFails++;
    // Hold last good reading for up to 2 missed cycles (4 s) to prevent flickering on tall stand
    if (consecutiveFails <= 2 && lastGoodCm > 0.0f) {
      cm = lastGoodCm;
    }
  }

  char packet[64];
  if (cm > 0.0f) {
    float rate = riseRateCmPerMin(millis(), cm);
    pushHistory(millis(), cm);
    snprintf(packet, sizeof(packet), "JD,%d,%lu,%.1f,%.2f,OK", NODE_ID, sequenceNo, cm, rate);
  } else {
    snprintf(packet, sizeof(packet), "JD,%d,%lu,-1.0,0.00,FAULT", NODE_ID, sequenceNo);
  }

  LoRa.beginPacket();
  LoRa.print(packet);
  LoRa.endPacket();               // waits until the packet is sent
  Serial.printf("TX: %s\n", packet);
  sequenceNo++;
}
