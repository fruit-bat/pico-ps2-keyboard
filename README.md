# pico-ps2-keyboard
A PS/2 keyboard on a Raspberry Pi Pico (RP2040 or RP2350), in C.

**Work in progress:** not yet working on hardware. The first try, with the
keyboard on 3.3 V, read nothing, and is still to be looked into.

- Reads the keyboard with a PIO state machine, checking each frame's start,
  parity and stop bits, and asking for it again if one is bad.
- Turns scan code set 2 into HID key codes, as a USB keyboard sends, so the
  same code can handle both. The codes are in `ps2kbd_hid.h`, the same as
  tinyusb's, without needing tinyusb.
- Sends commands to the keyboard: it is reset when started, and the Caps, Num
  and Scroll Lock lights follow those keys.
- Keeps which keys are held, and queues the presses and releases, with the
  keyboard's repeats passed on for typing.
- Turns keys into characters, for UK or US layouts.

It grew out of the reader in [pico-emu-utils](https://github.com/fruit-bat/pico-emu-utils),
which only read the keyboard.

## Wiring
Two GPIOs, the data on one and the clock on the next. The library only ever
pulls a line low or lets it go, with the GPIO's pull-up holding it high, so
it never drives a line high against the keyboard.

A PS/2 keyboard is a 5 V device with 5 V pull-ups of its own. Many run on
3.3 V, which needs no level shifting; otherwise use level shifters, or
series resistors with the RP2350's 5 V tolerant GPIOs.

| PS/2 (mini-DIN 6) | Pico |
|---|---|
| 1 Data | data GPIO, e.g. 0 |
| 5 Clock | the next GPIO, e.g. 1 |
| 4 +5 V | 3V3 or VBUS (see above) |
| 3 Ground | GND |

## Use
Add it to a CMake project:
```
add_subdirectory(${PICO_FOLDER}/pico-ps2-keyboard "${CMAKE_CURRENT_BINARY_DIR}/pico-ps2-keyboard")
target_link_libraries(my_app pico_ps2_keyboard)
```
and then:
```
#include "ps2kbd.h"

  ps2kbd_init(pio0, 0);        // data on GPIO 0, clock on 1

  for (;;) {
    ps2kbd_tick();             // often, such as once a frame
    Ps2KbdEvent_t e;
    while (ps2kbd_event(&e)) {
      const char c = e.pressed ? ps2kbd_ascii(e.key, e.modifiers) : 0;
      ...
    }
    if (ps2kbd_held(HID_KEY_SPACE)) ...
  }
```
`ps2kbd_tick` sends any command waiting, which takes a millisecond or two,
so the lights change a moment after their keys are pressed.

Build with `PS2KBD_DEBUG` defined to print what goes back and forth.
