/*
 * TEST 1 of 2 — ATtiny85 board smoke test (onboard LED blinker)
 *
 * Purpose: prove the board, the bootloader and the toolchain all work,
 * before any sensor is involved.
 *
 * Board:  ATtiny85 "Digispark" style module (USB, micronucleus bootloader)
 * Core:   ATTinyCore -> "ATtiny85 (Micronucleus / DigiSpark)"
 *
 * On these clones the onboard user LED sits on either P1 (most common)
 * or P0 (a few revisions). This sketch drives BOTH, so whichever one your
 * board uses, you will see it blink. On this board it is P1, confirmed by
 * running this sketch: only the LED beside the P1 label lit.
 *
 * Safe to run with the sensor still wired up. P1 is TRIG in the final pin map
 * — an MCU output — so blinking it just fires stray ultrasonic bursts that
 * nothing reads. Neither P0 nor P1 is ever driven against another output.
 *
 * Expected result: the onboard LED blinks steadily, ~1 Hz (0.5 s on, 0.5 s off).
 * The second LED next to the USB connector is the power LED — it stays on
 * solid and is NOT the one under test.
 */

const uint8_t LED_A = 1;   // PB1 — onboard LED on most Digispark clones
const uint8_t LED_B = 0;   // PB0 — onboard LED on some revisions

void setup() {
  pinMode(LED_A, OUTPUT);
  pinMode(LED_B, OUTPUT);
}

void loop() {
  digitalWrite(LED_A, HIGH);
  digitalWrite(LED_B, HIGH);
  delay(500);

  digitalWrite(LED_A, LOW);
  digitalWrite(LED_B, LOW);
  delay(500);
}
