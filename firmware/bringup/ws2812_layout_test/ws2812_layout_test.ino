/*
 * TEST 3 — WS2812B 8x32 matrix: discover the pixel layout
 *
 * Before any arrow or dot can be drawn we need to know how the panel's 256
 * pixels are physically ordered. Panels differ: runs may follow the 8-pixel
 * axis or the 32-pixel axis, they may be progressive (every run starts at the
 * same edge) or serpentine (alternate runs reverse), and pixel 0 can be in any
 * corner. This sketch answers all three questions by eye.
 *
 * THE TRICK: a WS2812B chain latches the first 24 bits it sees and passes the
 * rest downstream, so if we send data for only the first 40 pixels, exactly
 * those 40 light and the remaining 216 stay dark. That lets us trace the
 * physical path with a 120-byte buffer instead of the 768 bytes a full frame
 * would need — which would not fit in the ATtiny85's 512 bytes of SRAM.
 *
 * Wiring:
 *   Matrix DIN  -> ATtiny85 P0  (PB0), ideally through a 330 ohm series resistor
 *   Matrix GND  -> common ground with the ATtiny85  <-- REQUIRED
 *   Matrix +5V  -> external 5 V supply, NOT the ATtiny85 / USB (see below)
 *
 * POWER: all 256 driver chips draw roughly 1 mA each even while dark, so the
 * panel idles at about 0.26 A before lighting anything. That is most of a USB
 * port's budget. Give the panel its own 5 V supply and tie the grounds
 * together. Keep this test's brightness low — it deliberately uses a value of
 * 32/255 so the lit pixels draw a few mA each.
 *
 * WHAT YOU SHOULD SEE, looping forever:
 *
 *   Phase A (5 s):  40 pixels lit in five bands of 8 —
 *                   red, green, blue, yellow, white
 *   Phase B (12 s): a single white pixel walking 0 -> 39, 300 ms per step
 *
 * HEARTBEAT ON LED1 (P1) — a diagnostic, not part of the layout test. The
 * on-board LED mirrors which phase the sketch is in, so the board can tell us
 * it is alive even when the panel stays dark:
 *
 *   3 quick flashes  -> setup() ran; the sketch is alive
 *   solid ON         -> Phase A, the five colour bands are being sent
 *   flashing ~3 Hz   -> Phase B, one flash per walking-pixel step
 *   off for 1 s      -> the blackout gap before the cycle repeats
 *
 * If LED1 does none of that, the board is not running this sketch and the panel
 * is not the problem. Driving P1 also pulses the sensor's TRIG line, firing
 * stray ultrasonic bursts that nothing reads — harmless.
 *
 * WHAT TO REPORT BACK — Phase A answers the layout in one glance:
 *   1. Which corner is the red band's first pixel in?
 *   2. Does each 8-pixel band run across the panel's SHORT (8) axis or along
 *      the LONG (32) axis?
 *   3. Does the green band continue in the same direction as red (progressive)
 *      or come back the other way (serpentine)?
 * Phase B is there to resolve any band whose direction is ambiguous.
 *
 * Board:  ATtiny85 "Digispark" style module (USB, micronucleus bootloader)
 * Core:   ATTinyCore -> "ATtiny85 (Micronucleus / DigiSpark)"
 */

#include <tinyNeoPixel_Static.h>

const uint8_t  DATA_PIN      = 0;  // PB0, per the I/O Pin Map
const uint8_t  HEARTBEAT_PIN = 1;  // PB1, the on-board LED — liveness only
const uint16_t TEST_PIXELS   = 40; // five bands of 8; 40 * 3 = 120 bytes of RAM
const uint8_t  LEVEL         = 32; // keep current low: ~1/8 brightness

// tinyNeoPixel_Static takes the frame buffer from us rather than malloc'ing it,
// which keeps the RAM cost visible and predictable.
byte pixelBuffer[TEST_PIXELS * 3];

tinyNeoPixel panel = tinyNeoPixel(TEST_PIXELS, DATA_PIN,
                                  NEO_GRB + NEO_KHZ800, pixelBuffer);

void setup() {
  // tinyNeoPixel_Static has no begin() — setting the pin as an output is the
  // only initialisation it needs, since the buffer is supplied above.
  pinMode(DATA_PIN, OUTPUT);
  pinMode(HEARTBEAT_PIN, OUTPUT);

  // Three quick flashes: proof that setup() ran at all.
  for (uint8_t i = 0; i < 3; i++) {
    digitalWrite(HEARTBEAT_PIN, HIGH);
    delay(100);
    digitalWrite(HEARTBEAT_PIN, LOW);
    delay(100);
  }

  panel.clear();
  panel.show();
}

// Five bands of eight, so you can count runs and spot a direction reversal.
void showBands() {
  for (uint16_t i = 0; i < TEST_PIXELS; i++) {
    uint8_t r = 0, g = 0, b = 0;
    switch (i / 8) {
      case 0: r = LEVEL;                       break;  // red
      case 1:            g = LEVEL;            break;  // green
      case 2:                       b = LEVEL; break;  // blue
      case 3: r = LEVEL; g = LEVEL;            break;  // yellow
      default: r = LEVEL; g = LEVEL; b = LEVEL; break; // white
    }
    panel.setPixelColor(i, r, g, b);
  }
  panel.show();
}

// One pixel at a time, in index order — traces the path unambiguously.
// LED1 flashes once per step, so the pace is visible without the panel.
void walkOnePixel() {
  for (uint16_t i = 0; i < TEST_PIXELS; i++) {
    panel.clear();
    panel.setPixelColor(i, LEVEL, LEVEL, LEVEL);
    panel.show();

    digitalWrite(HEARTBEAT_PIN, HIGH);
    delay(150);
    digitalWrite(HEARTBEAT_PIN, LOW);
    delay(150);
  }
}

void loop() {
  showBands();
  digitalWrite(HEARTBEAT_PIN, HIGH);   // solid through Phase A
  delay(5000);

  walkOnePixel();                      // flashes once per step

  digitalWrite(HEARTBEAT_PIN, LOW);
  panel.clear();
  panel.show();
  delay(1000);        // a clear gap so you know the cycle restarted
}
