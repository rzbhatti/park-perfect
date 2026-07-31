# Display behaviour

The complete specification of what the panel shows and when. Implemented in
`firmware/park_perfect/park_perfect.ino`; the thresholds are all named constants
near the top of that file.

## Conventions

Rows are numbered **1 at the bottom to 32 at the top**. Columns are `x = 0` at
the left to `x = 7` at the right. (`xyToIndex` in the firmware takes a 0-indexed
`y`, so `y = row - 1`.)

- **Arrow zone:** rows 1–24
- **Dot zone:** rows 25–32, the top 8×8

## States

Distances are the car-to-sensor range.

| Distance | Dot | Arrow tip | Arrow colour |
| --- | --- | --- | --- |
| > 260 cm (~8.5 ft) | green | *no arrow* | — |
| 260 → 76 cm | green | row 1 → 16 | green |
| 76 cm (~2.5 ft) | **orange** | row 16 | orange |
| 76 → 36 cm | orange | row 16 → 24 | orange |
| 36 → 26 cm (14–10 in) | **red**, steady — *stop here* | row 24 (held) | red |
| ≤ 25 cm (10 in) | **red, blinking at 2 Hz** — *back out* | row 24 (held) | red, steady |

The arrow and the dot always share a colour.

**A longer onset was tried and does not work.** On 2026-07-31 the onset was
pushed to 460 cm (~15 ft) — a deliberate ~15% bet past the HC-SR04's 400 cm
rating, on the strength of a car's sheet metal being the best reflector the
sensor ever sees. It failed the same day's range test: the sensor could not
range the car reliably out there, and the onset was reverted to 260 cm. Treat
the 400 cm rating as the physical limit — a longer green band needs a
longer-range sensor, not a bigger `FAR_CM`. (20 ft / 610 cm was ruled out on
physics without testing.)

**Only the dot blinks.** The arrow stays lit even in the alarm state, because the
arrow is the direction cue and blanking it half the time would make the reversing
indication hardest to read exactly when it matters most.

### The stop band

Solid red spans an **11 cm window to stop inside**, centred on the calibrated
stop distance (see *Field calibration* below). The distances in the table above
are the **defaults** — a stop distance of 30 cm, giving solid red at 36 cm and
blinking at 25 cm. The band started at 3 cm wide and was useless in practice;
there was no room to stop in it and sensor jitter flipped the display in and
out of the alarm. 11 cm is comfortably wider than the sensor's noise. Leaving
the blink requires a further 3 cm of hysteresis, which keeps the whole blink
band inside the red zone.

## Tip position

Piecewise linear, one segment per band, so the anchor points land exactly:

```
260 cm -> row 1     tip = 1  + (260 - d) * 6 / 25       for 235 <= d <= 260
235 cm -> row 7     tip = 7  + (235 - d) * 9 / 159      for  76 <= d <  235
 76 cm -> row 16    tip = 16 + ( 76 - d) * 8 /  40      for  36 <= d <   76
 36 cm -> row 24    tip = 24                            for        d <   36
```

The first segment is the **entrance**: at `tip = 1` only two pixels of the
arrow exist — the rest is clipped below the panel — so the mapping compresses
the grow-in into the first 25 cm of approach, and the full 26-pixel arrow is
on screen by 235 cm (~7.7 ft). The original spec ran a single segment across
the whole green band, which left the arrow a partial sliver for the first
~74 cm of approach; from the driver's seat it read as appearing several feet
late. Field feedback (2026-07-31) prompted the compressed entrance.

The tip tops out at row 24 exactly as the dot turns red, so "arrow fully up" and
"stop here" arrive together.

## Arrow shape

A fixed 7-row arrow that slides up and down — it does not stretch. Centred on the
8-wide panel, drawn as offsets from the tip row:

```
tip      . . # # . .      x = 3,4
tip - 1  . # # # # .      x = 2..5
tip - 2  # # # # # #      x = 1..6      arrowhead, 4 rows
tip - 3  # # # # # #      x = 0..7
tip - 4  . . # # . .      x = 3,4
tip - 5  . . # # . .      x = 3,4       shaft, 3 rows
tip - 6  . . # # . .      x = 3,4
```

At `tip = 1` only the tip's two pixels are visible; the arrow is fully formed
once the tip reaches row 7. That is the entrance as the car comes into range —
and the tip-position mapping above deliberately hurries it, reaching row 7
within the first 25 cm so the entrance reads as an animation rather than an
absent arrow.

### Reverse travel

Backing out walks the tip back down, and **the arrow flips to point downward**, so
the shape itself shows direction. The downward arrow is the vertical mirror about
the tip row — the body sits *above* the tip:

```
             upward (approaching)     downward (leaving)
 tip + 6                              . . # # . .
 tip + 5                              . . # # . .
 tip + 4                              . . # # . .
 tip + 3                              # # # # # #
 tip + 2                              # # # # # #
 tip + 1                              . # # # # .
 tip         . . # # . .              . . # # . .
 tip - 1     . # # # # .
 tip - 2     # # # # # #
 tip - 3     # # # # # #
 tip - 4     . . # # . .
 tip - 5     . . # # . .
 tip - 6     . . # # . .
```

One offset table serves both: `row = tip - offset` pointing up, `row = tip +
offset` pointing down. The arrow is clipped to rows 1–24 either way, so a
downward arrow at `tip = 24` is truncated rather than intruding into the dot.

Colours are unaffected by direction — they follow distance, so a car reversing out
of the red zone shows a downward red arrow, then orange, then green.

**Direction detection needs a deadband**, or sensor noise would flip the arrow
back and forth while the car sits still. The firmware holds an anchor distance:
direction becomes *approaching* once the distance falls 5 cm below the
anchor, *leaving* once it rises 5 cm above, and the anchor resets on each change.
(The deadband was 3 cm while the display value was smoothed; it faces raw
median jitter of ±2–3 cm since 2026-07-31, so it widened to 5 cm — still
crossed almost instantly by genuine reversing.)
Inside the deadband the last direction is held, so a stationary car keeps the
arrow it last showed. On power-up, before any movement, the direction defaults to
*approaching*.

## Dot shape

A **solid disk** filling rows 25–32, in every state. 52 lit pixels.

```
row 32   . . # # # # . .
row 31   . # # # # # # .
row 30   # # # # # # # #
row 29   # # # # # # # #
row 28   # # # # # # # #
row 27   # # # # # # # #
row 26   . # # # # # # .
row 25   . . # # # # . .
```

The blink phase is derived from `millis()`, not from the loop counter — the main
loop runs at 15–30 Hz, so toggling per iteration would be an unreadable blur.

## Colours

Before the global brightness scale: green `(0,255,0)`, orange `(255,150,0)`, red
`(255,0,0)`. WS2812B wire order is green-red-blue, which is why the constants in
the firmware look permuted.

Global brightness is capped at **64/255**. That is a current limit as much as an
aesthetic choice: at that cap the whole display measures **no more than 600 mA**,
including the panel's idle draw. See the power budget in
[hardware.md](hardware.md).

## Measurement and filtering

Raw HC-SR04 readings jitter by a few centimetres, which without treatment makes
the display flicker at thresholds and the arrow twitch a row at a time. The chain,
in order:

**1. Quiet time between pings, scaled to range.** The previous burst has to die
away before the next one, or successive pings produce *correlated* errors that no
amount of averaging removes. The datasheet's blanket 60 ms is sized for the full
4 m range, but the echo returns in `2d/c`, so close range needs far less:

```
gap_ms = clamp(d / 4 + 15, 20, 60)
```

That is 22 ms at 30 cm, 30 ms at 60 cm, 52 ms at 150 cm, 60 ms at the limit. At
the stop point it leaves ~20 ms of true silence after a 1.7 ms echo — a 10×
margin — while nearly tripling the update rate where precision matters most.

**2. Rolling median of 3, over the valid readings only.** A 3-sample sliding
window, one new ping per loop. Discards a single dropout or spurious echo, the
dominant HC-SR04 failure mode. A sliding window gives a new answer every ping
rather than every third, for identical rejection.

Failed pings must be **excluded** from the median, not fed into it as a large
sentinel value. Doing the latter lets one dropped ping outvote two good ones —
and since dropouts are frequent at range, that alone made the entire green band
report "nothing there". Three valid readings give the median; two give the
*nearer* of the pair, since under-reporting distance is the safe direction for a
parking aid to err; one is used as-is; zero means no target.

**3. Snap on appearance, disappearance, or a jump over 40 cm — confirmed by a
second reading.** The smoothing filter is for noise, not for crossing gaps.
Sliding from "nothing" down to a real reading paraded the display through green
and orange on its way to the truth.

A snap is never taken on one reading alone. Dropouts crowd the 3-sample window
exactly when the car is far away, and a median over one valid reading is a
single vote — a lone spurious echo (multipath, HVAC, another vehicle's sensor)
would repaint the panel for a frame and flip the arrow. So a snap-worthy
reading is held as a candidate, and the snap fires only when the next reading
agrees with it within 40 cm. Genuine appearance costs one extra ping
(20–60 ms), invisible at walking speed. "Target disappeared" was already a
3-vote decision — the sample stage reports no-echo only when all three window
slots failed — and confirmation adds one more ping on top.

**4. No smoothing on the display — the accepted median drives it directly.**
This is a deliberate 2026-07-31 reversal of the original design, which ran an
exponential moving average (`d += (m − d) / 4`) between the median and the
display. At walking speed the quarter-per-update convergence was invisible; at
driving speed it lagged the car by 20–30 cm — several arrow rows, with colour
changes arriving 150–250 ms late. The display now acts on each accepted
reading the moment it lands.

The EMA survives for exactly one job: a separate smoothed copy of the same
readings (`idleAvg`, same `/4` step and truncation nudge) feeds **idle
detection only**, so the 10 s blanking timer is judged against a steady value
rather than being endlessly re-armed by ±2–3 cm of raw jitter.

What the display gives up for its immediacy: raw jitter occasionally moves the
arrow tip by a single row (the orange band maps 5 cm per row). The
frame-push-on-change rule makes that a rare one-row twitch, accepted as the
price of keeping up with the car.

**5. Hysteresis of ~4 cm** at the green/orange and orange/red boundaries, applied
on the way *out* of a zone, so a car hovering on a boundary settles instead of
flickering.

### Update rate

One ping per loop at the adaptive gap gives roughly **30 Hz near the stop point
and 15 Hz at the far end**. Pushing a frame costs a further ~8 ms, but only when
the picture actually changes, which at steady state it does not.

The remaining floor is physical: an independent ping cannot beat the round-trip
flight time plus reverberation decay, which caps this sensor around 30–40 Hz.

## Field calibration

SW1 sets the stop distance in the field, with no computer attached:

1. **Hold SW1 for 2 s.** A **blue disk fills the bottom 8×8** of the panel.
   Blue is a colour used nowhere else, and nothing ever lights the bottom
   block in normal operation, so the mode is doubly unmistakable — and at
   52 pixels on a single channel it draws only ~0.1 A. Ranging continues
   underneath; the panel just doesn't show it while in this mode.
2. **Park the car at the perfect spot** — where it should sit day-to-day.
3. **Short-press.** The current filtered distance becomes the centre of the
   stop band: solid red begins 6 cm farther out, blinking 5 cm closer in. The
   value is saved to EEPROM and survives power cycles. The bottom disk flashes
   **blue three times** to confirm.
4. A capture with no echo, or outside **10–100 cm**, is rejected: the bottom
   disk flashes **red three times** and the old value is kept. (A mis-capture
   that stored 400 cm would leave the device alarming forever.)
5. **30 s without a press**, or another 2 s hold, exits without changing
   anything.

A perfectly parked car therefore sits mid-band — steady red, no flicker, no
blinking. The orange and green thresholds stay at their fixed defaults; the
orange onset auto-raises (to solid-red + 20 cm) only if a large stop distance
would otherwise crowd it.

The stored record carries a magic byte and checksum: a blank EEPROM reads as
"never calibrated" and the compiled default (30 cm) applies, and a record
corrupted by a brown-out during write is detected and discarded rather than
obeyed.

**Do not hold SW1 during upload or the first ~5 s after power-up** — the button
shares the USB D− line, and holding it low blocks the bootloader (see
[hardware.md](hardware.md)).

Idle blanking is suspended while in calibration mode, and any button press
wakes a blanked panel.

## No echo, and idle blanking

**No echo** is treated the same as "beyond 460 cm" — green dot, no arrow. An
earlier draft had the dot pulse to flag a sensor fault; that was dropped, because
an empty garage legitimately produces no echo, so the pulse would run constantly
and signal nothing.

**Idle blanking:** if the filtered distance holds steady, within a small deadband,
for **10 seconds**, the whole panel goes dark. Any larger change lights it again
immediately. Ranging continues while blanked, since the sensor is the only way to
notice the car moving again — but at about **four pings per second**, with the
MCU in **power-down sleep** between pings. The watchdog timer (~0.25 s) wakes it
for each ping, and a button press wakes it instantly via a pin-change interrupt.
A reading that hints the scene changed (the snap filter's candidate stage)
suspends the sleeping and re-pings at the fast gap, so a genuine arrival or
departure is confirmed within ~60 ms of first being seen. Valid readings reach
the sensor's 400 cm limit while the arrow starts at 260 cm, so an arriving car
is detected ~140 cm before the display owes it anything — the wake is
invisible even at driving speed.

Two honest caveats. First, the sleep saves MCU power only: the dark panel's 256
driver chips idle at ~260 mA regardless, which firmware cannot touch — cutting
that would take a high-side switch on the panel supply, and the ATtiny85 has no
spare pin to drive one. Second, `millis()` does not advance during power-down;
nothing the blanked state relies on is timed, so this is harmless, but it is a
constraint on future features.

Blanking applies **in all states, including the blinking alarm** — a deliberate
choice, not an oversight. A car parked inside 10 in is stationary, so the panel
darkens 10 s later and the alarm stops. The driver has already seen it while
moving, and leaving 52 pixels flashing indefinitely would waste power and risk
burn-in. Any movement brings it straight back.
