/*
 * Copyright (c) 2026, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#include <CORE/fs.h>
#include <CORE/hal.h>
#include <interrupts/idt.h>
#include <interrupts/pic.h>
#include <io/debug.h>
#include <io/ps2.h>

#include <INPUT/input.h>
#include <asm.h>

#define PS2_DATA_PORT 0x60
#define PS2_STATUS_PORT 0x64
#define PS2_COMMAND_PORT 0x64

#define PS2_OUTPUT_READY 0x01
#define PS2_INPUT_BUSY 0x02
#define PS2_OUTPUT_MOUSE 0x20

#define PS2_READ_CONFIG 0x20
#define PS2_WRITE_CONFIG 0x60
#define PS2_ENABLE_MOUSE 0xA8
#define PS2_WRITE_MOUSE 0xD4

#define PS2_KEYBOARD_IRQ 0x01
#define PS2_MOUSE_IRQ 0x02
#define PS2_TRANSLATE_KEYBOARD 0x40
#define PS2_MOUSE_CLOCK_OFF 0x20
#define PS2_MOUSE_DEFAULTS 0xF6
#define PS2_MOUSE_REPORTING 0xF4

#define PS2_MOUSE_LEFT_BUTTON 0x01
#define PS2_MOUSE_PACKET_SYNC 0x08
#define PS2_MOUSE_PACKET_OVERFLOW 0xC0

#define PS2_KEYBOARD_IRQ_LINE 1
#define PS2_MOUSE_IRQ_LINE 12
#define PS2_BUFFER_SIZE 256u
#define PS2_BYTE_FROM_MOUSE 0x100u

static vm_task_t _client;
static core_rsrc_handle_t _keyboard, _mouse;
static bool _initialized, _stopping, _stopped;
static uint8_t _packet[3];
static uint8_t _packet_index;
static hal_signal_t *_signal;
static uint16_t _buffer[PS2_BUFFER_SIZE];
static uint32_t _buffer_head, _buffer_count;

static void _write(uint16_t port, uint8_t value)
{
    while ((asm_inb(PS2_STATUS_PORT) & PS2_INPUT_BUSY) != 0)
        asm_pause();
    asm_outb(value, port);
}

static uint8_t _read(void)
{
    while ((asm_inb(PS2_STATUS_PORT) & PS2_OUTPUT_READY) == 0)
        asm_pause();
    return asm_inb(PS2_DATA_PORT);
}

static void _mouse_command(uint8_t command)
{
    _write(PS2_COMMAND_PORT, PS2_WRITE_MOUSE);
    _write(PS2_DATA_PORT, command);
    _read();
}

/* Translated set 1, US layout. */
static const uint32_t _keys[128] = {
    [0x01] = INPUT_KEY_ESCAPE,
    '1',
    '2',
    '3',
    '4',
    '5',
    '6',
    '7',
    '8',
    '9',
    '0',
    '-',
    '=',
    [0x0e] = INPUT_KEY_BACKSPACE,
    INPUT_KEY_TAB,
    [0x10] = 'q',
    'w',
    'e',
    'r',
    't',
    'y',
    'u',
    'i',
    'o',
    'p',
    '[',
    ']',
    [0x1c] = INPUT_KEY_ENTER,
    INPUT_KEY_LEFT_CTRL,
    [0x1e] = 'a',
    's',
    'd',
    'f',
    'g',
    'h',
    'j',
    'k',
    'l',
    ';',
    '\'',
    '`',
    [0x2a] = INPUT_KEY_LEFT_SHIFT,
    '\\',
    [0x2c] = 'z',
    'x',
    'c',
    'v',
    'b',
    'n',
    'm',
    ',',
    '.',
    '/',
    [0x36] = INPUT_KEY_RIGHT_SHIFT,
    INPUT_KEY_PAD_MULTIPLY,
    INPUT_KEY_LEFT_ALT,
    ' ',
    INPUT_KEY_CAPS_LOCK,
    [0x3b] = INPUT_KEY_F1,
    INPUT_KEY_F2,
    INPUT_KEY_F3,
    INPUT_KEY_F4,
    INPUT_KEY_F5,
    INPUT_KEY_F6,
    INPUT_KEY_F7,
    INPUT_KEY_F8,
    INPUT_KEY_F9,
    INPUT_KEY_F10,
    [0x45] = INPUT_KEY_NUM_LOCK,
    INPUT_KEY_SCROLL_LOCK,
    [0x47] = INPUT_KEY_PAD_7,
    INPUT_KEY_PAD_8,
    INPUT_KEY_PAD_9,
    INPUT_KEY_PAD_MINUS,
    INPUT_KEY_PAD_4,
    INPUT_KEY_PAD_5,
    INPUT_KEY_PAD_6,
    INPUT_KEY_PAD_PLUS,
    INPUT_KEY_PAD_1,
    INPUT_KEY_PAD_2,
    INPUT_KEY_PAD_3,
    INPUT_KEY_PAD_0,
    INPUT_KEY_PAD_DECIMAL,
    [0x57] = INPUT_KEY_F11,
    INPUT_KEY_F12,
};

static const uint32_t _extended_keys[128] = {
    [0x1c] = INPUT_KEY_PAD_ENTER,
    INPUT_KEY_RIGHT_CTRL,
    [0x35] = INPUT_KEY_PAD_DIVIDE,
    [0x37] = INPUT_KEY_PRINT_SCREEN,
    INPUT_KEY_RIGHT_ALT,
    [0x47] = INPUT_KEY_HOME,
    INPUT_KEY_UP,
    INPUT_KEY_PAGE_UP,
    [0x4b] = INPUT_KEY_LEFT,
    [0x4d] = INPUT_KEY_RIGHT,
    [0x4f] = INPUT_KEY_END,
    INPUT_KEY_DOWN,
    INPUT_KEY_PAGE_DOWN,
    INPUT_KEY_INSERT,
    INPUT_KEY_DELETE,
    [0x5b] = INPUT_KEY_LEFT_META,
    INPUT_KEY_RIGHT_META,
    INPUT_KEY_MENU,
};

static void _keyboard_byte(uint8_t byte)
{
    static bool extended;
    static uint8_t pause_index;
    static const uint8_t pause_sequence[] = {0xe1, 0x1d, 0x45, 0xe1, 0x9d, 0xc5};
    uint32_t key;

    if (byte == pause_sequence[pause_index]) {
        extended = false;
        if (++pause_index == sizeof(pause_sequence)) {
            pause_index = 0;
            input_send_key(&_client, _keyboard, INPUT_KEY_PAUSE, true);
            input_send_key(&_client, _keyboard, INPUT_KEY_PAUSE, false);
        }
        return;
    }
    pause_index = 0;
    if (byte == 0xe0) {
        extended = true;
        return;
    }
    key = (extended ? _extended_keys : _keys)[byte & 0x7f];
    extended = false;
    if (key)
        input_send_key(&_client, _keyboard, key, (byte & 0x80) == 0);
}

static void _mouse_byte(uint8_t byte)
{
    int dx, dy;
    _packet[_packet_index] = byte;
    if (_packet_index == 0 && (_packet[0] & PS2_MOUSE_PACKET_SYNC) == 0)
        return;
    if (++_packet_index < 3)
        return;

    _packet_index = 0;
    if ((_packet[0] & PS2_MOUSE_PACKET_OVERFLOW) != 0)
        return;

    dx = _packet[1] - ((_packet[0] & 0x10) ? 256 : 0);
    dy = _packet[2] - ((_packet[0] & 0x20) ? 256 : 0);
    input_send_mouse(&_client, _mouse, dx, -dy, (_packet[0] & PS2_MOUSE_LEFT_BUTTON) != 0);
}

static void _irq(interrupt_registers_t *regs)
{
    uint8_t status;
    (void) regs;
    while (((status = asm_inb(PS2_STATUS_PORT)) & PS2_OUTPUT_READY) != 0) {
        uint16_t byte = asm_inb(PS2_DATA_PORT);
        if ((status & PS2_OUTPUT_MOUSE) != 0)
            byte |= PS2_BYTE_FROM_MOUSE;
        if (_buffer_count < PS2_BUFFER_SIZE) {
            _buffer[(_buffer_head + _buffer_count) % PS2_BUFFER_SIZE] = byte;
            ++_buffer_count;
        }
    }
    hal_signal_raise(_signal);
}

static int _next_byte(void)
{
    uintptr_t flags = asm_read_rflags();
    int byte = -1;
    asm_cli();
    if (_buffer_count != 0) {
        byte = _buffer[_buffer_head];
        _buffer_head = (_buffer_head + 1u) % PS2_BUFFER_SIZE;
        _buffer_count--;
    }
    asm_write_rflags(flags);
    return byte;
}

static void _run(void *context)
{
    (void) context;
    while (!__atomic_load_n(&_stopping, __ATOMIC_ACQUIRE)) {
        int byte;
        while ((byte = _next_byte()) >= 0) {
            if ((byte & PS2_BYTE_FROM_MOUSE) != 0)
                _mouse_byte((uint8_t) byte);
            else
                _keyboard_byte((uint8_t) byte);
        }
        hal_signal_wait(_signal, UINT64_MAX);
    }
    __atomic_store_n(&_stopped, true, __ATOMIC_RELEASE);
}

static bool _open(const char *path, core_rsrc_handle_t *handle)
{
    core_rsrc_request_t request
        = {.op = CORE_RSRC_OPEN, .rights = CORE_FS_RIGHT_WRITE, .path = path};
    core_rsrc_result_t result;
    if (core_rsrc_call(&_client, &request, &result, NULL) != CORE_OK)
        return false;
    *handle = result.handle;
    return true;
}

bool ps2_init(core_t *core)
{
    uint8_t configuration;
    _initialized = false;
    if (asm_inb(PS2_STATUS_PORT) == 0xFFU) {
        debug_log("PS/2 controller not present\n");
        return true;
    }
    _client.core = core;
    _signal = hal_signal_create();
    if (_signal == NULL)
        return false;
    if (core_rsrc_task_init(&_client) != CORE_OK || !_open(INPUT_KEYBOARD_PATH, &_keyboard)
        || !_open(INPUT_MOUSE_PATH, &_mouse))
        goto fail;
    while ((asm_inb(PS2_STATUS_PORT) & PS2_OUTPUT_READY) != 0)
        (void) asm_inb(PS2_DATA_PORT);

    _write(PS2_COMMAND_PORT, PS2_ENABLE_MOUSE);
    _write(PS2_COMMAND_PORT, PS2_READ_CONFIG);
    configuration = _read();
    configuration = (configuration | PS2_TRANSLATE_KEYBOARD)
                    & (uint8_t) ~(PS2_MOUSE_CLOCK_OFF | PS2_KEYBOARD_IRQ | PS2_MOUSE_IRQ);
    _write(PS2_COMMAND_PORT, PS2_WRITE_CONFIG);
    _write(PS2_DATA_PORT, configuration);

    _mouse_command(PS2_MOUSE_DEFAULTS);
    _mouse_command(PS2_MOUSE_REPORTING);

    _packet_index = 0;
    _buffer_head = _buffer_count = 0;
    _stopping = _stopped = false;
    if (hal_worker_start(_run, NULL) != CORE_OK)
        goto fail;
    irq_register_handler(PS2_KEYBOARD_IRQ_LINE, _irq);
    irq_register_handler(PS2_MOUSE_IRQ_LINE, _irq);
    _write(PS2_COMMAND_PORT, PS2_WRITE_CONFIG);
    _write(PS2_DATA_PORT, configuration | PS2_KEYBOARD_IRQ | PS2_MOUSE_IRQ);
    uintptr_t flags = asm_read_rflags();
    asm_cli();
    _irq(NULL);
    asm_write_rflags(flags);
    _initialized = true;
    debug_log("PS/2 keyboard and mouse initialized\n");
    return true;
fail:
    core_rsrc_task_destroy(&_client);
    hal_signal_destroy(_signal);
    return false;
}

void ps2_stop(void)
{
    if (!_initialized)
        return;
    pic_set_mask(PS2_KEYBOARD_IRQ_LINE, true);
    pic_set_mask(PS2_MOUSE_IRQ_LINE, true);
    __atomic_store_n(&_stopping, true, __ATOMIC_RELEASE);
    hal_signal_raise(_signal);
    while (!__atomic_load_n(&_stopped, __ATOMIC_ACQUIRE))
        asm_hlt();
    core_rsrc_task_destroy(&_client);
    hal_signal_destroy(_signal);
    debug_log("PS/2 input stopped\n");
}
