// SPDX-License-Identifier: GPL-2.0-or-later
//
// See ps2kbd.h.
//
// See:
// https://wiki.osdev.org/PS/2_Keyboard
// http://www.vetra.com/scancodes.html

#include "ps2kbd.h"
#include "ps2kbd.pio.h"
#include "hardware/clocks.h"
#include "hardware/gpio.h"
#include "pico/time.h"
#include <string.h>

#ifdef PS2KBD_DEBUG
#include <stdio.h>
#define DBG_PRINTF(...) printf(__VA_ARGS__)
#else
#define DBG_PRINTF(...)
#endif

// What the keyboard says back
#define PS2_ACK          0xFA
#define PS2_RESEND       0xFE
#define PS2_SELF_TEST_OK 0xAA
// and what it is told
#define PS2_SET_LEDS     0xED
#define PS2_RESET        0xFF

// Waiting for the keyboard: to start clocking a command in, for each bit of
// it, and for it to answer a command
#define FIRST_CLOCK_US   20000
#define BIT_US           2000
#define ANSWER_US        50000
// How long the clock is held low to ask to send, at least 100us
#define REQUEST_US       120

#define EVENTS 32
#define SENDS 8

static PIO _pio;
static uint _sm;
static uint _offset;
static uint _data_gpio, _clock_gpio;

// The keys held, a bit for each HID code
static uint32_t _held[8];
static uint8_t _modifiers;
static uint8_t _leds;
static Ps2KbdLayout_e _layout = PS2KBD_LAYOUT_UK;
static uint32_t _errors;

// Where we are in a scan code: after 0xE0, after 0xF0, and how many bytes of
// the Pause key's long sequence are left to skip
static bool _extended, _release;
static uint32_t _pause_skip;

static Ps2KbdEvent_t _events[EVENTS];
static uint32_t _event_in, _event_out;

// The bytes waiting to go to the keyboard, the first of them sent and waiting
// for its answer if _waiting, since _sent_us
static uint8_t _sends[SENDS];
static uint32_t _send_in, _send_out;
static bool _waiting;
static uint32_t _sent_us;

// Scan code set 2 to HID
static const uint8_t _page0[0x84] = {
	[0x01] = HID_KEY_F9, [0x03] = HID_KEY_F5, [0x04] = HID_KEY_F3, [0x05] = HID_KEY_F1,
	[0x06] = HID_KEY_F2, [0x07] = HID_KEY_F12, [0x08] = HID_KEY_F13, [0x09] = HID_KEY_F10,
	[0x0A] = HID_KEY_F8, [0x0B] = HID_KEY_F6, [0x0C] = HID_KEY_F4, [0x0D] = HID_KEY_TAB,
	[0x0E] = HID_KEY_GRAVE, [0x0F] = HID_KEY_KEYPAD_EQUAL, [0x10] = HID_KEY_F14, [0x11] = HID_KEY_ALT_LEFT,
	[0x12] = HID_KEY_SHIFT_LEFT, [0x14] = HID_KEY_CONTROL_LEFT, [0x15] = HID_KEY_Q, [0x16] = HID_KEY_1,
	[0x18] = HID_KEY_F15, [0x1A] = HID_KEY_Z, [0x1B] = HID_KEY_S, [0x1C] = HID_KEY_A,
	[0x1D] = HID_KEY_W, [0x1E] = HID_KEY_2, [0x20] = HID_KEY_F16, [0x21] = HID_KEY_C,
	[0x22] = HID_KEY_X, [0x23] = HID_KEY_D, [0x24] = HID_KEY_E, [0x25] = HID_KEY_4,
	[0x26] = HID_KEY_3, [0x28] = HID_KEY_F17, [0x29] = HID_KEY_SPACE, [0x2A] = HID_KEY_V,
	[0x2B] = HID_KEY_F, [0x2C] = HID_KEY_T, [0x2D] = HID_KEY_R, [0x2E] = HID_KEY_5,
	[0x30] = HID_KEY_F18, [0x31] = HID_KEY_N, [0x32] = HID_KEY_B, [0x33] = HID_KEY_H,
	[0x34] = HID_KEY_G, [0x35] = HID_KEY_Y, [0x36] = HID_KEY_6, [0x38] = HID_KEY_F19,
	[0x3A] = HID_KEY_M, [0x3B] = HID_KEY_J, [0x3C] = HID_KEY_U, [0x3D] = HID_KEY_7,
	[0x3E] = HID_KEY_8, [0x40] = HID_KEY_F20, [0x41] = HID_KEY_COMMA, [0x42] = HID_KEY_K,
	[0x43] = HID_KEY_I, [0x44] = HID_KEY_O, [0x45] = HID_KEY_0, [0x46] = HID_KEY_9,
	[0x48] = HID_KEY_F21, [0x49] = HID_KEY_PERIOD, [0x4A] = HID_KEY_SLASH, [0x4B] = HID_KEY_L,
	[0x4C] = HID_KEY_SEMICOLON, [0x4D] = HID_KEY_P, [0x4E] = HID_KEY_MINUS, [0x50] = HID_KEY_F22,
	[0x52] = HID_KEY_APOSTROPHE, [0x54] = HID_KEY_BRACKET_LEFT, [0x55] = HID_KEY_EQUAL, [0x57] = HID_KEY_F23,
	[0x58] = HID_KEY_CAPS_LOCK, [0x59] = HID_KEY_SHIFT_RIGHT, [0x5A] = HID_KEY_ENTER, [0x5B] = HID_KEY_BRACKET_RIGHT,
	[0x5D] = HID_KEY_EUROPE_1, [0x5F] = HID_KEY_F24, [0x61] = HID_KEY_EUROPE_2, [0x66] = HID_KEY_BACKSPACE,
	[0x69] = HID_KEY_KEYPAD_1, [0x6B] = HID_KEY_KEYPAD_4, [0x6C] = HID_KEY_KEYPAD_7, [0x70] = HID_KEY_KEYPAD_0,
	[0x71] = HID_KEY_KEYPAD_DECIMAL, [0x72] = HID_KEY_KEYPAD_2, [0x73] = HID_KEY_KEYPAD_5, [0x74] = HID_KEY_KEYPAD_6,
	[0x75] = HID_KEY_KEYPAD_8, [0x76] = HID_KEY_ESCAPE, [0x77] = HID_KEY_NUM_LOCK, [0x78] = HID_KEY_F11,
	[0x79] = HID_KEY_KEYPAD_ADD, [0x7A] = HID_KEY_KEYPAD_3, [0x7B] = HID_KEY_KEYPAD_SUBTRACT, [0x7C] = HID_KEY_KEYPAD_MULTIPLY,
	[0x7D] = HID_KEY_KEYPAD_9, [0x7E] = HID_KEY_SCROLL_LOCK, [0x83] = HID_KEY_F7,
};

// and after 0xE0
static uint8_t page1(uint8_t code) {
	switch (code) {
		case 0x11: return HID_KEY_ALT_RIGHT;
		case 0x14: return HID_KEY_CONTROL_RIGHT;
		case 0x1F: return HID_KEY_GUI_LEFT;
		case 0x27: return HID_KEY_GUI_RIGHT;
		case 0x2F: return HID_KEY_APPLICATION;
		case 0x4A: return HID_KEY_KEYPAD_DIVIDE;
		case 0x5A: return HID_KEY_KEYPAD_ENTER;
		case 0x69: return HID_KEY_END;
		case 0x6B: return HID_KEY_ARROW_LEFT;
		case 0x6C: return HID_KEY_HOME;
		case 0x70: return HID_KEY_INSERT;
		case 0x71: return HID_KEY_DELETE;
		case 0x72: return HID_KEY_ARROW_DOWN;
		case 0x74: return HID_KEY_ARROW_RIGHT;
		case 0x75: return HID_KEY_ARROW_UP;
		case 0x7A: return HID_KEY_PAGE_DOWN;
		case 0x7C: return HID_KEY_PRINT_SCREEN;
		case 0x7D: return HID_KEY_PAGE_UP;
		// 0x12 and 0x59 are the shifts some keys pretend to, and are left out
		default: return HID_KEY_NONE;
	}
}

static uint8_t modifier_of(uint8_t key) {
	return key >= HID_KEY_CONTROL_LEFT && key <= HID_KEY_GUI_RIGHT ? (uint8_t)(1u << (key - HID_KEY_CONTROL_LEFT)) : 0;
}

static void queue_event(uint8_t key, bool pressed, bool repeat) {
	const uint32_t next = (_event_in + 1) % EVENTS;
	if (next == _event_out) {
		++_errors;
		return;
	}
	_events[_event_in] = (Ps2KbdEvent_t){ key, _modifiers, pressed, repeat };
	_event_in = next;
}

static void queue_send(uint8_t b) {
	const uint32_t next = (_send_in + 1) % SENDS;
	if (next == _send_out) return;
	_sends[_send_in] = b;
	_send_in = next;
}

static void send_leds(void) {
	queue_send(PS2_SET_LEDS);
	queue_send(_leds);
}

static void release_all(void) {
	for (uint32_t k = 0; k < 256; ++k) {
		if (_held[k / 32] & (1u << (k % 32))) {
			_held[k / 32] &= ~(1u << (k % 32));
			_modifiers &= (uint8_t)~modifier_of((uint8_t)k);
			queue_event((uint8_t)k, false, false);
		}
	}
	_extended = _release = false;
	_pause_skip = 0;
}

// A key going down or up. Held, it comes again and again, as the keyboard
// repeats it, which is passed on as a repeat; the locks only change once.
static void key(uint8_t k, bool pressed) {
	uint32_t* word = &_held[k / 32];
	const uint32_t bit = 1u << (k % 32);
	const bool was = *word & bit;
	if (pressed) {
		*word |= bit;
		_modifiers |= modifier_of(k);
		if (!was) {
			const uint8_t lock = k == HID_KEY_CAPS_LOCK ? PS2KBD_LED_CAPS : k == HID_KEY_NUM_LOCK ? PS2KBD_LED_NUM :
				k == HID_KEY_SCROLL_LOCK ? PS2KBD_LED_SCROLL : 0;
			if (lock) {
				_leds ^= lock;
				send_leds();
			}
		}
	}
	else {
		if (!was) return;
		*word &= ~bit;
		_modifiers &= (uint8_t)~modifier_of(k);
	}
	queue_event(k, pressed, pressed && was);
}

// A byte of a scan code
static void scan(uint8_t b) {
	if (_pause_skip) {
		--_pause_skip;
		return;
	}
	switch (b) {
		case 0xE0:
			_extended = true;
			return;
		case 0xF0:
			_release = true;
			return;
		case 0xE1:
			// Pause sends E1 14 77 E1 F0 14 F0 77 when pressed, and nothing when let go
			_pause_skip = 7;
			queue_event(HID_KEY_PAUSE, true, false);
			queue_event(HID_KEY_PAUSE, false, false);
			return;
		default:
			break;
	}
	const uint8_t k = _extended ? page1(b) : b < sizeof(_page0) ? _page0[b] : HID_KEY_NONE;
	const bool pressed = !_release;
	_extended = _release = false;
	if (k != HID_KEY_NONE) key(k, pressed);
}

// The pins to the PIO, and the state machine started again from the top
static void pio_take(void) {
	pio_gpio_init(_pio, _data_gpio);
	pio_gpio_init(_pio, _clock_gpio);
	pio_sm_set_enabled(_pio, _sm, false);
	pio_sm_clear_fifos(_pio, _sm);
	pio_sm_restart(_pio, _sm);
	pio_sm_exec(_pio, _sm, pio_encode_jmp(_offset));
	pio_sm_set_enabled(_pio, _sm, true);
}

// Pulls a line low, or lets it go high
static void line(uint gpio, bool high) {
	gpio_set_dir(gpio, high ? GPIO_IN : GPIO_OUT);
}

static bool wait_clock(bool high, uint32_t us) {
	const uint32_t start = time_us_32();
	while (gpio_get(_clock_gpio) != high) {
		if (time_us_32() - start > us) return false;
	}
	return true;
}

// Sends a byte to the keyboard, as the host does: holding the clock low to
// stop it, then the data low as the start bit, then letting the clock go, for
// the keyboard to clock in the 8 bits, the parity and the stop bit, after
// which it pulls the data low to say it has it
static bool send(uint8_t b) {
	pio_sm_set_enabled(_pio, _sm, false);
	gpio_set_function(_data_gpio, GPIO_FUNC_SIO);
	gpio_set_function(_clock_gpio, GPIO_FUNC_SIO);
	gpio_put(_data_gpio, 0);
	gpio_put(_clock_gpio, 0);
	line(_clock_gpio, false);
	busy_wait_us(REQUEST_US);
	line(_data_gpio, false);
	line(_clock_gpio, true);

	bool ok = true;
	uint32_t ones = 0;
	for (uint32_t i = 0; i < 10 && ok; ++i) {
		const bool bit = i < 8 ? (b >> i) & 1 : i == 8 ? !(ones & 1) : true;
		if (i < 8) ones += bit;
		ok = wait_clock(false, i ? BIT_US : FIRST_CLOCK_US);
		line(_data_gpio, bit);
		ok = ok && wait_clock(true, BIT_US);
	}
	// The keyboard's acknowledgement
	ok = ok && wait_clock(false, BIT_US);
	const bool acked = ok && !gpio_get(_data_gpio);
	ok = ok && wait_clock(true, BIT_US);
	line(_data_gpio, true);
	line(_clock_gpio, true);
	pio_take();
	DBG_PRINTF("PS/2 sent %02X %s\n", b, ok && acked ? "ok" : "failed");
	return ok && acked;
}

// Sends the next byte waiting, once the last has been answered
static void send_next(void) {
	if (_waiting) {
		if (time_us_32() - _sent_us < ANSWER_US) return;
		// No answer, so on to the next
		_waiting = false;
		_send_out = (_send_out + 1) % SENDS;
	}
	if (_send_out == _send_in) return;
	if (!send(_sends[_send_out])) {
		++_errors;
		_send_out = (_send_out + 1) % SENDS;
		return;
	}
	_waiting = true;
	_sent_us = time_us_32();
}

// A byte from the keyboard: an answer to a command, or part of a scan code
static void received(uint8_t b) {
	DBG_PRINTF("PS/2 received %02X\n", b);
	switch (b) {
		case PS2_ACK:
			if (_waiting) {
				_waiting = false;
				_send_out = (_send_out + 1) % SENDS;
			}
			return;
		case PS2_RESEND:
			// The same again
			_waiting = false;
			return;
		case PS2_SELF_TEST_OK:
			// Reset, or plugged in again: it knows nothing of the lights
			release_all();
			send_leds();
			return;
		case 0x00: case 0xFC: case 0xFD: case 0xEE: case 0xFF:
			// Too many keys, a failed self test, an echo: nothing to do
			return;
		default:
			scan(b);
			return;
	}
}

void ps2kbd_tick(void) {
	while (!pio_sm_is_rx_fifo_empty(_pio, _sm)) {
		// The 11 bits are at the top, the start bit first
		const uint32_t f = pio_sm_get(_pio, _sm) >> 21;
		const uint8_t b = (uint8_t)(f >> 1);
		const uint32_t ones = (uint32_t)__builtin_popcount(f & 0x3fe);
		if ((f & 1) || !(f & 0x400) || !(ones & 1)) {
			// Out of step, or noise: start again, and ask for it again
			DBG_PRINTF("PS/2 bad frame %03lX\n", (unsigned long)f);
			++_errors;
			pio_take();
			_extended = _release = false;
			queue_send(PS2_RESEND);
			break;
		}
		received(b);
	}
	send_next();
}

bool ps2kbd_event(Ps2KbdEvent_t* e) {
	if (_event_out == _event_in) return false;
	*e = _events[_event_out];
	_event_out = (_event_out + 1) % EVENTS;
	return true;
}

bool ps2kbd_held(uint8_t k) {
	return _held[k / 32] & (1u << (k % 32));
}

uint8_t ps2kbd_modifiers(void) {
	return _modifiers;
}

uint8_t ps2kbd_leds(void) {
	return _leds;
}

uint32_t ps2kbd_errors(void) {
	return _errors;
}

void ps2kbd_init(PIO pio, uint data_gpio) {
	_pio = pio;
	_data_gpio = data_gpio;
	_clock_gpio = data_gpio + 1;
	memset(_held, 0, sizeof(_held));
	_modifiers = _leds = 0;
	_event_in = _event_out = _send_in = _send_out = 0;
	_waiting = false;
	_extended = _release = false;
	_pause_skip = 0;

	gpio_pull_up(_data_gpio);
	gpio_pull_up(_clock_gpio);
	_sm = pio_claim_unused_sm(pio, true);
	_offset = pio_add_program(pio, &ps2kbd_rx_program);
	pio_sm_set_consecutive_pindirs(pio, _sm, _data_gpio, 2, false);
	pio_sm_config c = ps2kbd_rx_program_get_default_config(_offset);
	sm_config_set_in_pins(&c, _data_gpio);
	// Shifted in from the left, and pushed at 11 bits
	sm_config_set_in_shift(&c, true, true, 11);
	sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_RX);
	// The keyboard clocks at up to 16.7kHz; at least 8 cycles a clock
	sm_config_set_clkdiv(&c, (float)clock_get_hz(clk_sys) / (8.0f * 16700.0f));
	pio_sm_init(pio, _sm, _offset, &c);
	pio_take();
	queue_send(PS2_RESET);
}

// ----------------------------------------------------------------------------
// Characters

void ps2kbd_set_layout(Ps2KbdLayout_e layout) {
	_layout = layout;
}

// From HID_KEY_1 to HID_KEY_SLASH, as on a US keyboard, without and with shift
static const char _plain[] = "1234567890\r\x1b\b\t -=[]\\#;'`,./";
static const char _shifted[] = "!@#$%^&*()\r\x1b\b\t _+{}|~:\"~<>?";

char ps2kbd_ascii(uint8_t k, uint8_t modifiers) {
	const bool shift = modifiers & (KEYBOARD_MODIFIER_LEFTSHIFT | KEYBOARD_MODIFIER_RIGHTSHIFT);
	const bool uk = _layout == PS2KBD_LAYOUT_UK;
	if (k >= HID_KEY_A && k <= HID_KEY_Z) {
		const bool upper = shift != ((_leds & PS2KBD_LED_CAPS) != 0);
		return (char)((upper ? 'A' : 'a') + (k - HID_KEY_A));
	}
	if (k >= HID_KEY_1 && k <= HID_KEY_SLASH) {
		if (uk && shift) {
			// Where the UK keyboard differs
			switch (k) {
				case HID_KEY_2: return '"';
				case HID_KEY_3: return 0; // the pound sign, not in ASCII
				case HID_KEY_APOSTROPHE: return '@';
				case HID_KEY_GRAVE: return 0; // the not sign
				case HID_KEY_EUROPE_1: return '~';
				default: break;
			}
		}
		return (shift ? _shifted : _plain)[k - HID_KEY_1];
	}
	if (k == HID_KEY_EUROPE_2) return shift ? '|' : '\\';
	if (k == HID_KEY_KEYPAD_ENTER) return '\r';
	if (k == HID_KEY_KEYPAD_DIVIDE) return '/';
	if (k == HID_KEY_KEYPAD_MULTIPLY) return '*';
	if (k == HID_KEY_KEYPAD_SUBTRACT) return '-';
	if (k == HID_KEY_KEYPAD_ADD) return '+';
	if (_leds & PS2KBD_LED_NUM) {
		if (k >= HID_KEY_KEYPAD_1 && k <= HID_KEY_KEYPAD_9) return (char)('1' + (k - HID_KEY_KEYPAD_1));
		if (k == HID_KEY_KEYPAD_0) return '0';
		if (k == HID_KEY_KEYPAD_DECIMAL) return '.';
	}
	return 0;
}
