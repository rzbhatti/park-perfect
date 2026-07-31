# Firmware internals

Two files:

| File | Role |
| --- | --- |
| `firmware/park_perfect/park_perfect.ino` | sensing, filtering, state machine, drawing |
| `firmware/park_perfect/ws2812_stream.h` | the WS2812B driver |

Footprint: **4632 bytes of flash (70%)** and **173 bytes of RAM (33%)** of the
ATtiny85's 6586 usable bytes and 512 bytes respectively.

## The main loop

```
button events  ->  calibration state machine
ping once      ->  rolling median  ->  trend-confirmation gate
               ->  display value (unsmoothed) + idle average (EMA, idle only)
               ->  zone + direction + idle timers
               ->  build 32-byte bitmap  ->  push to panel only if it changed
                                            (or the 1 s anti-glitch refresh)
               ->  awake:   wait the range-dependent gap MINUS the paint time
                            just spent, polling the button in 10 ms steps
               ->  blanked: power-down sleep until the watchdog's ~0.25 s tick
                            or a button press; a suspicious reading pings again
                            at 60 ms instead of sleeping
```

Painting is free: the reverb gap the sensor demands (≥20 ms) starts when the
echo dies, and the paint (≤7.5 ms) is served inside it, so the loop period is
just echo + gap. The gap itself is keyed to the nearer of the newest reading
and the displayed value, so a display catching up after a jump never slows
its own pings.

## Painting: truncation and the 1 s refresh

Two 2026-07-31 refinements around `pushFrame()`:

**Truncated frames.** A WS2812B chain latches what it received; pixels given
no data keep showing their previous frame. The dot happens to occupy the END
of the chain (pixels 192–255), so when only the arrow moved — same colour,
identical dot bytes — only the first 192 pixels are streamed and the dot
holds itself. That trims the paint, and its interrupts-off blackout, from
7.45 ms to 5.58 ms on the most common frame of all: the arrow tracking a
moving car.

**The 1 s full refresh.** Truncation has a side effect: a pixel corrupted by
a one-off stream glitch (a supply step or DIN noise slipping the bit phase —
seen in the field as a lone blue pixel, a green byte landing in a blue slot)
can *persist* in the never-repainted region instead of self-healing on the
next frame. So a full 256-pixel stream is forced at least once per second,
even when the picture is static, bounding any glitch's lifetime at ~1 s. It
costs one 7.45 ms paint per second, hidden inside the gap like all painting —
zero effect on the loop period.

Filtering and thresholds are specified in
[display-behaviour.md](display-behaviour.md). Everything tunable is a named
constant in the first part of the sketch — brightness, deadbands, hold and
timeout durations, the blink rate — except the three colour thresholds, which
are **variables derived from the calibrated stop distance** (see below).

Frames are pushed **only when the picture changes**. WS2812B pixels hold their
last value indefinitely, so a static display costs nothing to maintain.

## Calibration and persistence

The user-facing sequence is in
[display-behaviour.md](display-behaviour.md#field-calibration); these are the
mechanics.

**One stored value.** The calibrated stop distance `stopCm` (default 30) is
the only persistent setting. Everything else derives from it on boot and after
each capture: `redCm = stopCm + 6`, `blinkCm = stopCm − 5`, and the orange
onset stays at its 76 cm default unless a large `stopCm` would crowd it, in
which case it auto-raises to `redCm + 20`.

**EEPROM record** — 3 bytes at address 0: `{ magic 0x50, stopCm, check }`,
`check = magic ^ stopCm ^ 0xFF`, written with `eeprom_update_block`. A read is
accepted only if magic and checksum match *and* the value is inside the
10–100 cm sanity window. The checksum is the primary defence, not
belt-and-braces: an EEPROM write during a supply sag can corrupt the cell,
brown-out detection is typically fused off on these boards, and without an ISP
header the fuses cannot be changed — corruption must be detected because it
cannot be prevented. A blank EEPROM fails the magic and reads as "never
calibrated".

**Button handling stays polled.** The loop's wait is a series of 10 ms
`delay()` steps, each followed by a button sample — so a press cannot vanish
into a wait. Debounce is 3 agreeing samples (30 ms). A long press fires its
event *while still held* at the 2 s mark, so entering calibration gives
immediate visual feedback; the following release is swallowed. All button
*logic* is polled; no state is touched from interrupt context, so there is
nothing to race with the interrupt-off window of every frame push.

**The button arms only after it is first seen released** (three consecutive
HIGH samples). P3 is USB D−, and at power-up that line is not the firmware's
alone: with the board powered from its 5 V pin and the USB port open, the
board's VBUS-referenced 1.5 kΩ "pull-up" actually drags the pin low
(measured 2.8 V — below the 3.0 V HIGH threshold), which read as a 2 s hold
and dropped the device into calibration on boot. Arming makes that failure
mode an inert button instead of phantom calibration; the electrical fix is a
10 kΩ pull-up from P3 to the 5 V rail — see
[hardware.md](hardware.md#the-push-button-works-on-p3-because-it-is-d).

## Low-power idle

While the panel is blanked, the loop swaps its polled wait for **power-down
sleep**: the watchdog timer, in interrupt-only mode, wakes the MCU every
~0.25 s for a single ping, and a **pin-change interrupt on SW1** ends
the sleep immediately on a press. Both ISRs are empty, wake-only stubs, armed
just before `sleep_cpu()` and disarmed right after — outside the sleep the
design is as ISR-free as ever. Two details are load-bearing:

- **The watchdog is disabled again before returning.** In interrupt mode the
  hardware clears `WDIE` when the interrupt fires; if the WDT were left
  running, its *next* timeout would hard-reset the chip — and on these boards
  a watchdog reset restarts micronucleus with the WDT still live, risking a
  reset loop. The `WDCE`-timed sequences around `WDTCR` are the datasheet's
  requirement, not decoration.
- **A wake press must keep the MCU awake to debounce.** The pin-change fires
  once on the edge; a held button produces no further edges. So the sleep is
  skipped whenever the raw pin reads pressed, letting the normal 10 ms polling
  finish the 30 ms debounce.

What it buys: awake, the MCU draws ~12 mA continuously; blanked, it is awake
for only the ~25 ms ping in every ~0.25 s cycle (~10% duty), cutting the
*MCU's* average to roughly 1.5 mA. The tick was 1 s originally and was
shortened to 0.25 s for wake latency — a fast car covers two metres in a
second, and the panel must be lit before that. What it does not buy: the dark
panel still idles at ~260 mA (measured) — the dominant idle load, untouchable
from firmware. The `millis()` clock freezes during each
sleep; nothing timed is active while blanked, so nothing cares, but a future
feature that counts wall time across blanked periods would have to account
for it.

## The RAM problem, and how it is solved

**Every stock NeoPixel library keeps 3 bytes per pixel.** For 256 pixels that is
**768 bytes**. The ATtiny85 has **512 bytes of SRAM total** — before any stack or
variables. The practical ceiling with a stock library is around 137 pixels, so an
8×32 panel is simply out of reach that way.

Park Perfect does not keep a framebuffer. It keeps:

- a **1-bit-per-pixel bitmap** — 256 bits, **32 bytes** — saying which pixels are
  lit, and
- **one 3-byte colour**,

then **synthesises the byte stream as it goes out the pin**. Every lit pixel gets
the same colour, which is all the design ever needs: the arrow and the dot are
always the same colour as each other.

The saving is 768 bytes down to 35.

### Why streaming is safe

A WS2812B decodes each bit from the width of its **HIGH** pulse. The LOW time
between bits only has to stay under the latch threshold, which the datasheet puts
at **≥ 50 µs**. So the firmware may pause between pixels to decide the next
colour, provided it stays well under 50 µs.

Choosing a pointer per pixel — the bitmap test, then either the colour or three
zero bytes — costs well under 1 µs. The margin is large.

## The bit-banger

`ws2812SendBytes()` in `ws2812_stream.h` emits bytes MSB-first as WS2812B bits.
Its inner loop is **20 clocks per bit**:

```
T = 0    PORT = hi          start of bit
T = 5    PORT = hi or lo    bit value decides
T = 13   PORT = lo          end of bit
T = 20   next bit
```

At 16.5 MHz that is **1.212 µs per bit, T0H ≈ 303 ns, T1H ≈ 788 ns** — both
inside the WS2812B's 400 ± 150 ns and 800 ± 150 ns windows.

### Provenance, and a warning

**The instruction sequence is taken from ATTinyCore's `tinyNeoPixel`** (its
15.4–19 MHz case), reproduced instruction for instruction rather than derived
afresh. This is hand-cycle-counted code where a single extra instruction shifts
every pulse width, and the validated version is the one worth trusting.

The compiled output was checked against the disassembly to confirm the timing
survives optimisation — 20 cycles on both the bit path and the byte-boundary
path. `rol` assembles as `adc rN,rN`, which is the same instruction at the same
one cycle.

One latent bug was found and fixed on 2026-07-31: the `[bit]` operand was
constrained `"+r"` (any register) although the `ldi` that reloads it can only
address r16–r31 — it had only ever assembled by register-allocation luck, and
a caller-side change broke the spell. The constraint is now `"+d"`. That
changes which register the same instructions use, not the instruction
sequence; the disassembly was re-verified at 20 cycles on both paths.

**If you modify that loop, disassemble and count cycles again.** A wrong count
does not fail to compile; it produces a panel that flickers, shows wrong colours,
or works at room temperature and fails elsewhere.

### Interrupts

Disabled for a **whole frame**, not per pixel. An interrupt service routine
landing mid-frame could stretch a LOW past the 50 µs latch and corrupt every
pixel downstream of it.

A frame takes about **8 ms**, so `millis()` runs roughly **3% slow while the
display is updating**. That is a deliberate trade: the only timer in the design is
the 10 s idle blank, where 0.3 s of drift is irrelevant, and a clean picture is
worth more than an accurate clock.

## Porting notes

**A different panel size or wiring order** — change `xyToIndex()` and the
`PIXEL_COUNT` / `FRAME_BYTES` constants. Run
`firmware/bringup/ws2812_layout_test` first to measure your panel's actual pixel
order; do not assume it matches.

**A different clock speed** — `ws2812_stream.h` has a compile-time guard that
rejects anything outside 15.4–19 MHz, because its timing is only valid there.
Other speeds need the corresponding loop from `tinyNeoPixel`, not an adjustment
to this one.

**More than one colour on screen at once** — that is the one thing this design
gives up. You would need either a wider palette (2 bits per pixel indexing four
colours costs 64 bytes and still fits) or a real framebuffer on a larger
microcontroller.

**A bigger microcontroller** — an ESP32 makes all of this unnecessary: 768 bytes
is nothing there, and its RMT/I2S peripherals generate the waveform in hardware.
Note that its 3.3 V logic is marginal against a 5 V WS2812B's ~3.5 V HIGH
threshold, so a level shifter becomes the new thing to get right.
