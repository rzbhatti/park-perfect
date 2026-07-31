# Hardware

Bill of materials is in [requirements.md](requirements.md). This document covers
the wiring, the reasoning behind the pin assignments, and the power budget.

![Circuit diagram](images/circuit.png)

Regenerate the diagram after editing `hardware/schematic-draw.py`:

```bash
python3 hardware/schematic-draw.py     # writes docs/images/circuit.{svg,png}
```

## I/O pin map

| Board pin | ATtiny85 | Chip pin | Net | Direction |
| --- | --- | --- | --- | --- |
| **P0** | PB0 | 5 | WS2812B `DIN`, via 330 Ω | output |
| **P1** | PB1 | 6 | HC-SR04 `TRIG` | output |
| **P2** | PB2 | 7 | HC-SR04 `ECHO` | input |
| **P3** | PB3 | 2 | SW1 push button to GND | input |
| **P4** | PB4 | 3 | *reserved — no connect* | — |
| **P5** | PB5 | 1 | power-on-reset RC (10 kΩ / 100 nF) | RESET |

Every usable pin is spoken for. This board has six, of which P5 is RESET and P4
is held in reserve, leaving exactly four for the four signals the design needs.
Any future input has to share a pin or move to a bigger microcontroller.

## Why the pins are assigned this way

Three of these assignments look arbitrary and are not. Getting them wrong
produces hardware that half-works, which is worse than hardware that fails.

### P3 and P4 are the USB data lines

On a Digispark, **PB3 is USB D− and PB4 is USB D+**. Each has a 68 Ω series
resistor to the connector and a 3.6 V zener to ground; D− additionally carries
the 1.5 kΩ pull-up that low-speed USB requires.

That has consequences:

- **P4 is left unconnected.** Its zener clamps any 5 V input to about 3.6 V,
  which is a marginal logic HIGH, and driving the line breaks USB outright.
- **Nothing on P3 or P4 may drive a load while USB is enumerating.**

### The push button works on P3 *because* it is D−

P3's 1.5 kΩ pull-up to +5 V is already there for USB. A normally-open switch to
ground therefore idles HIGH and reads LOW when pressed, with **no external
resistor needed** — *when the board is powered over USB*. The zener holds the
idle level near 3.6 V, comfortably above the ATtiny's 3.0 V HIGH threshold at
5 V VCC. Enabling `INPUT_PULLUP` as well does no harm; the external 1.5 kΩ
dominates, and a press draws about 3.3 mA.

**The 1.5 kΩ is VBUS-referenced — powering from the 5 V pin needs one extra
resistor (found the hard way, 2026-07-31).** On this board the 1.5 kΩ pull-up
goes to the USB connector's VBUS rail, not the 5 V rail. Power the board
through its 5 V pin with the USB-C port open and that rail is dead: the
"pull-up" becomes a leakage path that drags P3 down against the ATtiny's weak
~35 kΩ internal pull-up. Measured on hardware: **P3 idles at 2.8 V — below
the 3.0 V HIGH threshold** — so the firmware reads a permanently pressed
button. (The first symptom was the device booting itself into calibration
mode; firmware now refuses to register the button until it has first been
seen released, so the failure mode is an inert button rather than phantom
calibration.) The fix: **a 10 kΩ pull-up from P3 to the 5 V rail.** Against
the measured ~45 kΩ drag it lifts the idle level to ~4.2 V (≥3.9 V across the
internal pull-up's tolerance range), a press still reads 0 V, and it is
upload-safe — during USB flashing it merely parallels the 1.5 kΩ to ~1.3 kΩ,
still a valid low-speed pull-up. Powering the board through the USB-C
connector instead also works and needs no parts; the 10 kΩ was chosen to keep
the 5 V-pin wiring.

Two rules follow:

- **Never hold the button down while uploading, or during the first ~5 s after
  power-up.** Pulling D− low blocks USB enumeration and the bootloader will not
  be found. Worth a note inside the enclosure.
- Debounce in firmware (~20 ms). There is no hardware debounce.

### TRIG on P1, ECHO on P2 — not the other way round

The Digispark's on-board LED, with its 1 kΩ resistor to ground, is hard-wired to
**P1**. That single fact decides the assignment.

Putting **TRIG** on P1 works well. TRIG is an MCU output, so the firmware owns
the pin and can light the LED deliberately — which is what the `hcsr04_test`
bring-up sketch does to report distance with no extra parts.

Putting **ECHO** on P1 does not work. The HC-SR04's ECHO output actively holds
its line LOW between measurements, so any attempt to drive P1 HIGH for the LED
puts the ATtiny's high-side driver in contention with the sensor's low-side
driver at roughly **30–50 mA** — past the ATtiny's 40 mA per-pin limit. Adding a
series resistor to limit that current does not rescue it either: the resistor
forms a divider with the LED's own 1 kΩ and drags a valid HIGH down toward the
3.0 V threshold.

One cost of the chosen arrangement: holding TRIG high re-triggers the sensor, so
the LED-blinking bring-up sketch fires extra ultrasonic bursts. Harmless, since
nothing reads them — but the firmware must leave TRIG low for the sensor's
settling time before each real measurement.

### P5 stays RESET

Using P5 as a GPIO requires burning the `RSTDISBL` fuse, which **permanently
ends USB re-flashing** — every future update would need an ISP programmer. It
carries the power-on-reset RC instead, and the board option *Reset Pin* must be
left at *Reset*.

## The panel

An 8×32 WS2812B matrix, mounted **portrait**: 8 wide, 32 tall.

The pixel order was measured rather than assumed, using
`firmware/bringup/ws2812_layout_test`: **pixel 0 is bottom-left**, and the chain
is **serpentine in rows of 8, advancing upward** — even rows run left to right,
odd rows right to left.

```c
// x: 0 = left .. 7 = right,   y: 0 = bottom .. 31 = top
uint16_t xyToIndex(uint8_t x, uint8_t y) {
  return (y & 1) ? (y * 8 + (7 - x))    // odd rows run right to left
                 : (y * 8 + x);         // even rows run left to right
}
```

If your panel is wired differently, run that sketch and adjust the helper — it is
the only place the layout is encoded.

## Power budget

At 5 V, with all 256 pixels:

| Scenario | Current | Power |
| --- | --- | --- |
| All white, full brightness | ~15.4 A | 77 W |
| All one colour, full brightness | ~5.1 A | 26 W |
| All one colour, 1/4 brightness | ~1.3 A | 6.5 W |
| **All dark, driver chips idle** | **~0.26 A** | 1.3 W |

Real usage is far below the worst case, because the artwork lights only a
fraction of the panel. With global brightness capped at 1/4, the worst realistic
frame is the orange state with the arrow fully extended — orange lights two
channels per pixel, and 26 arrow plus 52 dot pixels come to roughly 0.62 A, plus
the 0.26 A idle: about **0.9 A** on paper.

**Measured, the whole display never exceeds 600 mA.** That was read on a meter
while sweeping the full distance range, so the orange-with-arrow-extended frame
really was on the panel at the time. The calculation above is roughly 35%
pessimistic because it uses the WS2812B datasheet's 20 mA per channel, and actual
dies draw less. Take the measurement as the number to design around, and the
table as what the panel *could* draw if the brightness cap were removed.

Design rules that follow:

- The panel gets **its own 5 V supply**. **2 A or better** is the recommendation.
  Measured draw leaves that with a lot of headroom, and the headroom is worth
  buying: current scales with the brightness cap, so a full-brightness build of
  the same artwork would land near 1.6 A. If you are supply-constrained, 1 A
  covers the firmware as shipped with about 40% margin.
- Tie the panel's ground to the ATtiny's.
- **Inject power at both ends** of the panel rather than feeding one corner.
- Keep **bulk capacitance at the panel** — WS2812B current steps are abrupt.
- The firmware's brightness cap is a **safety feature**, not a preference. Raising
  it raises the current the supply must deliver, roughly in proportion.

**Check the panel during the boot window.** For about 5 s after every power-up
the micronucleus bootloader runs before the sketch, so nothing has blanked the
panel yet and `DIN` floats behind its 330 Ω resistor. Genuine WS2812B dies
normally power up dark, but some clones light random pixels at **full
brightness** — outside the cap the supply sizing assumes. Power-cycle the
assembled rig and watch the first 5 s: if garbage appears, add a ~10 kΩ
pull-down from `DIN` to ground at the panel end to keep the line defined while
the MCU is not driving it.

## Sensor choice: why ultrasonic, not time-of-flight

A VL53L0X/VL53L1X laser sensor would be more precise, and was rejected anyway.
Garages are dusty:

- **Airborne dust scatters a laser beam**, producing false readings and timeouts.
- **Dust settles on the lens** and blocks the optical path entirely, so the thing
  needs regular cleaning to keep working.

Ultrasound is largely indifferent to dust — sound passes through airborne
particles, and the transducer's own vibration helps shed what lands on it. For a
device that should be bolted to a garage wall and then ignored for years, that
robustness matters more than millimetre accuracy. Reading a car to ±2 cm is
plenty.

### Temperature — a known, accepted error source

The firmware converts echo time to distance with a fixed constant, but the
speed of sound drifts about **0.17% per °C**. Over a garage's seasonal range
(−10 °C to +35 °C) readings shift by roughly ±2–3%, which is ±1 cm at the stop
point and up to ~7 cm at the 260 cm far threshold. The 10 cm stop band absorbs
this by design; no compensation is warranted. Separately, HC-SR04 transducers
lose sensitivity near and below freezing, so winter may bring back the weak,
intermittent far-range echoes noted in [roadmap.md](roadmap.md) — if the green
band gets flaky only in cold weather, suspect the season before the firmware.
