"""Park Perfect -- schematic generator.

Draws the circuit documented in docs/hardware.md, following the I/O pin map:

    P0 (PB0, pin 5) -> WS2812B DIN (through a 330 ohm series resistor)
    P1 (PB1, pin 6) -> HC-SR04 TRIG (digital output, ultrasonic burst)
                       NOTE: the module's on-board LED + 1k sits on this net,
                       which is why TRIG lives here -- an output pin we own
    P2 (PB2, pin 7) -> HC-SR04 ECHO (digital input, pulse width)
    P3 (PB3, pin 2) -> push button to GND; P3 is USB D- and already carries a
                       1.5k pull-up to +5V, so the open switch idles HIGH
    P4 (PB4, pin 3) -> USB D+ : reserved, no connect
    P5 (PB5, pin 1) -> RESET only: power-on-reset RC, never used as digital I/O

The right-hand pins are laid out in that order so no two nets have to cross.

Requires schemdraw (tested with 0.23) on Python 3.10 or newer:

    pip install schemdraw

Run from anywhere -- output paths resolve relative to this file, not the caller's
working directory:

    python3 hardware/schematic-draw.py   ->  docs/images/circuit.svg (+ .png)
"""

from pathlib import Path

import schemdraw
import schemdraw.elements as elm
from schemdraw.elements import IcPin

# hardware/schematic-draw.py -> repo root -> docs/images
OUT_DIR = Path(__file__).resolve().parent.parent / 'docs' / 'images'

schemdraw.config(unit=2.0, fontsize=12, lw=1.6)

GREY = '#5a5a5a'
PITCH = 4.0        # vertical distance between MCU signal rows
PERI_X = 13.0      # where the peripheral blocks start

d = schemdraw.Drawing(show=False)


def note(xy, text, size=10, halign='center'):
    """Small grey annotation."""
    d.add(elm.Label().at(xy).label(text, fontsize=size, color=GREY,
                                   halign=halign))


# ------------------------------------------------------------------ MCU -----
mcu = elm.Ic(
    pins=[
        IcPin(name='VCC', pin='8', side='left', slot='4/4'),
        IcPin(name='P5', pin='1', side='left', slot='3/4'),
        IcPin(name='P4', pin='3', side='left', slot='2/4'),
        IcPin(name='GND', pin='4', side='left', slot='1/4'),
        IcPin(name='P2', pin='7', side='right', slot='4/4'),
        IcPin(name='P1', pin='6', side='right', slot='3/4'),
        IcPin(name='P3', pin='2', side='right', slot='2/4'),
        IcPin(name='P0', pin='5', side='right', slot='1/4'),
    ],
    w=8.0,
    pinspacing=PITCH,
    edgepadH=1.2,
    leadlen=1.0,
).right().at((0, 0)).anchor('center')
d += mcu

# Part label placed in the clear band between the P2 and P1 rows.
d.add(elm.Label().at((mcu.center[0], mcu.P2[1] - PITCH / 2)).label(
    'ATtiny85\nDigispark\nUSB-C\n(U1)', fontsize=13))

d += elm.Line().at(mcu.VCC).left().length(1.5)
d += elm.Vdd().label('+5V')
d += elm.Line().at(mcu.GND).left().length(1.5)
d += elm.Ground()

note((mcu.center[0], mcu.P0[1] - 2.6),
     'On-board USB: P3 = D-, P4 = D+ (68R series, 3.6V zener each).\n'
     'Neither pin may drive a load while USB is enumerating.')

# --------------------------------------------------- Power-on reset (P5) ----
# 10k pull-up + 100nF to GND holds RESET low at power-up, then releases it.
# P5 is RESET-only here: driving it as I/O would lock out USB re-flashing.
d += elm.Line().at(mcu.P5).left().length(3.5)
por = d.here
d += elm.Resistor().up().length(3.6).label('R1\n10k')
d += elm.Vdd().label('+5V')
d += elm.Capacitor().at(por).down().length(3.6).label('C1\n100nF', loc='bottom')
d += elm.Ground()
d += elm.Dot().at(por)
note((por[0] - 0.6, por[1] + 0.7), 'power-on\nreset', halign='right')

# ------------------------------------------------ P4 reserved for USB D+ ----
d += elm.Line().at(mcu.P4).left().length(1.2).dot(open=True)
note((mcu.P4[0] - 1.4, mcu.P4[1] - 2.0),
     'P4 = USB D+\nreserved, no connect')

# ----------------------------------------------------- HC-SR04 (P2 / P1) ----
# ECHO sits on the upper row and TRIG on the lower one, matching the MCU's
# P2/P1 order, so both nets run dead straight.
sr04 = elm.Ic(
    pins=[
        IcPin(name='ECHO', side='left', slot='2/2'),
        IcPin(name='TRIG', side='left', slot='1/2'),
        IcPin(name='VCC', side='right', slot='2/2'),
        IcPin(name='GND', side='right', slot='1/2'),
    ],
    w=4.6,
    pinspacing=PITCH,
    edgepadH=1.2,
    leadlen=1.0,
    label='HC-SR04\nultrasonic\nrange finder',
    lblsize=12,
).right().at((PERI_X, mcu.P2[1])).anchor('ECHO')
d += sr04

d += elm.Line().at(mcu.P2).to(sr04.ECHO)
d += elm.Line().at(mcu.P1).to(sr04.TRIG)
note(((mcu.P2[0] + sr04.ECHO[0]) / 2, mcu.P2[1] + 0.6), 'ECHO')
note(((mcu.P1[0] + sr04.TRIG[0]) / 2, mcu.P1[1] + 0.6), 'TRIG')

d += elm.Line().at(sr04.VCC).right().length(1.4).up().length(1.6)
d += elm.Vdd().label('+5V')
d += elm.Line().at(sr04.GND).right().length(1.4).down().length(1.6)
d += elm.Ground()

# ------------------------------------------- On-board LED, tapped off P1 ----
# LED1 + 1k to GND is hard-wired to P1 inside the module. TRIG is assigned here
# precisely because of that: the pin is an MCU output, so the firmware can blink
# LED1 as the distance indicator. The stray bursts from holding TRIG high for
# the LED's "on" phase are ignored.
led_tap = (mcu.P1[0] + 2.0, mcu.P1[1])
d += elm.Dot().at(led_tap)
d += elm.Line().at(led_tap).down().length(2.0)
d += elm.Resistor().right().length(2.6).label('R3\n1k')
d += elm.LED().right().length(2.0).label('LED1')
d += elm.Line().right().length(0.8)
d += elm.Ground()
note((led_tap[0] + 4.2, led_tap[1] - 0.5),
     'on-board LED1 shares the TRIG net')

# -------------------------------------------------------- Push button (P3) --
d += elm.Line().at(mcu.P3).right().length(2.4)
d += elm.Button().right().length(3.2).label('SW1\nset threshold')
d += elm.Line().right().length(1.0)
d += elm.Ground()
note((mcu.P3[0] + 4.2, mcu.P3[1] - 1.7),
     "P3's on-board 1.5k USB pull-up holds this line\n"
     'high, so the open switch reads HIGH and a press\n'
     'reads LOW. Do not hold it down during upload.')

# --------------------------------------------------------- WS2812B (P0) -----
d += elm.Resistor().at(mcu.P0).right().length(3.4).label('R2\n330')
d += elm.Line().right().to((PERI_X, mcu.P0[1]))

ws = elm.Ic(
    pins=[
        IcPin(name='DIN', side='left', slot='2/2'),
        IcPin(name='GND', side='left', slot='1/2'),
        IcPin(name='+5V', side='right', slot='2/2'),
        IcPin(name='DOUT', side='right', slot='1/2'),
    ],
    w=4.6,
    pinspacing=2.8,
    edgepadH=1.0,
    leadlen=1.0,
    label='WS2812B\nLED bar',
    lblsize=12,
).right().at((PERI_X, mcu.P0[1])).anchor('DIN')
d += ws

d += elm.Line().at(ws['+5V']).right().length(2.4)
ws_rail = d.here
d += elm.Line().right().length(1.6)
d += elm.Vdd().label('+5V')
d += elm.Line().at(ws.GND).left().length(1.4).down().length(1.6)
d += elm.Ground()
d += elm.Line().at(ws.DOUT).right().length(1.6).dot(open=True)
note((ws.DOUT[0] + 4.2, ws.DOUT[1]), 'to next pixel')

# Bulk cap right at the pixel string's supply -- WS2812B current spikes
d += elm.Dot().at(ws_rail)
d += elm.Capacitor2(polar=True).at(ws_rail).down().length(3.0).label(
    'C2\n1000uF', loc='bottom')
d += elm.Ground()

# ---------------------------------------------------------- Power supply ----
reg = elm.Ic(
    pins=[
        IcPin(name='IN+', side='left', slot='2/2'),
        IcPin(name='IN-', side='left', slot='1/2'),
        IcPin(name='OUT+', side='right', slot='2/2'),
        IcPin(name='OUT-', side='right', slot='1/2'),
    ],
    w=5.2,
    pinspacing=3.0,
    edgepadH=1.2,
    leadlen=1.0,
    label='S09\nbuck-boost\nregulator',
    lblsize=12,
).right().at((mcu.GND[0] - 12.0, mcu.GND[1] - 9.0)).anchor('IN+')
d += reg

# 5-15V DC adapter (or the optional battery pack) in
d += elm.Line().at(reg['IN+']).left().length(2.4)
jack_top = d.here
d += elm.Line().at(reg['IN-']).left().length(2.4)
jack_bot = d.here
d += elm.SourceV().at(jack_bot).to(jack_top).label('J1\n5-15V DC')
d += elm.Ground().at(jack_bot)

# regulated +5V rail out
d += elm.Line().at(reg['OUT+']).right().length(2.6)
rail = d.here
d += elm.Capacitor2(polar=True).down().length(3.0).label('C3\n100uF', loc='bottom')
d += elm.Ground()
d += elm.Dot().at(rail)
d += elm.Line().at(rail).up().length(2.0)
d += elm.Vdd().label('+5V')
d += elm.Line().at(reg['OUT-']).right().length(1.4).down().length(1.4)
d += elm.Ground()
note((reg.center[0], reg.center[1] + 5.2),
     'Power supply: 5-15V adapter (or battery pack)\n'
     'down/up-converted to the +5V rail that feeds\n'
     'the MCU, the sensor and the LED bar')

# ----------------------------------------------------------------- Title ----
d.add(elm.Label().at((mcu.center[0] + 6.0, mcu.P2[1] + 4.5)).label(
    'Garage Parking Sensor Indicator', fontsize=18))

OUT_DIR.mkdir(parents=True, exist_ok=True)
d.save(str(OUT_DIR / 'circuit.svg'))
d.save(str(OUT_DIR / 'circuit.png'), dpi=180)
print(f'wrote circuit.svg and circuit.png to {OUT_DIR}')
