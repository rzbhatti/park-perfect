/*
 * TEST 2 of 2 — HC-SR04 ultrasonic sensor test
 *
 * Wiring (per the I/O pin map in docs/hardware.md):
 *
 *   HC-SR04 VCC  -> ATtiny85 5V   (the "5U"/5V pin — sensor needs a full 5 V)
 *   HC-SR04 GND  -> ATtiny85 GND
 *   HC-SR04 TRIG -> ATtiny85 P1   (PB1) <-- shares the on-board LED
 *   HC-SR04 ECHO -> ATtiny85 P2   (PB2)
 *   P3 / P4 unused by this test (P3 is USB D-, P4 is USB D+)
 *
 * WHY THIS WAY ROUND
 * TRIG is an MCU output, so P1 is a pin we drive: we own the on-board LED and
 * can blink it at will. The reverse (ECHO on P1) makes that impossible — the
 * sensor's ECHO output actively holds the line LOW between measurements, so
 * driving P1 HIGH would fight it at 30-50 mA, past the ATtiny's 40 mA per-pin
 * limit. As a bonus, ECHO on P2 is unloaded by the LED, which is better for
 * the signal. See docs/hardware.md for the full argument.
 *
 * READING THE RESULT — the on-board LED next to the P1 label:
 *
 *   blinking SLOW  (~0.6 Hz)   -> object far     (about 4 m)
 *   blinking FAST  (~12 Hz)    -> object near
 *   solid-ish, very fast       -> object closer than 10 cm
 *   double-flash + 1 s pause   -> NO ECHO / out of range  (the failure pattern)
 *
 * Aim it at a wall a metre away, then bring your hand in: the blink should
 * speed up smoothly. If you only ever get the double-flash pattern, check the
 * sensor's 5 V supply first, then the TRIG/ECHO wires.
 *
 * A NOTE ON THE STRAY BURSTS
 * Holding TRIG high for the LED's "on" phase re-triggers the sensor, so it
 * fires extra ultrasonic bursts we ignore. That is harmless — the sensor just
 * ranges and nothing reads the result. The loop always leaves TRIG low for at
 * least 60 ms before the real measurement, which is the settling time the
 * HC-SR04 wants between readings, so the reading itself is clean.
 *
 * Board:  ATtiny85 "Digispark" style module (USB, micronucleus bootloader)
 * Core:   ATTinyCore -> "ATtiny85 (Micronucleus / DigiSpark)"
 */

const uint8_t TRIG_LED_PIN = 1;   // PB1 — sensor trigger AND the on-board LED
const uint8_t ECHO_PIN     = 2;   // PB2 — sensor echo, no on-board load

// pulseIn timeout in microseconds. 25000 us of round trip ~= 4.3 m,
// comfortably past the sensor's 4 m rated maximum.
const unsigned long ECHO_TIMEOUT_US = 25000UL;

const unsigned int MIN_VALID_CM = 2;    // sensor's rated minimum
const unsigned int MAX_VALID_CM = 400;  // sensor's rated maximum

// Blink half-period limits, in milliseconds.
const unsigned int FASTEST_MS = 20;   // 10 cm and closer
const unsigned int SLOWEST_MS = 800;  // 400 cm
const unsigned int SETTLE_MS  = 60;   // HC-SR04 wants this much idle between reads

void setup() {
  pinMode(TRIG_LED_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);
  digitalWrite(TRIG_LED_PIN, LOW);
  delay(SETTLE_MS);           // let the sensor settle after power-up
}

// Fires one burst and returns the round-trip time in microseconds,
// or 0 if no echo came back before the timeout. Assumes TRIG has already
// been low long enough for the sensor to be idle.
unsigned long readEchoMicros() {
  digitalWrite(TRIG_LED_PIN, HIGH);
  delayMicroseconds(10);      // HC-SR04 wants a 10 us trigger pulse
  digitalWrite(TRIG_LED_PIN, LOW);

  return pulseIn(ECHO_PIN, HIGH, ECHO_TIMEOUT_US);
}

// Two quick flashes then a pause — the "sensor not answering" signature.
// Deliberately unlike any valid distance pattern.
void signalNoEcho() {
  for (uint8_t i = 0; i < 2; i++) {
    digitalWrite(TRIG_LED_PIN, HIGH);
    delay(60);
    digitalWrite(TRIG_LED_PIN, LOW);
    delay(120);
  }
  delay(1000);
}

void loop() {
  // TRIG has been low for at least SETTLE_MS, so the sensor is idle.
  unsigned long echoUs = readEchoMicros();

  // Speed of sound ~343 m/s: distance_cm = microseconds / 58 (there and back).
  unsigned int distanceCm = (unsigned int)(echoUs / 58UL);

  if (echoUs == 0 || distanceCm < MIN_VALID_CM || distanceCm > MAX_VALID_CM) {
    signalNoEcho();
    return;
  }

  // 10 cm -> 20 ms half-period (fast), 400 cm -> 800 ms (slow).
  unsigned int halfPeriodMs = distanceCm * 2;
  if (halfPeriodMs < FASTEST_MS) halfPeriodMs = FASTEST_MS;
  if (halfPeriodMs > SLOWEST_MS) halfPeriodMs = SLOWEST_MS;

  digitalWrite(TRIG_LED_PIN, HIGH);      // LED on (also re-triggers the sensor)
  delay(halfPeriodMs);
  digitalWrite(TRIG_LED_PIN, LOW);       // LED off

  // Stretch the off phase to at least SETTLE_MS so the next reading is clean.
  delay(halfPeriodMs > SETTLE_MS ? halfPeriodMs : SETTLE_MS);
}
