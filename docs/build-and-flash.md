# Building and flashing

## 1. Install the core

Arduino IDE → *Settings / Preferences* → **Additional Boards Manager URLs**:

```
http://drazzy.com/package_drazzy.com_index.json
```

Then *Boards Manager* → search **ATTinyCore** → Install. Roughly 120 MB, since it
pulls avr-gcc, avrdude and micronucleus with it.

Adding the URL does **not** install anything on its own — the Install step is
separate, and it is easy to think you are done after pasting the URL.

## 2. Select the board

**Tools → Board → ATTinyCore → ATtiny85 (Micronucleus / DigiSpark)**

Leave the board options alone. The defaults are what this firmware expects:

| Option | Required value | Why |
| --- | --- | --- |
| Clock | **16.5 MHz, tuned off USB** | `delay`, `pulseIn` and the WS2812B assembly are all calibrated to this |
| Reset Pin | **Reset** | *GPIO* burns the `RSTDISBL` fuse and permanently ends USB re-flashing |
| millis()/micros() | **Enabled** | the idle-blank and blink timers need it |
| LTO | Enabled | fine either way |

The Clock setting is not cosmetic. `ws2812_stream.h` refuses to compile outside
15.4–19 MHz, and the distance arithmetic assumes the same clock.

## 3. Flash it

Open `firmware/park_perfect/park_perfect.ino` and press **Upload**.

**The order matters, and it is backwards from every other Arduino board:**

1. Press **Upload** with the board **unplugged**.
2. Wait for the console to print `Please plug in the device`.
3. **Now** plug the board in.

The micronucleus bootloader only listens for about **5 seconds after power-up**.
Plug in first and compilation can outlast that window, so the bootloader has
already handed off to the running sketch by the time the uploader starts looking.

### If the upload fails

`Device search timed out!` is the usual symptom, and it almost always means the
window was missed. In order of what to try:

- **Reset while the uploader is already waiting.** Leave the board plugged in,
  press Upload, and when it says it is waiting, briefly touch **P5 to GND** with a
  jumper. P5 is RESET, active low, so that is exactly what a reset button does —
  the chip restarts, the bootloader comes up, and the waiting uploader catches it
  immediately. No window to hit.
- **Plug directly into the computer**, not through a hub or dock. This board's USB
  is a software implementation (V-USB) running at low speed, and it is notably
  unreliable through USB3 hubs and docks.
- **Disconnect the sensor's 5 V** for the attempt, so the supply is clean while
  USB enumerates.
- **Do not press SW1** during upload — P3 is USB D−, and holding it low blocks
  enumeration entirely.

On a **factory-fresh board the flash is empty**, so the bootloader stays resident
indefinitely and uploads are easy. Once you have flashed anything, the 5 second
window applies from then on. That change catches people on their second upload.

### If the upload *succeeds* but the device plays dead

**Micronucleus does not read back and verify what it writes.** A write that
glitches partway through still ends with a normal-looking success message, but
leaves a corrupted sketch — the board powers up, the bootloader runs, and then
nothing happens. On this device that looks like a completely dark panel, which
is easy to misread as a hardware fault or a firmware bug.

So before debugging anything else after an upload, **re-flash once**. It costs
30 seconds and rules out a corrupted write. (This has happened in practice: a
routine firmware update came up completely dark, survived a full round of
hardware checks, and was cured by simply flashing the same binary again.)

## Bring-up sequence

If you are building one from scratch, flash these in order rather than going
straight to the finished firmware. Each proves one subsystem, so a failure tells
you where the problem is instead of leaving you with a dark panel and no
information. Details in [../firmware/bringup/README.md](../firmware/bringup/README.md).

1. **`bringup/blink_test`** — bare board. Proves the board, bootloader and
   toolchain, and reveals whether your on-board LED is on P1 or P0.
2. **`bringup/hcsr04_test`** — add the sensor. Reports distance by blink rate on
   the on-board LED, so no display is needed yet.
3. **`bringup/ws2812_layout_test`** — add the panel. Measures its pixel order,
   which you need before any geometry will be correct.
4. **`park_perfect`** — the real thing.

## Command-line builds

The IDE bundles `arduino-cli`, which is handy for checking that something compiles
without opening the GUI:

```bash
CLI="/Applications/Arduino IDE.app/Contents/Resources/app/lib/backend/resources/arduino-cli"
"$CLI" compile --fqbn ATTinyCore:avr:attinyx5micr firmware/park_perfect
```

Expect about 3054 bytes of flash and 129 bytes of RAM.

Uploading from the command line is a different matter: micronucleus needs direct
USB access, which may require elevated privileges depending on your OS and how it
handles unclaimed USB devices. If it cannot find a board that is demonstrably
enumerated, use the IDE — it is a signed application and generally has the access
it needs.
