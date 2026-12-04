/* JalDoot - Quick SR04M-2 / JSN-SR04T Sensor Diagnostic Test
   Use this standalone sketch to test your ultrasonic sensor before running full LoRa.
   
   Wiring:
     - SR04M-2 5V  -> ESP32 VIN (5V USB)
     - SR04M-2 GND -> ESP32 GND
     - SR04M-2 RX  (TRIG) -> ESP32 GPIO27 (D27)
     - SR04M-2 TX  (ECHO) -> 10k resistor -> ESP32 GPIO34 (D34)
                             20k resistor from GPIO34 to GND
*/

#define TRIG_PIN 27
#define ECHO_PIN 34

void setup() {
  Serial.begin(115200);
  delay(1000);
  Serial.println("\n--- JalDoot SR04M-2 Sensor Diagnostic Test ---");
  Serial.printf("TRIG pin: GPIO %d | ECHO pin: GPIO %d\n", TRIG_PIN, ECHO_PIN);
  
  pinMode(TRIG_PIN, OUTPUT);
  digitalWrite(TRIG_PIN, LOW);
  pinMode(ECHO_PIN, INPUT);

  // Check initial state of ECHO pin
  int initialEcho = digitalRead(ECHO_PIN);
  Serial.printf("Idle ECHO pin state: %s (should be LOW / 0)\n", initialEcho == LOW ? "LOW (Normal)" : "HIGH (Stuck/Short!)");
  if (initialEcho == HIGH) {
    Serial.println("WARNING: ECHO pin is pulled HIGH at idle! Check divider and wiring.");
  }
}

void loop() {
  // Send 25 microsecond trigger pulse (optimal for SR04M-2)
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(5);
  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(25);
  digitalWrite(TRIG_PIN, LOW);

  // Measure pulse duration (up to 60 ms / 60000 us)
  unsigned long duration = pulseIn(ECHO_PIN, HIGH, 60000UL);

  if (duration == 0) {
    Serial.println("[FAIL] pulseIn timeout (0 us). No echo received.");
    Serial.println("       -> Check: 1) Is sensor VCC connected to 5V (VIN)?");
    Serial.println("                 2) Is RX on D27 and TX on 10k divider to D34?");
    Serial.println("                 3) Are breadboard GNDs connected to ESP32 GND?");
    Serial.println("                 4) Is the probe cable securely plugged in?");
  } else {
    float distanceCm = duration * 0.0343f / 2.0f;
    Serial.printf("[OK] Echo duration: %5lu us | Distance: %6.1f cm ", duration, distanceCm);
    
    if (distanceCm < 25.0f) {
      Serial.println("<-- BLIND ZONE! Distance is < 25 cm. Move target to 30-100 cm.");
    } else if (distanceCm > 450.0f) {
      Serial.println("<-- OUT OF RANGE! (> 450 cm)");
    } else {
      Serial.println("<-- VALID READING!");
    }
  }

  delay(500);
}
