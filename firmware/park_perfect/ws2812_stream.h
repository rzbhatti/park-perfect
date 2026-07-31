/*
 * ws2812_stream.h — stream a WS2812B frame from a 1-bit-per-pixel bitmap.
 *
 * WHY THIS EXISTS
 * Every stock NeoPixel library holds 3 bytes per pixel. For this 8x32 panel
 * that is 256 * 3 = 768 bytes, against the ATtiny85's 512 bytes of SRAM. The
 * display only ever needs one colour at a time, so instead of a framebuffer we
 * keep a **1-bit-per-pixel bitmap (32 bytes)** plus a single 3-byte colour, and
 * synthesise the byte stream as it goes out the pin.
 *
 * HOW IT IS SAFE TO DO THAT
 * A WS2812B decodes each bit from the width of its HIGH pulse; the LOW time
 * between bits only has to stay below the latch threshold, which the datasheet
 * puts at >=50 us. So we may pause between pixels to decide the next colour,
 * as long as we stay well under 50 us. Choosing a pointer per pixel costs well
 * under 1 us, so the margin is large.
 *
 * TIMING PROVENANCE
 * The inner loop is the 20-clocks-per-bit sequence from ATTinyCore's
 * tinyNeoPixel (its 15.4–19 MHz case), reproduced instruction for instruction
 * rather than derived afresh — this is hand-cycle-counted code and the
 * validated version is the one worth trusting:
 *
 *     T = 0   PORT = hi          start of bit
 *     T = 5   PORT = hi or lo    bit value decides
 *     T = 13  PORT = lo          end of bit
 *     T = 20  next bit
 *
 * At 16.5 MHz that is 1.212 us per bit, T0H ~= 303 ns and T1H ~= 788 ns —
 * both inside the WS2812B's 400 +/- 150 ns and 800 +/- 150 ns windows.
 *
 * INTERRUPTS
 * Disabled for a whole frame, not per pixel: an interrupt service routine
 * landing mid-frame could stretch a LOW past the 50 us latch and corrupt
 * everything downstream of it. A frame takes about 8 ms, so millis() runs
 * roughly 3% slow while the display is updating. That is deliberate — the only
 * timer in this design is the 10 s idle blank, where 0.3 s of drift is
 * irrelevant, and a clean picture is worth more.
 */

#pragma once
#include <Arduino.h>

#if !defined(NEOPIXELPORT)
#error "NEOPIXELPORT undefined — select an ATTinyCore ATtiny85 board"
#endif

#if (F_CPU < 15400000UL) || (F_CPU > 19000000UL)
#error "ws2812_stream.h carries timing for 15.4–19 MHz only (16.5 MHz DigiSpark)"
#endif

// Emits `count` bytes MSB-first as WS2812B bits. Caller must already have
// interrupts disabled and the pin set as an output.
//
// Two quirks inherited verbatim from tinyNeoPixel — deliberate, do not "fix":
// - [ptr] is post-incremented by the LD inside the asm but declared as an
//   input-only operand. Unsound as a constraint, but the caller never uses
//   ptr after the call, so no live value is clobbered.
// - After the last byte the epilogue's LD reads one byte past the input
//   array. The value is discarded and AVR has no MMU, so it cannot trap.
static void ws2812SendBytes(const uint8_t *bytes, uint16_t count,
                            uint8_t pinMask) {
  volatile uint8_t  *port = &NEOPIXELPORT;
  volatile uint16_t  i    = count;
  volatile uint8_t  *ptr  = (volatile uint8_t *)bytes;
  volatile uint8_t   b    = *ptr++;
  volatile uint8_t   next, bit;
  uint8_t            hi, lo;

  hi   = *port |  pinMask;
  lo   = *port & ~pinMask;
  next = lo;
  bit  = 8;

  // Local numeric labels (1:, 2:) rather than named ones, so the compiler may
  // emit this body more than once without colliding.
  asm volatile(
   "1:"                        "\n\t" // Clk  Pseudocode      (T =  0)
    "st   %a[port],  %[hi]"    "\n\t" // 2    PORT = hi       (T =  2)
    "sbrc %[byte],  7"         "\n\t" // 1-2  if (b & 128)
     "mov  %[next], %[hi]"     "\n\t" // 0-1    next = hi     (T =  4)
    "dec  %[bit]"              "\n\t" // 1    bit--           (T =  5)
    "st   %a[port],  %[next]"  "\n\t" // 2    PORT = next     (T =  7)
    "mov  %[next] ,  %[lo]"    "\n\t" // 1    next = lo       (T =  8)
    "breq 2f"                  "\n\t" // 1-2  if (bit == 0)
    "rol  %[byte]"             "\n\t" // 1    b <<= 1         (T = 10)
    "rjmp .+0"                 "\n\t" // 2    nop nop         (T = 12)
    "nop"                      "\n\t" // 1    nop             (T = 13)
    "st   %a[port],  %[lo]"    "\n\t" // 2    PORT = lo       (T = 15)
    "nop"                      "\n\t" // 1    nop             (T = 16)
    "rjmp .+0"                 "\n\t" // 2    nop nop         (T = 18)
    "rjmp 1b"                  "\n\t" // 2    -> next bit     (T = 20)
   "2:"                        "\n\t" //                      (T = 10)
    "ldi  %[bit]  ,  8"        "\n\t" // 1    bit = 8         (T = 11)
    "ld   %[byte] ,  %a[ptr]+" "\n\t" // 2    b = *ptr++      (T = 13)
    "st   %a[port], %[lo]"     "\n\t" // 2    PORT = lo       (T = 15)
    "nop"                      "\n\t" // 1    nop             (T = 16)
    "sbiw %[count], 1"         "\n\t" // 2    i--             (T = 18)
     "brne 1b"                 "\n"   // 2    if (i) -> byte  (T = 20)
    : [port]  "+e" (port),
      [byte]  "+r" (b),
      [bit]   "+d" (bit),   // "d" (r16-r31), not "r": the LDI above physically
                            // cannot address r0-r15. With "r" this only ever
                            // assembled by allocation luck (found 2026-07-31).
      [next]  "+r" (next),
      [count] "+w" (i)
    : [ptr]    "e" (ptr),
      [hi]     "r" (hi),
      [lo]     "r" (lo));
}

/*
 * Streams `pixelCount` pixels. Every pixel whose bit is set in `bitmap` gets
 * `colourGRB` (wire order for WS2812B is green, red, blue); the rest go dark.
 * Ends with the >=50 us idle the chain needs to latch.
 */
static void ws2812StreamBitmap(const uint8_t *bitmap, uint16_t pixelCount,
                               const uint8_t *colourGRB, uint8_t pin) {
  static uint8_t black[3] = { 0, 0, 0 };   // in RAM: the asm reads it with LD
  const uint8_t pinMask = digitalPinToBitMask(pin);

  const uint8_t sreg = SREG;
  cli();
  for (uint16_t i = 0; i < pixelCount; i++) {
    const bool lit = bitmap[i >> 3] & (uint8_t)(1 << (i & 7));
    ws2812SendBytes(lit ? colourGRB : black, 3, pinMask);
  }
  SREG = sreg;

  delayMicroseconds(60);   // latch
}
