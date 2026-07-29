# Bring-up sketches

Manual, eyes-on-hardware test sketches — not automated tests. Each one proves a
single subsystem so that a failure tells you *where* the problem is, rather than
leaving you with a dark panel and no information.

Flash them in this order when building a unit from scratch. Upload instructions
and the flashing gotchas are in [../../docs/build-and-flash.md](../../docs/build-and-flash.md).

## 1. `blink_test`

**Run this on the bare board, before wiring anything.** Blinks the on-board LED at
1 Hz.

Proves the board, the bootloader and the toolchain all work before any sensor or
panel is involved — which means that if something fails later, you already know
this much is sound.

It drives **both P0 and P1**, because these clones put the user LED on one or the
other. Note which one lights: this project's pin map assumes **P1**, and if yours
is on P0 you need to swap the panel and TRIG assignments throughout.

*Pass:* one LED blinks steadily, roughly half a second on, half off. The LED next
to the USB connector is the power LED and stays solid — that is not the one under
test.

## 2. `hcsr04_test`

**Add the HC-SR04:** VCC to 5 V, GND to GND, TRIG to P1, ECHO to P2.

Reports distance through the on-board LED, so the panel is not needed yet. This
works because TRIG shares P1 with the LED, and TRIG is an MCU output the firmware
owns — see [../../docs/hardware.md](../../docs/hardware.md) for why the reverse
assignment cannot work.

*Pass:* aim at a wall about a metre away and bring your hand in — the blink should
visibly speed up. Slow (~0.6 Hz) is far, fast (~12 Hz) is under 10 cm.

*Fail:* a repeating double-flash followed by a one-second pause means no echo.
Check the sensor's 5 V first, then the TRIG and ECHO wires.

Holding TRIG high to light the LED re-triggers the sensor, so it fires extra
ultrasonic bursts. Harmless — nothing reads them — and the sketch always leaves
TRIG low for the sensor's settling time before each real measurement.

## 3. `ws2812_layout_test`

**Add the panel:** DIN to P0, its own 5 V supply, **grounds tied together**.

Measures the panel's physical pixel order, which you must know before any arrow or
dot geometry will be correct. Panels differ: runs may follow either axis, may be
progressive or serpentine, and pixel 0 can be in any corner.

It works around the RAM limit with a trick — a WS2812B chain latches the first
24 bits it sees and passes the rest downstream, so sending data for only the first
40 pixels lights exactly those 40 and leaves the other 216 dark. That needs
120 bytes of buffer instead of the 768 a full frame would take.

*What you see, looping:* five bands of 8 (red, green, blue, yellow, white) for
5 s; then a single white pixel walking 0 → 39 at 300 ms per step; then a
one-second blackout. The on-board LED mirrors the phase — three flashes at
startup, solid during the bands, ~3 Hz during the walk — so the board can tell you
it is alive even if the panel stays dark.

*What to record from the band phase:* which corner the red band starts in, whether
each 8-pixel band runs across the short or the long axis, and whether the green
band continues in the same direction as red (progressive) or reverses
(serpentine). Feed the answer into `xyToIndex()`.

On the reference build: **8 wide × 32 tall, pixel 0 bottom-left, serpentine in
rows of 8 advancing upward.**

*If the panel stays completely dark,* the causes in order of likelihood are: no
power at the panel, grounds not tied together, data fed into the panel's output
end rather than its input end, or the sketch not actually running — the on-board
LED heartbeat distinguishes that last one from the rest.
