# Park Perfect

**An open-source garage parking aid that shows you exactly where to stop.**

A distance sensor watches your garage. An LED matrix shows an arrow climbing as
you pull in, and a coloured dot that turns green, then orange, then red — and
blinks when you have gone too far. It runs on an **ATtiny85**, costs about the
price of a takeaway, and needs no phone, app, or network.

![Circuit diagram](docs/images/circuit.png)

## What it looks like

The panel is an 8×32 WS2812B matrix mounted **portrait** — 8 pixels wide, 32
tall. The top 8×8 holds the dot; the arrow climbs the 24 rows below it.

```
        8 wide
     ┌──────────┐
  32 │  ██████  │   ┐
     │ ████████ │   │
     │ ████████ │   │  the DOT, rows 25-32
     │ ████████ │   │  green -> orange -> red -> blinking red
     │ ████████ │   │
  25 │  ██████  │   ┘
  24 │          │   ┐
     │   ████   │   │  the ARROW, rows 1-24
     │  ██████  │   │  climbs as you approach,
     │ ████████ │   │  flips to point down when you back out
     │   ████   │   │
   1 │   ████   │   ┘
     └──────────┘
```

## Behaviour

| Distance | Dot | Arrow |
| --- | --- | --- |
| beyond 8.5 ft (260 cm) | green | none |
| 8.5 ft → 2.5 ft | green | tip climbing rows 1 → 16 |
| 2.5 ft → 14 in | **orange** | tip climbing rows 16 → 24 |
| 14 in → 10 in | **red**, steady — *stop here* | tip held at row 24 |
| under 10 in | **red, blinking** — *back out* | tip held at row 24 |

The arrow enters from the bottom edge and is **fully formed by ~7.7 ft**, so it
is unmistakable from the moment the car is in range — and the display follows
the sensor with **no smoothing lag**, so it keeps up with a car arriving at
driving speed, not just walking speed. Back out and the arrow
**flips to point downward** and walks back down, running the colours in
reverse. Stand still for 10 seconds and the panel goes dark and the
microcontroller drops into a low-power sleep, still watching; move again and it
wakes instantly.

The distances above are the defaults — the stop band is set in the field with
the push button, no computer involved. See **[Calibrating](#calibrating)**.

Full detail, including the pixel geometry and the filtering that keeps the
display steady: **[docs/display-behaviour.md](docs/display-behaviour.md)**.

## Requirements

You need an ATtiny85 "Digispark" USB board, an HC-SR04 ultrasonic sensor, a
WS2812B 8×32 matrix, a 5 V supply for the panel — **2 A recommended**, though the
display measures under 600 mA in its worst frame, so 1 A is genuinely enough — and
a handful of passives.

On the software side: the Arduino IDE plus **ATTinyCore**. That is all —
**no libraries to install by hand**. The one library used ships with the core.

Exact versions and the full bill of materials:
**[docs/requirements.md](docs/requirements.md)**.

## Wiring

| ATtiny85 pin | Connects to |
| --- | --- |
| **P0** | WS2812B `DIN`, through a 330 Ω resistor |
| **P1** | HC-SR04 `TRIG` |
| **P2** | HC-SR04 `ECHO` |
| **P3** | SW1, push button to GND — field calibration. Powering from the 5 V pin (USB port open)? Add a **10 kΩ pull-up from P3 to 5 V** — see [docs/hardware.md](docs/hardware.md) |
| **P4** | nothing — reserved, it is USB D+ |
| **P5** | power-on-reset RC (10 kΩ / 100 nF) |

The panel gets its **own 5 V supply**, never the ATtiny or USB — 256 driver
chips draw about 0.26 A before lighting a single pixel, and the lit display has
been measured at up to 0.6 A. Tie the grounds together.

Why the pins are assigned this way — including why the button works on P3 even
though it is a USB data line, and why swapping TRIG and ECHO would break things:
**[docs/hardware.md](docs/hardware.md)**.

## Quick start

```bash
git clone https://github.com/rzbhatti/park-perfect.git
```

1. Install **ATTinyCore** (Boards Manager URL in
   [docs/requirements.md](docs/requirements.md)).
2. Select board **ATtiny85 (Micronucleus / DigiSpark)** and leave the board
   options at their defaults.
3. Open `firmware/park_perfect/park_perfect.ino`, press **Upload**, and plug the
   board in *when the IDE asks you to* — not before.

That last point is the one that catches everybody. Step-by-step, plus the
bring-up sequence for testing each subsystem on its own:
**[docs/build-and-flash.md](docs/build-and-flash.md)**.

## Calibrating

Out of the box the stop band is centred **30 cm** from the sensor. To set your
own, once the device is mounted:

1. **Hold the button for 2 seconds.** A **blue disk** fills the bottom of the
   panel — calibration mode. Blue appears nowhere else, so there is no
   mistaking it.
2. **Park the car at the perfect spot** — exactly where it should sit
   day-to-day.
3. **Press the button briefly.** Three **blue flashes**: saved. The stop band
   is now centred on your spot — solid red begins 6 cm before it, blinking
   5 cm past it — and it survives power cycles.
4. Three **red flashes** instead means the capture was rejected: the sensor
   saw nothing, or the reading was outside 10–100 cm. The old setting is kept —
   reposition and press again.
5. Changed your mind? **Wait 30 seconds**, or hold the button for 2 seconds
   again — calibration exits without changing anything.

One caution: **never hold the button while plugging the board in, or during an
upload** — it shares a USB data line, and holding it low blocks the bootloader
(details in [docs/hardware.md](docs/hardware.md)).

## Repository layout

```
firmware/park_perfect/     the firmware you actually run
firmware/bringup/          one sketch per subsystem, for bring-up and debugging
hardware/                  schemdraw script that generates the schematic
docs/                      hardware, behaviour, firmware internals, roadmap
archive/                   the 2023 single-LED predecessor, kept for reference
```

## Status

| Subsystem | State |
| --- | --- |
| Board, bootloader, toolchain | ✅ verified |
| HC-SR04 ranging | ✅ verified |
| Panel pixel layout | ✅ verified |
| Display — dot, colours, idle blanking | ✅ verified |
| Display — green arrow band | ✅ verified against a car at the original 260 cm range |
| Panel current draw | ✅ measured, ≤ 0.6 A worst frame |
| Filter — spurious-echo rejection | ✅ verified |
| Push button field calibration | ✅ verified — blue calibration mode, EEPROM persistence |
| Arrow entrance — fully formed within 25 cm of onset | ✅ verified |
| Low-power blanked idle — WDT sleep (0.25 s tick), button wake | ✅ verified |
| Lag-free display — no smoothing between sensor and panel | ✅ verified — tracks the car at driving speed |
| Trend-confirmed jumps, tuned ping gaps, painting inside the reverb gap | ✅ verified — no colour lag on a fast pull-in |
| Alarm dot is a **scared face** (bitmap tuned on the panel) | ✅ verified |
| Anti-glitch 1 s full refresh; range-scaled direction deadband | ✅ flashed — fixes the two observed field artefacts |
| Button boot-arming (press registers only after first release) | ✅ verified — no more phantom calibration at power-up |
| 10 kΩ pull-up P3 → 5 V (needed when powering from the 5 V pin) | 🔧 hardware fix chosen, resistor to be fitted |
| Green onset at 460 cm (15 ft) | ❌ tried, reverted — the sensor cannot range a car past its 400 cm rating |

Every feature is built and verified on hardware. What remains is
quality-of-life — enclosure, mounting, a possible watchdog — written up in
**[docs/roadmap.md](docs/roadmap.md)**.

## Notable engineering bits

If you are here to read code rather than build one, these are the interesting
parts, all covered in [docs/firmware.md](docs/firmware.md):

- **256 pixels will not fit in 512 bytes of RAM.** Every stock NeoPixel library
  wants 3 bytes per pixel — 768 bytes for this panel. Park Perfect keeps a
  **1-bit-per-pixel bitmap (32 bytes)** plus one colour, and synthesises the
  byte stream as it goes out the pin.
- **The bit-banger is cycle-counted assembly**, 20 clocks per bit at 16.5 MHz,
  and its output was checked against the disassembly.
- **The sensor is pinged at a range-dependent rate.** The datasheet's blanket
  60 ms gap is sized for 4 m; close in, the echo is back in under 2 ms. Scaling
  the gap takes the display from ~4 Hz to ~30 Hz right where precision matters.

- **Blanked means asleep.** Once the panel goes dark the ATtiny power-downs
  between watchdog-timed pings (~0.25 s apart), waking fully on a button press
  or the first reading that hints the car moved.

- **The display is unsmoothed on purpose.** The rolling median rejects
  outliers and a trend-confirmation gates big jumps (the next reading must
  *continue the same way*, so a fast car passes and a stray echo fails), but
  no averaging sits between the sensor and the panel — a moving car outruns
  any smoothing filter. The one EMA in the firmware exists solely to decide
  the car is still, for idle blanking.
- **Painting is free.** The sensor demands ≥20 ms of acoustic quiet between
  pings anyway; the frame push (≤7.5 ms) runs inside that gap, and when only
  the arrow moved, the stream stops at pixel 192 and the dot — parked at the
  end of the chain — simply holds its previous state.

Total cost: 4632 bytes of flash (70%) and 173 bytes of RAM (33%).

## Contributing

Issues and pull requests are welcome. The firmware is deliberately plain Arduino
C++ with no dependencies beyond the core, so it should be easy to pick up. If you
touch `ws2812_stream.h`, please read the warning at the top of it first — the
instruction timing in that loop is load-bearing.

## Licence

[Apache License 2.0](LICENSE).
