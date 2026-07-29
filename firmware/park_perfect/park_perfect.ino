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
 *   P3 (SW1) is not used in v1; P4 stays reserved for USB D+
 *
 * Behaviour summary:
 *   > 260 cm         green dot, no arrow
 *   260 -> 76 cm     green, arrow tip climbing row 1 -> 16
 *   76 -> 36 cm      orange, arrow tip climbing row 16 -> 24
 *   36 -> 26 cm      red, tip held at row 24 — 14 to 10 in, the "stop here" band
 *   <= 25 cm (10 in) red, and the dot BLINKS: too close, back out
 *   Backing out reverses the tip and flips the arrow to point downward.
 *   No change for 10 s blanks the panel; any movement wakes it.
 *
 * Board:  ATtiny85 "Digispark" style module (USB, micronucleus bootloader)
 * Core:   ATTinyCore -> "ATtiny85 (Micronucleus / DigiSpark)"
 */

#include "ws2812_stream.h"

// ----------------------------------------------------------------- pins -----
const uint8_t PIXEL_PIN = 0;    // PB0 -> WS2812B DIN
const uint8_t TRIG_PIN  = 1;    // PB1 -> HC-SR04 TRIG
const uint8_t ECHO_PIN  = 2;    // PB2 -> HC-SR04 ECHO

// ------------------------------------------------------- panel geometry -----
const uint16_t PIXEL_COUNT      = 256;
const uint8_t  FRAME_BYTES      = PIXEL_COUNT / 8;   // 1 bit per pixel = 32
const uint8_t  ARROW_TOP_ROW    = 24;                // rows 1..24 = arrow zone
const uint8_t  DOT_FIRST_Y      = 24;                // row 25, 0-indexed

// -------------------------------------------------- distance thresholds -----
const int FAR_CM    = 260;   // ~8.5 ft: arrow appears at or below this
const int YELLOW_CM = 76;    // ~2.5 ft: dot turns orange, tip at row 16
const int RED_CM    = 36;    // 14 in:   dot turns solid red, tip at row 24
const int HYST_CM   = 4;     // hysteresis either side of a colour boundary

// Steady red from 14 in down to 10 in is the "stop here" band; below 10 in the
// dot blinks to say back out. A 10 cm steady band, rather than the 3 cm this
// started with, so there is a comfortable target to stop in.
const int BLINK_CM   = 25;   // 10 in
const int BLINK_HYST = 3;

// A jump bigger than this is a different target, not noise — snap to it rather
// than sliding, so the display does not sweep through green and orange on its
// way to the truth.
const int SNAP_CM = 40;

const int NO_ECHO_CM = 401;  // sentinel: sorts above every valid reading
const int MIN_VALID_CM = 2;
const int MAX_VALID_CM = 400;

const unsigned long ECHO_TIMEOUT_US = 25000UL;  // ~4.3 m

// Quiet time needed after a ping before the next one, so the previous burst has
// died away. The datasheet's blanket 60 ms is sized for the full 4 m range; the
// echo itself returns in 2d/c, so close range needs far less. Scaling with
// distance is what makes the display responsive exactly where it matters — at
// the stop point the gap is ~22 ms instead of 60 ms.
//   30 cm -> 22 ms      (echo returns in 1.7 ms, so 20 ms of true silence)
//   60 cm -> 30 ms
//  150 cm -> 52 ms
//  260 cm -> 60 ms
static unsigned long pingGapFor(int d) {
  if (d < 0 || d > FAR_CM) return 60;
  long gap = (long)d / 4 + 15;
  if (gap < 20) gap = 20;
  if (gap > 60) gap = 60;
  return (unsigned long)gap;
}

// --------------------------------------------------- motion / blanking -----
const int           DIR_DEADBAND_CM  = 3;      // before the arrow flips
const int           IDLE_DEADBAND_CM = 3;      // counts as "not moving"
const unsigned long IDLE_BLANK_MS    = 10000;  // 10 s of stillness -> dark
const unsigned long IDLE_PING_MS     = 300;    // slower ranging while blanked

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

// ----------------------------------------------------------------- state ----
uint8_t frame[FRAME_BYTES];
uint8_t shownFrame[FRAME_BYTES];
const uint8_t *shownColour = NULL;

int  filtered   = NO_ECHO_CM;   // EMA of the median readings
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

static void drawDot() {
  for (uint8_t i = 0; i < 8; i++) {
    const uint8_t mask = DOT_ROWS[i];
    for (uint8_t x = 0; x < 8; x++) {
      if (mask & (uint8_t)(1 << x)) setPixelBit(xyToIndex(x, DOT_FIRST_Y + i));
    }
  }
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

// Exponential moving average. Integer division truncates, so nudge by one when
// the quotient rounds away — otherwise it stalls a few cm short of the target.
static void updateFilter(int measured) {
  if (!haveFilter) {
    filtered   = measured;
    haveFilter = true;
    dirAnchor  = measured;
    idleRef    = measured;
    lastMoveMs = millis();
    return;
  }
  // Appearing, disappearing, or a large jump: snap. Sliding across a gap that
  // big would parade the display through zones the car was never in.
  //
  // But never on one reading alone. Dropouts crowd the 3-sample window exactly
  // when the car is far away, and the median over one valid reading is a single
  // vote — so a lone spurious echo (multipath, HVAC, another vehicle's sensor)
  // would otherwise repaint the panel for a frame and flip the arrow. A
  // snap-worthy reading is held as a candidate; the snap fires only when the
  // next reading agrees with it within SNAP_CM. Genuine appearance costs one
  // extra ping (20-60 ms), invisible at walking speed.
  const int delta = measured - filtered;
  if (measured == NO_ECHO_CM || filtered == NO_ECHO_CM ||
      delta > SNAP_CM || delta < -SNAP_CM) {
    const int agree = measured - snapCandidate;
    if (snapCandidate >= 0 && agree <= SNAP_CM && agree >= -SNAP_CM) {
      filtered      = measured;
      snapCandidate = -1;
    } else {
      snapCandidate = measured;   // hold filtered until a second vote agrees
    }
    return;
  }
  snapCandidate = -1;

  int step = delta / 4;
  if (step == 0 && delta != 0) step = (delta > 0) ? 1 : -1;
  filtered += step;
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
        if (filtered <= YELLOW_CM) zone = ZONE_ORANGE;
        break;
      case ZONE_ORANGE:
        if (filtered <= RED_CM) zone = ZONE_RED;
        else if (filtered > YELLOW_CM + HYST_CM) zone = ZONE_GREEN;
        break;
      case ZONE_RED:
        if (filtered > RED_CM + HYST_CM) zone = ZONE_ORANGE;
        break;
    }
    if (zone == before) break;
  }
}

// Sub-state of the red zone: closer than BLINK_CM means back out. Its own
// hysteresis, narrower than the zone's, so it stays inside the red band.
static void updateTooClose() {
  if (!tooClose) {
    if (filtered <= BLINK_CM) tooClose = true;
  } else {
    if (filtered > BLINK_CM + BLINK_HYST) tooClose = false;
  }
}

static void updateDirection() {
  if (filtered <= dirAnchor - DIR_DEADBAND_CM) {
    pointUp   = true;            // closing in
    dirAnchor = filtered;
  } else if (filtered >= dirAnchor + DIR_DEADBAND_CM) {
    pointUp   = false;           // backing out
    dirAnchor = filtered;
  }
  // Inside the deadband the last direction is held.
}

static void updateIdle() {
  const int drift = filtered - idleRef;
  if (drift > IDLE_DEADBAND_CM || drift < -IDLE_DEADBAND_CM) {
    idleRef    = filtered;
    lastMoveMs = millis();
    blanked    = false;
  } else if (!blanked && (millis() - lastMoveMs) > IDLE_BLANK_MS) {
    blanked = true;
  }
}

// Piecewise linear, so the three anchor points land exactly:
// 260 cm -> row 1, 76 cm -> row 16, RED_CM (36 cm) -> row 24. 0 means no arrow.
// The tip tops out exactly as the dot turns red, so "arrow fully up" and "stop
// here" arrive together.
static uint8_t tipForDistance(int d) {
  if (d > FAR_CM) return 0;
  if (d <= RED_CM) return 24;
  if (d >= YELLOW_CM) {
    return (uint8_t)(1 + ((long)(FAR_CM - d) * 15) / (FAR_CM - YELLOW_CM));
  }
  return (uint8_t)(16 + ((long)(YELLOW_CM - d) * 8) / (YELLOW_CM - RED_CM));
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

static void pushFrame(const uint8_t *colour) {
  ws2812StreamBitmap(frame, PIXEL_COUNT, colour, PIXEL_PIN);
  for (uint8_t i = 0; i < FRAME_BYTES; i++) shownFrame[i] = frame[i];
  shownColour = colour;
}

// ----------------------------------------------------------------- setup ----
void setup() {
  pinMode(PIXEL_PIN, OUTPUT);
  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);
  digitalWrite(PIXEL_PIN, LOW);
  digitalWrite(TRIG_PIN, LOW);

  // Blank the panel explicitly: it powers up in an undefined state.
  for (uint8_t i = 0; i < FRAME_BYTES; i++) frame[i] = 0;
  pushFrame(COLOUR_GREEN);

  delay(60);
}

void loop() {
  updateFilter(nextSample());
  updateZone();
  updateTooClose();
  updateDirection();
  updateIdle();

  for (uint8_t i = 0; i < FRAME_BYTES; i++) frame[i] = 0;

  const uint8_t *colour = COLOUR_GREEN;
  if (!blanked) {
    // Only the dot blinks; the arrow stays lit so the direction cue survives.
    const bool dotVisible =
        !tooClose || (((millis() / BLINK_HALF_MS) & 1) == 0);
    if (dotVisible) drawDot();
    drawArrow(tipForDistance(filtered), pointUp);
    colour = colourForZone();
  }

  if (frameChanged(colour)) pushFrame(colour);

  delay(blanked ? IDLE_PING_MS : pingGapFor(filtered));
}
