// A PS/2 keyboard on two GPIOs, data and the clock on the one after it.
//
// The keyboard's frames are read by a PIO state machine, checked, and turned
// from scan code set 2 into HID key codes, as a USB keyboard would send. The
// keys held can be asked for at any time, and the presses and releases are
// queued as events. Commands go the other way by the CPU, briefly taking the
// pins from the PIO: the keyboard is reset when started, and the Caps, Num
// and Scroll Lock lights follow those keys.
//
// The lines are only ever pulled low or let go, so they are never driven
// high against the keyboard; the GPIOs' pull-ups hold them high otherwise.
//
// Basic use:
//
//   ps2kbd_init(pio0, 0);                // data on GPIO 0, clock on 1
//   ...
//   ps2kbd_tick();                       // often, such as once a frame
//   Ps2KbdEvent_t e;
//   while (ps2kbd_event(&e)) {
//     const char c = e.pressed ? ps2kbd_ascii(e.key, e.modifiers) : 0;
//     ...
//   }
//   if (ps2kbd_held(HID_KEY_SPACE)) ...
#pragma once

#include "hardware/pio.h"
#include "ps2kbd_hid.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The lock lights, as the keyboard takes them
#define PS2KBD_LED_SCROLL 0x01
#define PS2KBD_LED_NUM    0x02
#define PS2KBD_LED_CAPS   0x04

// A key going down or up, with the modifiers held after it. Held, the
// keyboard repeats a key, which comes as pressed again, with repeat set.
typedef struct {
	uint8_t key;       // HID_KEY_...
	uint8_t modifiers; // KEYBOARD_MODIFIER_...
	bool pressed;
	bool repeat;
} Ps2KbdEvent_t;

// The layouts ps2kbd_ascii knows
typedef enum {
	PS2KBD_LAYOUT_UK = 0,
	PS2KBD_LAYOUT_US
} Ps2KbdLayout_e;

// Starts reading the keyboard with a state machine of pio, data on
// data_gpio and the clock on the GPIO after it, and resets the keyboard
void ps2kbd_init(PIO pio, uint data_gpio);

// Takes what the keyboard has sent, and sends it what is waiting to go.
// Sending a command takes a millisecond or two, now and then.
void ps2kbd_tick(void);

// The next key event, returning false if there are none
bool ps2kbd_event(Ps2KbdEvent_t* e);
// Whether a key is held now
bool ps2kbd_held(uint8_t key);
// The modifiers held now
uint8_t ps2kbd_modifiers(void);
// The lock lights that are on, PS2KBD_LED_...
uint8_t ps2kbd_leds(void);

// The character a key makes with the modifiers and Caps Lock, as on the
// layout, or 0 if none; Enter is '\r', Backspace '\b', Tab '\t', Escape 27
void ps2kbd_set_layout(Ps2KbdLayout_e layout);
char ps2kbd_ascii(uint8_t key, uint8_t modifiers);

// How many frames were bad, and how many keys went from overflowing queues,
// for finding trouble
uint32_t ps2kbd_errors(void);

#ifdef __cplusplus
}
#endif
