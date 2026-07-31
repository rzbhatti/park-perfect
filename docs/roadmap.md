# Status and roadmap

## What is verified on hardware

| Subsystem | Sketch | State |
| --- | --- | --- |
| Board, bootloader, toolchain | `bringup/blink_test` | ✅ LED1 blinks; confirmed the on-board LED is on **P1**, P0 carries no load |
| HC-SR04 ranging | `bringup/hcsr04_test` | ✅ blink rate tracks distance on P1/P2 |
| Panel pixel layout | `bringup/ws2812_layout_test` | ✅ 8 wide × 32 tall, pixel 0 bottom-left, serpentine upward |
| Display — dot, colours, idle blanking | `park_perfect` | ✅ solid dot renders, colours correct, blanking works |
| Display — green arrow band | `park_perfect` | ✅ arrow climbs in green across 260–76 cm, confirmed against a car |
| Filter — spurious-echo rejection | `park_perfect` | ✅ a brief hand-wave through the beam no longer repaints the panel; snaps need two agreeing readings |
| Panel current draw | `park_perfect` | ✅ ≤ 0.6 A on a meter across the full sweep, against ~0.9 A calculated |
| Push button field calibration | `park_perfect` | ✅ verified on hardware 2026-07-29 — blue bottom-disk mode, capture, EEPROM persistence |

## Verified on hardware — 2026-07-31 batch

Three changes, flashed and confirmed working the same day (4296 B / 158 B RAM):

| Change | Acceptance checks (passed) |
| --- | --- |
| Arrow entrance compressed — fully formed within 25 cm of onset | arrow reads as *present* the moment the car crosses the onset |
| Low-power blanked idle — power-down sleep, ~0.25 s watchdog pings, button wake | wakes on approach, on button, and when backing out; clean first frame after sleep — power-down with the tuned PLL clock works in practice |
| Lag-free display — the smoothing EMA no longer sits between sensor and panel; it survives only as the idle-detection input | display keeps up with the car at driving speed; parked car shows steady red with no direction flapping; blanking and hand-wave immunity unchanged |

### Second batch, same day — responsiveness and field fixes

| Change | State |
| --- | --- |
| Trend-confirmed jumps (the freeze fix), ping gap keyed to the newest reading, painting inside the reverb gap, 40 ms far-gap experiment | ✅ verified — no colour lag on a fast pull-in |
| Truncated frames (dot held at chain end) + 1 s anti-glitch full refresh | ✅ flashed — bounds the one-off blue-pixel artefact seen in the field |
| Range-scaled direction deadband (5 cm + d/20) | ✅ flashed — fixes arrow flapping on a car parked at ~2 m |
| Scared-face alarm dot, bitmap tuned on the panel | ✅ verified |
| Button boot-arming — press registers only after first release | ✅ verified — no more phantom calibration mode at power-up |
| WS2812 driver `[bit]` asm constraint `"+r"` → `"+d"` (latent bug) | ✅ fixed, disassembly re-verified at 20 cycles/bit |
| **10 kΩ pull-up, P3 → 5 V rail** — required when powering from the 5 V pin with the USB port open (P3 measured 2.8 V, below the 3.0 V HIGH threshold) | 🔧 **open: resistor to be fitted** |

### Tried and reverted the same day: 460 cm (15 ft) green onset

The onset was pushed ~15% past the HC-SR04's 400 cm rating, betting on a
car's sheet metal being reflective enough. **The range test failed** — the
sensor could not range the car reliably at 4.6 m — and the onset is back at
260 cm. The rating is the physical limit: a longer green band needs a
longer-range sensor (and 20 ft / 610 cm was ruled out on physics without
testing). Recorded so nobody re-runs this experiment expecting a different
result.

### The green arrow band — fixed

The band from 260 cm to 76 cm, where the arrow climbs in green, did not appear in
the first build. Two causes, both in the filter chain:

- The `NO_ECHO` sentinel was fed into the median filter, so **one dropped ping out
  of three outvoted two good readings**. Dropouts are frequent at range, so the
  whole band reported "nothing there".
- When a valid reading did arrive, the smoothing filter **slid** from the sentinel
  down to the truth, sweeping through the band in a fraction of a second.

Both are fixed in `park_perfect.ino` — failed pings are excluded from the median
rather than voting in it, and the filter snaps rather than slides when a target
appears or disappears. **Confirmed on hardware against a car**: the arrow enters
at the bottom around 260 cm and climbs in green through the full band, with no
threshold changes needed.

That also settles the open question of whether part of the symptom was physical.
An HC-SR04 gets weak, intermittent echoes off a *person* at 2.5 m, which is what
the band was first tested with; a car's broad flat panel reflects cleanly enough
that `FAR_CM` stays at its designed 260 cm. The contingency plan — lowering
`FAR_CM` to about 200 cm to keep the arrow's travel inside the reliable-echo
range — proved unnecessary and is recorded here only in case a different sensor
mounting brings the weak-echo problem back. (2026-07-31: `FAR_CM` was briefly
raised to 460 cm, past the sensor's rating, and reverted the same day when the
range test failed — see above. The 260 cm verification stands.)

## Verified on hardware: push button field calibration

**The goal.** SW1 sets the **stop distance** in the field, with no computer
attached. Park the car at the perfect spot, press the button, and the device
centres the stop band on that spot and remembers it across power cycles.

The full behaviour is specified in
[display-behaviour.md](display-behaviour.md#field-calibration). Design
decisions as built:

1. **Long press (2 s)** enters calibration mode: a **blue disk in the bottom
   8×8**. First draft lit the whole artwork blue with the arrow still
   tracking; changed to the bottom disk — blue is used nowhere else AND the
   bottom block is never lit in normal operation, so the mode reads
   instantly, and 52 pixels on one channel draw only ~0.1 A. The cost is not
   seeing the sensor track during calibration; the red-flash rejection covers
   the case where it cannot see the car.
2. **Capture semantics: the perfect spot, not the too-close limit.** The
   captured distance becomes the *centre* of the stop band (solid red at
   +6 cm, blink at −5 cm — the same 11 cm band v1 shipped). Capturing the
   band centre means a correctly parked car never sits on a threshold edge,
   flickering or blinking. The default (30 cm) reproduces v1's constants
   exactly, so an uncalibrated device is indistinguishable from v1.
3. **Short press** captures, validates (real echo, 10–100 cm), writes EEPROM,
   flashes blue ×3; rejection flashes red ×3 and keeps the old value.
4. **No press within 30 s**, or another long press, exits unchanged.
5. **The button is polled in 10 ms steps inside the wait loop** (30 ms
   debounce, as planned) — the single big `delay()` is gone, so presses can't
   vanish into the 300 ms blanked sleep.

**Persistence.** A 3-byte EEPROM record at address 0: magic `0x50`, the stop
distance, and a checksum. The checksum is the *primary* defence, not
belt-and-braces: an EEPROM write during a supply sag can corrupt the cell,
boards of this class commonly ship with brown-out detection fused off, and
with no ISP header the fuses cannot be changed through the bootloader — a
corrupted record must be *detected* and discarded, because it cannot be
prevented. A blank EEPROM (all `0xFF` on a fresh chip) fails the magic and
reads as "never calibrated".

**Mind the USB pin.** P3 is USB D−. Holding SW1 down blocks USB enumeration, so
the button must not be pressed while uploading or during the first ~5 s after
power-up. Worth a label inside the enclosure.

**Bench verification checklist** (acceptance test — passed 2026-07-29):

1. Power-cycle with a blank EEPROM → behaves exactly like v1 (red at 36 cm,
   blink at 25 cm).
2. Hold SW1 2 s → blue disk appears in the bottom 8×8.
3. Wait 30 s in blue mode → back to normal, nothing changed.
4. Target at ~50 cm, enter calibration, short press → 3 blue flashes; solid
   red should now begin ~56 cm, blinking ~45 cm.
5. Power-cycle → the calibrated band survives.
6. Calibrate with no target in range, short press → 3 red flashes, old value
   kept.
7. Hold SW1 2 s inside blue mode → exits, nothing changed.

### Resolved design question

**What happens to the other thresholds when the stop distance moves?** Decided
and built: the stop band keeps its fixed 11 cm width centred on the captured
spot, and the orange and green thresholds stay at their fixed defaults. The one
exception is ordering safety: the orange onset auto-raises to
`solid-red + 20 cm` if a large stop distance (up to the 100 cm validation
limit) would otherwise crowd it. Scaling every threshold proportionally was
rejected — it moves the green and orange transitions in ways the user did not
ask for.

## Further out

- **Watchdog timer (supervisory).** Standard practice for an unattended 24/7
  device, though the exposure is small — every path through the v1 loop is
  bounded (`pulseIn` always has a timeout). One caveat before adopting: after
  a WDT reset the AVR restarts with the watchdog still running at 16 ms, and
  the micronucleus bootloader sits between reset and `setup()` — verify the
  installed bootloader disables the WDT early, or a single watchdog fire
  becomes a reset loop. A second caveat since 2026-07-31: the WDT is now used
  in interrupt-only mode as the sleep timer for the blanked idle, so a
  supervisory watchdog would have to coexist with that.
- **Enclosure and mounting.** Nothing designed yet. The sensor needs a clear line
  of sight to the car; the panel wants to be at eye level from the driver's seat.
- **Brightness control.** The global cap is a compile-time constant. A garage that
  is bright by day and dark at night would benefit from either a second button
  function or an ambient light sensor — though there are no spare pins on the
  ATtiny85, so this likely waits for a larger microcontroller.
- **A larger microcontroller.** An ESP32 would remove the RAM constraint entirely,
  allow multi-colour frames, and free up pins. It is listed in the original design
  notes as an alternative and remains the obvious upgrade path if the feature set
  grows.
