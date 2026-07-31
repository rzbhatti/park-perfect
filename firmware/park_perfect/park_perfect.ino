/*
 * Park Perfect — display firmware v1
 *
 * An 8x32 WS2812B panel, mounted portrait, shows an arrow that climbs as the
 * car approaches and a solid dot at the top that changes colour with proximity.
 * The full behavioural specification lives in docs/display-behaviour.md; this
 * file implements it.
 *
 * Wiring (see docs/hardware.md for the pin map and the reasoning behind it):
 *   WS2812B DIN  -> P0 (PB0), through a 330 ohm series resistor
 *   HC-SR04 TRIG -> P1 (PB1)   — also the module's on-board LED
 *   HC-SR04 ECHO -> P2 (PB2)
 *   Panel +5V    -> its own 5 V supply, grounds tied to the ATtiny85
 *   SW1          -> P3 (PB3) to GND — field calibration. P3 is USB D-, so
 *                   never hold SW1 during upload or the first ~5 s of power.
 *   P4 stays reserved for USB D+
 *
 * Behaviour summary:
 *   > 260 cm (~8.5 ft) green dot, no arrow
 *   260 -> 235 cm    green, arrow grows in from the bottom, fully formed at 235
 *   235 -> 76 cm     green, arrow tip climbing row 7 -> 16
 *   76 -> 36 cm      orange, arrow tip climbing row 16 -> 24
 *   36 -> 26 cm      red, tip held at row 24 — 14 to 10 in, the "stop here" band
 *   <= 25 cm (10 in) red, and the dot BLINKS: too close, back out
 *   Backing out reverses the tip and flips the arrow to point downward.
 *   The display follows the measurements directly — no smoothing lag; an
 *   averaged copy of the distance exists only to decide "the car is still".
 *   No change for 10 s blanks the panel; any movement wakes it. While blanked
 *   the MCU power-downs between ~0.25 s watchdog-timed pings; a button press
 *   or a changed reading wakes it immediately.
 *
 * Field calibration (v2):
 *   Hold SW1 for 2 s: a blue disk fills the BOTTOM 8x8 (calibration mode) —
 *   a block nothing else ever lights. Park at the PERFECT spot, short-press:
 *   that distance becomes the centre of the stop band — solid red starts
 *   6 cm beyond it, blinking 5 cm inside it — and is saved to EEPROM.
 *   3 blue flashes = saved; 3 red flashes = rejected (no echo or outside
 *   10–100 cm), old value kept. 30 s without a press, or another 2 s hold,
 *   exits unchanged.
 *
 * Board:  ATtiny85 "Digispark" style module (USB, micronucleus bootloader)
 * Core:   ATTinyCore -> "ATtiny85 (Micronucleus / DigiSpark)"
 */

#include <avr/eeprom.h>
#include <avr/interrupt.h>
#include <avr/sleep.h>
#include <avr/wdt.h>
#include "ws2812_stream.h"

// ----------------------------------------------------------------- pins -----
const uint8_t PIXEL_PIN  = 0;   // PB0 -> WS2812B DIN
const uint8_t TRIG_PIN   = 1;   // PB1 -> HC-SR04 TRIG
const uint8_t ECHO_PIN   = 2;   // PB2 -> HC-SR04 ECHO
const uint8_t BUTTON_PIN = 3;   // PB3 -> SW1 to GND (USB D-, idles HIGH)

// ------------------------------------------------------- panel geometry -----
const uint16_t PIXEL_COUNT      = 256;
const uint8_t  FRAME_BYTES      = PIXEL_COUNT / 8;   // 1 bit per pixel = 32
const uint8_t  ARROW_TOP_ROW    = 24;                // rows 1..24 = arrow zone
const uint8_t  DOT_FIRST_Y      = 24;                // row 25, 0-indexed

// -------------------------------------------------- distance thresholds -----
// FAR_CM was pushed to 460 cm (~15 ft) on 2026-07-31 — a deliberate ~15% bet
// past the HC-SR04's 400 cm rating — and reverted the same day after failing
// on hardware: the sensor could not range the car reliably out there. The
// 400 cm rating is the physical limit, not a starting point for negotiation;
// a longer green band needs a longer-range sensor, not a bigger constant.
const int FAR_CM         = 260;  // ~8.5 ft: arrow appears at or below this
const int ENTRY_CM       = FAR_CM - 25;   // fully formed here — see tipForDistance
const int YELLOW_BASE_CM = 76;   // ~2.5 ft: orange onset, unless raised (below)
const int HYST_CM        = 4;    // hysteresis either side of a colour boundary
const int BLINK_HYST     = 3;

// The stop band is centred on ONE calibrated value: stopCm, the spot where a
// perfectly parked car sits. Solid red starts 6 cm beyond it, blinking 5 cm
// inside it — an 11 cm band, wide enough to stop in comfortably and much wider
// than the sensor's jitter. The default reproduces v1's fixed constants
// exactly (stop 30 -> red 36, blink 25), so an uncalibrated device behaves
// identically to v1. stopCm is set in the field with SW1 and kept in EEPROM.
const int STOP_DEFAULT_CM = 30;
const int STOP_MIN_CM     = 10;   // capture sanity window — a mis-capture that
const int STOP_MAX_CM     = 100;  // stored 400 cm would alarm forever

int stopCm   = STOP_DEFAULT_CM;
int redCm    = 36;   // derived: stopCm + 6 — solid red / arrow-full-up anchor
int blinkCm  = 25;   // derived: stopCm - 5 — closer than this, the dot blinks
int yellowCm = 76;   // derived: orange onset, raised only if a large stopCm
                     // would otherwise crowd the red threshold

static void applyThresholds() {
  redCm    = stopCm + 6;
  blinkCm  = stopCm - 5;
  yellowCm = (redCm + 20 > YELLOW_BASE_CM) ? redCm + 20 : YELLOW_BASE_CM;
}

// ---------------------------------------------------------- persistence -----
// 3-byte record at EEPROM address 0: { magic, stopCm, check }. The checksum is
// the PRIMARY defence, not belt-and-braces: an EEPROM write during a supply
// sag can corrupt the cell, brown-out detection is likely fused off, and with
// no ISP header the fuses cannot be changed — corruption must be detected
// because it cannot be prevented. A blank EEPROM (all 0xFF on a fresh chip)
// fails the magic and falls back to the compiled default.
const uint8_t EE_MAGIC = 0x50;   // 'P'

static void loadStopCm() {
  uint8_t rec[3];
  eeprom_read_block(rec, (const void *)0, 3);
  if (rec[0] == EE_MAGIC &&
      rec[2] == (uint8_t)(EE_MAGIC ^ rec[1] ^ 0xFF) &&
      rec[1] >= STOP_MIN_CM && rec[1] <= STOP_MAX_CM) {
    stopCm = rec[1];
  }
  applyThresholds();
}

static void saveStopCm() {
  uint8_t rec[3] = { EE_MAGIC, (uint8_t)stopCm,
                     (uint8_t)(EE_MAGIC ^ (uint8_t)stopCm ^ 0xFF) };
  eeprom_update_block(rec, (void *)0, 3);
}

// A jump bigger than this is a different target, not noise — snap to it rather
// than sliding, so the display does not sweep through green and orange on its
// way to the truth.
const int SNAP_CM = 40;

// A second vote "matches" the candidate within this much: covers a genuinely
// new static target (sensor reacquiring a parked car) plus normal jitter.
const int TREND_TOL_CM = 10;

// MAX_VALID sits at the sensor's rated limit, 140 cm past FAR_CM, so a car
// is seen (and wakes a blanked panel) well before the arrow's onset.
// NO_ECHO_CM must always sort above MAX_VALID_CM.
const int NO_ECHO_CM = 401;  // sentinel: sorts above every valid reading
const int MIN_VALID_CM = 2;
const int MAX_VALID_CM = 400;

// Must cover pulseIn's whole budget: the wait for ECHO to rise (~1 ms) plus
// the pulse itself (23.2 ms at MAX_VALID). A no-echo cycle, where the module
// holds ECHO high ~38 ms, times out and reads as NO_ECHO.
const unsigned long ECHO_TIMEOUT_US = 25000UL;

// Quiet time needed after a ping before the next one, so the previous burst has
// died away. The datasheet's blanket 60 ms is sized for the full 4 m range; the
// echo itself returns in 2d/c, so close range needs far less. Scaling with
// distance is what makes the display responsive exactly where it matters — at
// the stop point the gap is ~22 ms instead of 60 ms.
//
// GAP_MAX_MS = 40 is an EXPERIMENT (2026-07-31): the quiet time only has to
// cover the round trip to the farthest reflective surface in the garage plus
// decay, not the datasheet's blanket 4 m allowance. 40 ms lifts the far-band
// update rate from ~12.5 to ~19 Hz — right where an arriving car is fastest.
// If the far band flickers or shows ghost readings, put this back to 60.
//   30 cm -> 22 ms      (echo returns in 1.7 ms, so 20 ms of true silence)
//   60 cm -> 30 ms
//  100+ cm -> 40 ms     (the clamp; the gap runs AFTER the echo returns)
const long GAP_MAX_MS = 40;

static unsigned long pingGapFor(int d) {
  if (d < 0 || d > FAR_CM) return (unsigned long)GAP_MAX_MS;
  long gap = (long)d / 4 + 15;
  if (gap < 20) gap = 20;
  if (gap > GAP_MAX_MS) gap = GAP_MAX_MS;
  return (unsigned long)gap;
}

// --------------------------------------------------- motion / blanking -----
// The direction deadband faces RAW median jitter now that the display value
// is unsmoothed — and that jitter scales with range (~1-2% of distance), so
// a flat band sized for the stop point flapped the arrow on a car parked at
// ~2 m (field observation 2026-07-31). The working band is
// DIR_DEADBAND_CM + d/20 — about 3x the noise at every range: ~6 cm at the
// stop point, ~15 cm at 2 m. A genuine back-out at even 0.5 m/s still flips
// the arrow within ~0.3 s.
const int           DIR_DEADBAND_CM  = 5;      // base; see dirDeadbandFor()
const int           IDLE_DEADBAND_CM = 3;      // counts as "not moving" (vs idleAvg)
const unsigned long IDLE_BLANK_MS    = 10000;  // 10 s of stillness -> dark
// While blanked the MCU power-downs between pings, woken by the watchdog
// timer (~0.25 s, set by WDT prescaler bits in powerDownSleep) or a button
// press (pin change). A reading that hints at movement suspends the sleeping
// and pings again at this fast gap instead, so the snap filter gets its
// confirming sample within one loop, not a quarter-second later — that keeps
// wake-on-movement effectively instant for an arriving car.
const unsigned long IDLE_CONFIRM_MS  = 60;

// ----------------------------------------------------------- brightness -----
// Global cap: also caps panel current. At 64/255 the worst case is the orange
// state with the arrow at full extension — 26 arrow + 52 dot pixels lighting
// two channels each, roughly 0.62 A, plus the panel's ~0.26 A idle: ~0.9 A on
// paper. Measured on hardware, that frame draws no more than 0.6 A; the
// datasheet's 20 mA per channel is about 35% pessimistic. Raising this constant
// raises current roughly in proportion — full brightness would be ~1.6 A.
const uint8_t BRIGHTNESS = 64;
#define SC(v) ((uint8_t)(((uint16_t)(v) * BRIGHTNESS) / 255))

// WS2812B wire order is green, red, blue. Kept in RAM (not PROGMEM) because
// the driver's asm reads colour bytes with LD.
const uint8_t COLOUR_GREEN[3]  = { SC(255), SC(0),   SC(0) };
const uint8_t COLOUR_ORANGE[3] = { SC(150), SC(255), SC(0) };
const uint8_t COLOUR_RED[3]    = { SC(0),   SC(255), SC(0) };
const uint8_t COLOUR_BLUE[3]   = { SC(0),   SC(0),   SC(255) };  // calibration only

enum Zone : uint8_t { ZONE_GREEN, ZONE_ORANGE, ZONE_RED };

// ---------------------------------------------------------------- shapes ----
// Arrow: 7 rows, drawn as offsets from the tip row. Head widens 2-4-6-8, then
// a 2-wide shaft. Centred on the 8-wide panel.
const uint8_t ARROW_SPAN[7][2] = {
  { 3, 4 },   // tip
  { 2, 5 },
  { 1, 6 },
  { 0, 7 },   // widest part of the head
  { 3, 4 },
  { 3, 4 },   // shaft
  { 3, 4 },
};

// Dot: a solid disk in rows 25..32, one bit per column, index 0 = row 25.
// 52 lit pixels.
const uint8_t DOT_ROWS[8] = {
  0b00111100,   // row 25
  0b01111110,
  0b11111111,
  0b11111111,
  0b11111111,
  0b11111111,
  0b01111110,
  0b00111100,   // row 32
};

// Too-close alarm face (2026-07-31): the disk with two-pixel-tall startled
// eyes and a small open mouth punched out as negative space — wide-eyed
// shock rather than a scream. Keeps 46 of the disk's 52 pixels lit, so the
// alarm loses almost no brightness, and dark features on a bright disk read
// better at 8x8 than line art would. The screaming-mouth variant was tried
// first and swapped for this one same day; single-pixel eyes risk smearing
// under the diffuser, which the tall eyes avoid.
// Same bitmap-and-one-colour pipeline: zero impact on any timing path.
const uint8_t DOT_ROWS_SCARED[8] = {
  0b00111100,   // row 25
  0b01000010,   // row 26
  0b11100111,   // row 27  mouth
  0b11111111,   // row 28
  0b11011011,   // row 29  eyes, lower
  0b11011011,   // row 30  eyes, upper
  0b01111110,   // row 31
  0b00111100,   // row 32
};

// ----------------------------------------------------------------- state ----
uint8_t frame[FRAME_BYTES];
uint8_t shownFrame[FRAME_BYTES];
const uint8_t *shownColour = NULL;

int  filtered   = NO_ECHO_CM;   // latest accepted median — drives the display
int  idleAvg    = NO_ECHO_CM;   // EMA of the same readings — idle detection ONLY
int  snapCandidate = -1;        // snap-worthy reading awaiting a second vote
bool haveFilter = false;
Zone zone       = ZONE_GREEN;
bool pointUp    = true;         // approaching by default on power-up
bool tooClose   = false;        // inside BLINK_CM: the dot blinks

// Blink phase comes from millis() rather than the loop counter, because the loop
// now runs at 15-30 Hz — toggling per iteration would be a blur.
const unsigned long BLINK_HALF_MS = 250;   // 2 Hz

int           dirAnchor  = NO_ECHO_CM;
int           idleRef    = NO_ECHO_CM;
unsigned long lastMoveMs = 0;
bool          blanked    = false;

// ------------------------------------------------- button and calibration ---
// SW1 idles HIGH (the module's own 1.5 k USB pull-up on D-) and reads LOW when
// pressed. Events come out of a debounced poll that runs every 10 ms inside
// waitPoll(), so a press can never vanish into a sleep — the old delay() was
// 300 ms while blanked, longer than a typical press.
const unsigned long HOLD_MS          = 2000;   // long press: enter/exit calibration
const unsigned long CALIB_TIMEOUT_MS = 30000;  // no press in calibration -> exit

const uint8_t EV_NONE  = 0;
const uint8_t EV_SHORT = 1;   // released after 30 ms..2 s
const uint8_t EV_LONG  = 2;   // fires once at the 2 s mark, while still held

bool          btnStable    = false;  // debounced state, true = pressed
uint8_t       btnRun       = 0;      // consecutive samples disagreeing with it
unsigned long btnDownMs    = 0;
bool          btnLongFired = false;
uint8_t       btnEvent     = EV_NONE;

// The button cannot register until it has first been seen RELEASED for three
// samples after power-up. P3 is USB D-, and at boot that line is not ours
// alone: a USB host's 15 k data pull-downs (or a charger's terminations) can
// hold it low from t = 0, overpowering the ~35 k internal pull-up — which
// read as a 2 s hold and dropped the device into calibration mode on
// power-up, no button involved (field incident 2026-07-31). A genuine
// calibration press always happens after boot, so arming costs nothing.
bool    btnArmed  = false;
uint8_t btnArmRun = 0;

bool          calibMode    = false;
unsigned long calibEnterMs = 0;

// One 10 ms poll step. A state change is accepted after 3 consecutive
// disagreeing samples (30 ms debounce; there is no hardware debounce).
static void pollButton() {
  const bool raw = (digitalRead(BUTTON_PIN) == LOW);
  if (!btnArmed) {                    // ignore everything until first release
    if (!raw) {
      if (++btnArmRun >= 3) btnArmed = true;
    } else {
      btnArmRun = 0;
    }
    return;
  }
  if (raw != btnStable) {
    if (++btnRun >= 3) {
      btnRun    = 0;
      btnStable = raw;
      if (btnStable) {                  // press begins
        btnDownMs    = millis();
        btnLongFired = false;
        lastMoveMs   = millis();        // any press wakes the panel
        blanked      = false;
      } else if (!btnLongFired) {       // released before the long threshold
        btnEvent = EV_SHORT;
      }
    }
  } else {
    btnRun = 0;
  }
  if (btnStable && !btnLongFired && (millis() - btnDownMs) >= HOLD_MS) {
    btnLongFired = true;                // once per hold — release emits nothing
    btnEvent     = EV_LONG;
  }
}

// Drop-in replacement for delay() in the main loop, polling SW1 as it waits.
static void waitPoll(unsigned long ms) {
  while (ms) {
    const unsigned long step = (ms < 10) ? ms : 10;
    delay(step);
    pollButton();
    ms -= step;
  }
}

// ------------------------------------------------------ low-power idle ------
// Wake-only stubs. Both interrupts exist purely to end sleep_cpu(); all real
// work happens back in the main loop. They are enabled only for the duration
// of the sleep, so they cannot land inside a frame push (interrupts are off
// there anyway) and the polled button design is otherwise unchanged.
ISR(WDT_vect)    {}
ISR(PCINT0_vect) {}

// Power-down sleep, ended by the watchdog interrupt after ~0.25 s or
// immediately by an edge on SW1. Power-down stops the timers, so millis() does not advance
// while asleep — acceptable, because everything the blanked state times
// (blink, calibration timeout, the 10 s blank countdown itself) is inactive
// while blanked, and lastMoveMs is re-stamped on wake-by-movement.
//
// The WDT is used in interrupt-only mode and disabled again before returning:
// left enabled with WDIE clear, its next timeout would RESET the chip — and
// per the micronucleus caveat in the docs, a watchdog reset on these boards
// risks a reset loop. The MCUSR/WDCE dance is the datasheet's required timed
// sequence, not decoration.
static void powerDownSleep() {
  GIFR  = _BV(PCIF);                        // clear any stale pin-change flag
  PCMSK = _BV(PCINT3);                      // SW1 is the only wake pin
  GIMSK |= _BV(PCIE);

  cli();
  wdt_reset();
  MCUSR &= ~_BV(WDRF);
  WDTCR = _BV(WDCE) | _BV(WDE);
  WDTCR = _BV(WDIE) | _BV(WDP2);              // interrupt-only, ~0.25 s
  set_sleep_mode(SLEEP_MODE_PWR_DOWN);
  sleep_enable();
  sei();
  sleep_cpu();
  sleep_disable();

  cli();
  wdt_reset();
  MCUSR &= ~_BV(WDRF);
  WDTCR = _BV(WDCE) | _BV(WDE);
  WDTCR = 0;                                  // watchdog fully off again
  sei();

  GIMSK &= ~_BV(PCIE);
  pollButton();                               // start debouncing a wake press
}

// ------------------------------------------------------------ geometry ------
// x: 0 = left..7 = right, y: 0 = bottom..31 = top. Serpentine rows of 8,
// pixel 0 bottom-left, measured with firmware/ws2812_layout_test.
static uint16_t xyToIndex(uint8_t x, uint8_t y) {
  return (y & 1) ? ((uint16_t)y * 8 + (7 - x))
                 : ((uint16_t)y * 8 + x);
}

static void setPixelBit(uint16_t index) {
  frame[index >> 3] |= (uint8_t)(1 << (index & 7));
}

// An 8x8 bitmap with its bottom row at firstY. The proximity dot lives at
// the top (firstY = 24) — a solid disk normally, the scared face in the
// too-close alarm; calibration mode shows the plain disk at the bottom
// (firstY = 0), a block nothing else ever lights.
static void draw8x8(uint8_t firstY, const uint8_t *rows) {
  for (uint8_t i = 0; i < 8; i++) {
    const uint8_t mask = rows[i];
    for (uint8_t x = 0; x < 8; x++) {
      if (mask & (uint8_t)(1 << x)) setPixelBit(xyToIndex(x, firstY + i));
    }
  }
}

static void drawDisk(uint8_t firstY) { draw8x8(firstY, DOT_ROWS); }

static void drawDot(bool scared) {
  draw8x8(DOT_FIRST_Y, scared ? DOT_ROWS_SCARED : DOT_ROWS);
}

// tipRow is 1-based; 0 means "no arrow". Clipped to rows 1..24 either way up,
// so a downward arrow at the top has its body truncated rather than running
// into the dot.
static void drawArrow(uint8_t tipRow, bool up) {
  if (tipRow == 0) return;
  for (uint8_t off = 0; off < 7; off++) {
    const int row = up ? (int)tipRow - off : (int)tipRow + off;
    if (row < 1 || row > ARROW_TOP_ROW) continue;
    for (uint8_t x = ARROW_SPAN[off][0]; x <= ARROW_SPAN[off][1]; x++) {
      setPixelBit(xyToIndex(x, (uint8_t)(row - 1)));
    }
  }
}

// ------------------------------------------------------------- sensing ------
// One ping. Returns centimetres, or NO_ECHO_CM when nothing came back.
// Integer division by 58 deliberately, to keep AVR floating-point math out of
// the 6586 bytes of flash we have.
static int pingOnce() {
  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);

  const unsigned long us = pulseIn(ECHO_PIN, HIGH, ECHO_TIMEOUT_US);
  if (us == 0) return NO_ECHO_CM;

  const int cm = (int)(us / 58UL);
  if (cm < MIN_VALID_CM || cm > MAX_VALID_CM) return NO_ECHO_CM;
  return cm;
}

static int median3(int a, int b, int c) {
  int t;
  if (a > b) { t = a; a = b; b = t; }
  if (b > c) { t = b; b = c; c = t; }
  if (a > b) { t = a; a = b; b = t; }
  return b;
}

// Rolling median over a 3-sample sliding window: one new ping per loop, median
// of the last three. Same single-outlier rejection as taking three fresh pings
// each time, but a new answer every ping instead of every third — the update
// rate goes from ~4.4 Hz to 15-30 Hz depending on range.
int     window[3];
uint8_t windowFill = 0;
uint8_t windowNext = 0;

static int nextSample() {
  window[windowNext] = pingOnce();
  windowNext = (uint8_t)((windowNext + 1) % 3);
  if (windowFill < 3) windowFill++;

  // Take the median over the VALID readings only. Dropouts are common at range,
  // and feeding the NO_ECHO sentinel into the median lets one failed ping veto
  // two good ones — which wiped out the whole green band in the first version.
  int     valid[3];
  uint8_t n = 0;
  for (uint8_t i = 0; i < windowFill; i++) {
    if (window[i] != NO_ECHO_CM) valid[n++] = window[i];
  }

  if (n == 0) return NO_ECHO_CM;         // genuinely nothing in range
  if (n == 1) return valid[0];
  // With two, take the nearer: for a parking aid, under-reporting the distance
  // is the safe direction to be wrong in.
  if (n == 2) return (valid[0] < valid[1]) ? valid[0] : valid[1];
  return median3(valid[0], valid[1], valid[2]);
}

// The display follows the measurements DIRECTLY — no smoothing on the value
// that drives the tip, colours or blink. An EMA of the same readings is kept
// separately (idleAvg) for exactly one job: deciding the car is *still*, so
// the 10 s blanking timer is not endlessly re-armed by ±2-3 cm of raw jitter.
// Smoothing the display itself was the original design and was reverted
// (2026-07-31): at driving speed the ¼-per-update convergence lagged the car
// by 20-30 cm — several arrow rows, with colour changes 150-250 ms late.
static void updateFilter(int measured) {
  if (!haveFilter) {
    filtered   = measured;
    idleAvg    = measured;
    haveFilter = true;
    dirAnchor  = measured;
    idleRef    = measured;
    lastMoveMs = millis();
    return;
  }
  // Appearing, disappearing, or a jump past SNAP_CM: accept only with a
  // second CONSISTENT vote. Dropouts crowd the 3-sample window exactly when
  // the car is far away, and the median over one valid reading is a single
  // vote — so a lone spurious echo (multipath, HVAC, another vehicle's
  // sensor) would otherwise repaint the panel for a frame and flip the arrow.
  //
  // Trend-confirm (2026-07-31). The first rule demanded the second reading
  // land within SNAP_CM of the candidate — which a fast car fails: above
  // ~40 cm per sample, consecutive readings never "agree", the candidate was
  // replaced every ping, and the display froze at its last slow value while
  // the car drove through whole colour bands. The second vote now confirms
  // by consistency instead: it must CONTINUE in the candidate's direction (a
  // real approach or retreat keeps going) or match it within TREND_TOL_CM (a
  // genuinely new static target). A lone spurious echo still dies — it never
  // gets a consistent successor. Acceptance lands on the NEWEST reading, and
  // costs one extra ping at any speed.
  const int delta = measured - filtered;
  if (measured == NO_ECHO_CM || filtered == NO_ECHO_CM ||
      delta > SNAP_CM || delta < -SNAP_CM) {
    if (snapCandidate >= 0) {
      const int  toCand     = measured - snapCandidate;
      const bool jumpNearer = snapCandidate < filtered;
      const bool consistent =
          (toCand <= TREND_TOL_CM && toCand >= -TREND_TOL_CM) ||
          (jumpNearer ? (toCand < 0) : (toCand > 0));
      if (consistent) {
        filtered      = measured;
        idleAvg       = measured;   // a confirmed jump is movement by definition
        snapCandidate = -1;
        return;
      }
    }
    snapCandidate = measured;       // hold filtered until a consistent vote
    return;
  }
  snapCandidate = -1;

  filtered = measured;            // the display acts on this immediately

  // Idle-detection EMA only. Integer division truncates, so nudge by one when
  // the quotient rounds away — otherwise it stalls a few cm short.
  const int drift = measured - idleAvg;
  int step = drift / 4;
  if (step == 0 && drift != 0) step = (drift > 0) ? 1 : -1;
  idleAvg += step;
}

// ------------------------------------------------------- state machine ------
// Hysteresis is applied on the way out of a zone only, so a car hovering on a
// boundary settles instead of flickering. A snap can cross two zones in one
// update (a car appearing already in the red band), so step the machine up to
// twice — the longest possible chain — and the first frame drawn after a snap
// already wears the right colour.
static void updateZone() {
  for (uint8_t pass = 0; pass < 2; pass++) {
    const Zone before = zone;
    switch (zone) {
      case ZONE_GREEN:
        if (filtered <= yellowCm) zone = ZONE_ORANGE;
        break;
      case ZONE_ORANGE:
        if (filtered <= redCm) zone = ZONE_RED;
        else if (filtered > yellowCm + HYST_CM) zone = ZONE_GREEN;
        break;
      case ZONE_RED:
        if (filtered > redCm + HYST_CM) zone = ZONE_ORANGE;
        break;
    }
    if (zone == before) break;
  }
}

// Sub-state of the red zone: closer than BLINK_CM means back out. Its own
// hysteresis, narrower than the zone's, so it stays inside the red band.
static void updateTooClose() {
  if (!tooClose) {
    if (filtered <= blinkCm) tooClose = true;
  } else {
    if (filtered > blinkCm + BLINK_HYST) tooClose = false;
  }
}

// Range-scaled: see the DIR_DEADBAND_CM comment.
static int dirDeadbandFor(int d) {
  if (d < 0 || d > FAR_CM) d = FAR_CM;
  return DIR_DEADBAND_CM + d / 20;
}

static void updateDirection() {
  const int band = dirDeadbandFor(dirAnchor);
  if (filtered <= dirAnchor - band) {
    pointUp   = true;            // closing in
    dirAnchor = filtered;
  } else if (filtered >= dirAnchor + band) {
    pointUp   = false;           // backing out
    dirAnchor = filtered;
  }
  // Inside the deadband the last direction is held.
}

// Reads idleAvg, not filtered: stillness detection needs the smoothed value,
// or raw ±2-3 cm jitter against the 3 cm deadband would keep re-arming the
// blank timer and the panel would rarely go dark.
static void updateIdle() {
  const int drift = idleAvg - idleRef;
  if (drift > IDLE_DEADBAND_CM || drift < -IDLE_DEADBAND_CM) {
    idleRef    = idleAvg;
    lastMoveMs = millis();
    blanked    = false;
  } else if (!calibMode && !blanked && (millis() - lastMoveMs) > IDLE_BLANK_MS) {
    // Blanking is suspended in calibration mode — the panel must stay visible
    // during the very procedure that needs it.
    blanked = true;
  }
}

// Piecewise linear, one segment per band, so the anchor points land exactly:
// FAR_CM (260) -> row 1, ENTRY_CM (235) -> row 7 (fully formed),
// 76 cm -> row 16, RED_CM (36 cm) -> row 24. 0 means no arrow.
//
// The first segment is the entrance. At tip = 1 only two pixels of the arrow
// exist — the rest is clipped below the panel — and the original single-segment
// mapping left it partial for the first 74 cm of approach, so from the driver's
// seat the arrow "appeared" far later than specified. Compressing the grow-in
// into the first 25 cm keeps the rises-from-the-bottom entrance but has the
// full 26-pixel arrow on screen by ENTRY_CM (~7.7 ft).
//
// The tip tops out exactly as the dot turns red, so "arrow fully up" and "stop
// here" arrive together.
static uint8_t tipForDistance(int d) {
  if (d > FAR_CM) return 0;
  if (d <= redCm) return 24;
  if (d >= ENTRY_CM) {
    return (uint8_t)(1 + ((long)(FAR_CM - d) * 6) / (FAR_CM - ENTRY_CM));
  }
  if (d >= yellowCm) {
    return (uint8_t)(7 + ((long)(ENTRY_CM - d) * 9) / (ENTRY_CM - yellowCm));
  }
  return (uint8_t)(16 + ((long)(yellowCm - d) * 8) / (yellowCm - redCm));
}

static const uint8_t *colourForZone() {
  switch (zone) {
    case ZONE_RED:    return COLOUR_RED;
    case ZONE_ORANGE: return COLOUR_ORANGE;
    default:          return COLOUR_GREEN;
  }
}

// --------------------------------------------------------------- output -----
// Pixels hold their last value, so only push a frame when something changed.
static bool frameChanged(const uint8_t *colour) {
  if (colour != shownColour) return true;
  for (uint8_t i = 0; i < FRAME_BYTES; i++) {
    if (frame[i] != shownFrame[i]) return true;
  }
  return false;
}

// How long the last pushFrame spent streaming, rounded DOWN so the gap
// deduction below never claims more quiet time than was really used.
// Full frame: 256 px x 24 bits x 1.212 us = 7.45 ms. Truncated: 5.58 ms.
const uint8_t PAINT_FULL_MS = 7;
const uint8_t PAINT_PART_MS = 5;
const uint8_t DOT_FIRST_BYTE = 24;   // pixels 192.. = bytes 24..31 = the dot
uint8_t lastPaintMs = 0;             // 0 when the loop pushed nothing

// Truncated painting means a pixel corrupted by a one-off stream glitch (a
// supply step or DIN noise slipping the bit phase — seen in the field
// 2026-07-31 as a lone blue pixel, i.e. a green byte landed in a blue slot)
// can PERSIST in the never-repainted dot region instead of self-healing on
// the next frame. So at least once a second the full 256 pixels are
// streamed, bounding any glitch's lifetime at ~1 s. One extra 7.45 ms paint
// per second, hidden inside the reverb gap.
const unsigned long FULL_REFRESH_MS = 1000;
unsigned long lastFullPaintMs = 0;

// A WS2812B chain latches whatever it received; pixels given NO data keep
// showing their previous frame. The dot sits at the END of the chain (pixels
// 192-255), so when only the arrow moved — same colour, identical dot bytes —
// we stream just the first 192 pixels and stop. The dot holds itself. That
// trims the paint (and its interrupts-off blackout) from 7.45 ms to 5.58 ms
// on the most common frame of all: the arrow tracking a moving car.
static void pushFrame(const uint8_t *colour) {
  uint16_t px = PIXEL_COUNT;
  if (colour == shownColour &&
      (millis() - lastFullPaintMs) < FULL_REFRESH_MS) {
    bool dotSame = true;
    for (uint8_t i = DOT_FIRST_BYTE; i < FRAME_BYTES; i++) {
      if (frame[i] != shownFrame[i]) { dotSame = false; break; }
    }
    if (dotSame) px = (uint16_t)DOT_FIRST_BYTE * 8;
  }
  ws2812StreamBitmap(frame, px, colour, PIXEL_PIN);
  for (uint8_t i = 0; i < FRAME_BYTES; i++) shownFrame[i] = frame[i];
  shownColour = colour;
  if (px == PIXEL_COUNT) lastFullPaintMs = millis();
  lastPaintMs = (px == PIXEL_COUNT) ? PAINT_FULL_MS : PAINT_PART_MS;
}

// ---------------------------------------------------- calibration actions ---
// Feedback: flash the bottom disk — the calibration indicator itself — n
// times. Blocking is fine here; nothing else needs servicing during a
// sub-second confirmation flash.
static void flashBottomDisk(const uint8_t *colour, uint8_t n) {
  for (uint8_t k = 0; k < n; k++) {
    for (uint8_t i = 0; i < FRAME_BYTES; i++) frame[i] = 0;
    drawDisk(0);
    pushFrame(colour);
    delay(150);
    for (uint8_t i = 0; i < FRAME_BYTES; i++) frame[i] = 0;
    pushFrame(colour);
    delay(150);
  }
}

static void tryCapture() {
  if (haveFilter && filtered >= STOP_MIN_CM && filtered <= STOP_MAX_CM) {
    stopCm = filtered;
    applyThresholds();
    saveStopCm();
    flashBottomDisk(COLOUR_BLUE, 3);   // saved
    calibMode = false;
  } else {
    // No echo, or outside the sane window: keep the old value. A mis-capture
    // that stored 400 cm would leave the device alarming forever, with no way
    // back but a reflash — this check matters more than it looks.
    flashBottomDisk(COLOUR_RED, 3);    // rejected
    calibEnterMs = millis();           // restart the 30 s window, stay in mode
  }
}

// ----------------------------------------------------------------- setup ----
void setup() {
  pinMode(PIXEL_PIN, OUTPUT);
  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);
  pinMode(BUTTON_PIN, INPUT_PULLUP);   // belt-and-braces: the external 1.5 k
                                       // USB pull-up on D- dominates anyway
  digitalWrite(BUTTON_PIN, HIGH);      // and assert PORTB3 = 1 explicitly —
                                       // redundant after INPUT_PULLUP, kept as
                                       // a visible guarantee (requested after
                                       // the boot-calibration incident below)
  digitalWrite(PIXEL_PIN, LOW);
  digitalWrite(TRIG_PIN, LOW);

  ADCSRA &= ~_BV(ADEN);   // ADC is never used; the core leaves it enabled,
                          // which costs ~0.2 mA around the clock

  loadStopCm();   // calibrated stop distance, or the compiled default

  // Blank the panel explicitly: it powers up in an undefined state.
  for (uint8_t i = 0; i < FRAME_BYTES; i++) frame[i] = 0;
  pushFrame(COLOUR_GREEN);

  delay(60);
}

void loop() {
  const uint8_t ev = btnEvent;
  btnEvent = EV_NONE;
  if (!calibMode) {
    if (ev == EV_LONG) {               // enter calibration
      calibMode    = true;
      calibEnterMs = millis();
    }
  } else {
    if (ev == EV_LONG) {               // deliberate escape, nothing changed
      calibMode = false;
    } else if (ev == EV_SHORT) {
      tryCapture();
    } else if (millis() - calibEnterMs > CALIB_TIMEOUT_MS) {
      calibMode = false;               // walked away, nothing changed
    }
  }

  const int sample = nextSample();
  updateFilter(sample);
  updateZone();
  updateTooClose();
  updateDirection();
  updateIdle();

  lastPaintMs = 0;   // set again by pushFrame if this loop paints

  for (uint8_t i = 0; i < FRAME_BYTES; i++) frame[i] = 0;

  const uint8_t *colour = COLOUR_GREEN;
  if (calibMode) {
    // A blue disk in the BOTTOM 8x8: blue appears nowhere else and nothing
    // ever lights the bottom block in normal operation, so the mode is doubly
    // unmistakable — and 52 pixels on one channel draw only ~0.1 A. Ranging
    // continues underneath; the capture uses the live filtered distance.
    drawDisk(0);
    colour = COLOUR_BLUE;
  } else if (!blanked) {
    // Only the dot blinks; the arrow stays lit so the direction cue survives.
    // In the alarm state the dot is the scared face rather than the disk.
    const bool dotVisible =
        !tooClose || (((millis() / BLINK_HALF_MS) & 1) == 0);
    if (dotVisible) drawDot(tooClose);
    drawArrow(tipForDistance(filtered), pointUp);
    colour = colourForZone();
  }

  // Push on change, but also once per FULL_REFRESH_MS while lit even when
  // nothing changed — a static picture never repaints, so without this a
  // latched glitch on a parked-car display would survive until blanking.
  if (frameChanged(colour) ||
      (!blanked && (millis() - lastFullPaintMs) >= FULL_REFRESH_MS)) {
    pushFrame(colour);
  }

  if (blanked) {
    // Sleep between idle pings — unless something needs a quick second look:
    // a snap candidate (a reading that hints the scene changed) gets its
    // confirming ping at the fast gap, and a button seen mid-press keeps the
    // 10 ms polling alive so the debounce can finish instead of stretching
    // across sleep cycles. NO_ECHO candidates don't count: an empty
    // garage alternates between "no echo" and "no candidate" forever, and
    // must not keep the MCU awake.
    const bool btnActive = btnStable || (digitalRead(BUTTON_PIN) == LOW);
    if (btnActive || (snapCandidate >= 0 && snapCandidate != NO_ECHO_CM)) {
      waitPoll(IDLE_CONFIRM_MS);
    } else {
      powerDownSleep();
    }
  } else {
    // The reverb clock starts when the echo dies, and processing + painting
    // are acoustically silent — so the paint's known duration is deducted
    // from the gap instead of being served on top of it (the paint always
    // fits: 7 ms against a 20 ms gap floor). The gap is keyed to the NEARER
    // of the newest reading and the displayed value, so a display still
    // catching up never slows down the very pings that let it catch up.
    const int gapRef = (sample < filtered) ? sample : filtered;
    const unsigned long gap = pingGapFor(gapRef);
    waitPoll((gap > lastPaintMs) ? gap - lastPaintMs : 0);
  }
}
