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
| Push button field calibration | — | ❌ designed, not built |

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
mounting brings the weak-echo problem back.

## Next: push button field calibration

**The goal.** SW1 sets the **critical distance** — the range below which the red
dot blinks — in the field, with no computer attached. Park the car where it should
stop being safe, press the button, and the device learns and remembers that
distance across power cycles.

**Proposed interaction:**

1. **Long press (≥ 2 s)** enters calibration mode. The dot turns **blue**, a
   colour used nowhere else, so the mode is unmistakable. The arrow keeps tracking
   live distance, so you can see the sensor reading the car.
2. **Position the car** at the intended critical distance.
3. **Short press** captures the current filtered distance, writes it to EEPROM,
   flashes the dot blue three times, and returns to normal operation.
4. **No press within 30 s** exits without changing anything.

**Validate before accepting a capture.** Reject and signal failure — three red
flashes, old value kept — if there is no echo, or if the reading falls outside a
sane window, say 10 cm to 100 cm. A mis-capture storing 400 cm would leave the
device permanently alarming with no way back except a reflash, so this check
matters more than it looks.

**Persistence.** The ATtiny85 has 512 bytes of EEPROM, far more than needed. Store
the value with a magic byte and a checksum, so a blank EEPROM — all `0xFF` on a
fresh chip — is recognised as "never calibrated" and falls back to the compiled
default rather than reading 255 cm as a setting.

The checksum is the *primary* defence, not belt-and-braces: an EEPROM write
during a supply sag can corrupt the cell, boards of this class commonly ship
with brown-out detection fused off, and with no ISP header the fuses cannot be
changed through the bootloader. A corrupted record must therefore be *detected*
and discarded, because it cannot be prevented.

**Suspend idle blanking during calibration**, or the panel goes dark 10 s into the
very procedure that needs it visible.

**Debounce** in firmware, ~20 ms; there is no hardware debounce.

**Poll the button in a chunked wait, or presses will be missed.** The v1 loop
sleeps in a single `delay()` — up to 300 ms while the panel is blanked — and
`pulseIn` blocks for up to 25 ms, so a normal 100–200 ms press can land
entirely inside a sleep and vanish. Replace the one big delay with 10–20 ms
steps that poll SW1; the same tick gives debounce and long-press timing a
natural time base. A pin-change interrupt would also work (the ISR only sets a
flag, and the 8 ms interrupts-off frame push merely delays it), but the
chunked wait keeps the design ISR-free.

**Mind the USB pin.** P3 is USB D−. Holding SW1 down blocks USB enumeration, so
the button must not be pressed while uploading or during the first ~5 s after
power-up. Worth a label inside the enclosure.

### Open design question

**What happens to the other thresholds when the critical distance moves?**

Current thinking is to keep the stop band's width fixed relative to it —
`solid red start = critical + 11 cm`, preserving today's 10-inch-to-14-inch band —
and leave the orange and green thresholds as fixed constants, with a sanity check
that they remain correctly ordered. The alternative, scaling every threshold
proportionally, keeps the design's ratios but moves the green and orange
transitions in ways the user did not ask for.

Not yet decided.

## Further out

- **Watchdog timer.** Standard practice for an unattended 24/7 device, though
  the exposure is small — every path through the v1 loop is bounded
  (`pulseIn` always has a timeout). One caveat before adopting: after a WDT
  reset the AVR restarts with the watchdog still running at 16 ms, and the
  micronucleus bootloader sits between reset and `setup()` — verify the
  installed bootloader disables the WDT early, or a single watchdog fire
  becomes a reset loop.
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
