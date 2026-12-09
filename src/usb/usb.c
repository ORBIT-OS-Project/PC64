/*
 * Copyright (c) 2026, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#include "tendril.h"

#include <CORE/fs.h>
#include <CORE/hal.h>
#include <INPUT/input.h>
#include <asm.h>
#include <boot/boot.h>
#include <interrupts/timer.h>
#include <io/debug.h>
#include <libmemory.h>
#include <memory/heap.h>
#include <pci/pci.h>
#include <string.h>
#include <tendril/glue.h>
#include <tendril/hid.h>
#include <tendril/tendril.h>
#include <usb/usb.h>

#define USB_MAX_CONTROLLERS 16U
#define USB_POLL_INTERVAL_MS 4ULL
#define USB_NS_PER_MS 1000000ULL

typedef struct
{
    usb_hc_ctx_t ctx;
    struct tendril_hc *hc;
    int type;
} usb_controller_t;

typedef struct
{
    bool has_abs_pos;
    int32_t last_x;
    int32_t last_y;
} usb_hid_state_t;

static usb_controller_t _controllers[USB_MAX_CONTROLLERS];
static size_t _controller_count;
static vm_task_t _client;
static core_rsrc_handle_t _keyboard;
static core_rsrc_handle_t _mouse;
static bool _client_ready;
static hal_signal_t *_signal;
static bool _worker_started;
static bool _stopping;
static bool _stopped;
static bool _hid_registered;

static const uint32_t _hid_keys[256] = {
    [0x04] = 'a',
    'b',
    'c',
    'd',
    'e',
    'f',
    'g',
    'h',
    'i',
    'j',
    'k',
    'l',
    'm',
    'n',
    'o',
    'p',
    'q',
    'r',
    's',
    't',
    'u',
    'v',
    'w',
    'x',
    'y',
    'z',
    [0x1e] = '1',
    '2',
    '3',
    '4',
    '5',
    '6',
    '7',
    '8',
    '9',
    '0',
    [0x28] = INPUT_KEY_ENTER,
    INPUT_KEY_ESCAPE,
    INPUT_KEY_BACKSPACE,
    INPUT_KEY_TAB,
    ' ',
    '-',
    '=',
    '[',
    ']',
    '\\',
    '\\',
    ';',
    '\'',
    '`',
    ',',
    '.',
    '/',
    INPUT_KEY_CAPS_LOCK,
    INPUT_KEY_F1,
    INPUT_KEY_F2,
    INPUT_KEY_F3,
    INPUT_KEY_F4,
    INPUT_KEY_F5,
    INPUT_KEY_F6,
    INPUT_KEY_F7,
    INPUT_KEY_F8,
    INPUT_KEY_F9,
    INPUT_KEY_F10,
    INPUT_KEY_F11,
    INPUT_KEY_F12,
    INPUT_KEY_PRINT_SCREEN,
    INPUT_KEY_SCROLL_LOCK,
    INPUT_KEY_PAUSE,
    INPUT_KEY_INSERT,
    INPUT_KEY_HOME,
    INPUT_KEY_PAGE_UP,
    INPUT_KEY_DELETE,
    INPUT_KEY_END,
    INPUT_KEY_PAGE_DOWN,
    INPUT_KEY_RIGHT,
    INPUT_KEY_LEFT,
    INPUT_KEY_DOWN,
    INPUT_KEY_UP,
    INPUT_KEY_NUM_LOCK,
    INPUT_KEY_PAD_DIVIDE,
    INPUT_KEY_PAD_MULTIPLY,
    INPUT_KEY_PAD_MINUS,
    INPUT_KEY_PAD_PLUS,
    INPUT_KEY_PAD_ENTER,
    INPUT_KEY_PAD_1,
    INPUT_KEY_PAD_2,
    INPUT_KEY_PAD_3,
    INPUT_KEY_PAD_4,
    INPUT_KEY_PAD_5,
    INPUT_KEY_PAD_6,
    INPUT_KEY_PAD_7,
    INPUT_KEY_PAD_8,
    INPUT_KEY_PAD_9,
    INPUT_KEY_PAD_0,
    INPUT_KEY_PAD_DECIMAL,
    '\\',
    INPUT_KEY_MENU,
    [0xe0] = INPUT_KEY_LEFT_CTRL,
    INPUT_KEY_LEFT_SHIFT,
    INPUT_KEY_LEFT_ALT,
    INPUT_KEY_LEFT_META,
    INPUT_KEY_RIGHT_CTRL,
    INPUT_KEY_RIGHT_SHIFT,
    INPUT_KEY_RIGHT_ALT,
    INPUT_KEY_RIGHT_META,
};

static bool _open_input(const char *path, core_rsrc_handle_t *handle)
{
    core_rsrc_request_t request
        = {.op = CORE_RSRC_OPEN, .rights = CORE_FS_RIGHT_WRITE, .path = path};
    core_rsrc_result_t result;
    if (core_rsrc_call(&_client, &request, &result, NULL) != CORE_OK)
        return false;
    *handle = result.handle;
    return true;
}

static void _hid_attach(struct tendril_hid *hid)
{
    struct tendril_interface *intf = tendril_hid_interface(hid);
    struct tendril_device *dev = intf != NULL ? tendril_interface_device(intf) : NULL;
    const char *product = dev != NULL ? tendril_device_product(dev) : NULL;

    usb_hid_state_t *state = mem_alloc(heap_allocator(), sizeof(usb_hid_state_t));
    if (state != NULL) {
        memset(state, 0, sizeof(*state));
        tendril_hid_set_user(hid, state);
    }

    debug_log(
        "USB HID attached: %s (kinds=0x%x)\n",
        product != NULL ? product : "unknown",
        (uintptr_t) tendril_hid_kinds(hid));
}

static void _hid_detach(struct tendril_hid *hid)
{
    usb_hid_state_t *state = tendril_hid_user(hid);
    if (state != NULL) {
        mem_free(heap_allocator(), state, sizeof(*state));
        tendril_hid_set_user(hid, NULL);
    }
    debug_log("USB HID detached\n");
}

static void _hid_key(struct tendril_hid *hid, uint16_t key, bool pressed, uint8_t modifiers)
{
    (void) hid;
    (void) modifiers;
    if (!_client_ready || key >= 256U)
        return;

    uint32_t mapped = _hid_keys[key];
    if (mapped != 0)
        input_send_key(&_client, _keyboard, mapped, pressed);
}

static int32_t _scale_axis(int32_t value, int32_t min_val, int32_t max_val, int32_t extent)
{
    if (max_val <= min_val || extent <= 1)
        return 0;
    if (value < min_val)
        value = min_val;
    if (value > max_val)
        value = max_val;
    int64_t range = (int64_t) max_val - (int64_t) min_val;
    int64_t offset = (int64_t) value - (int64_t) min_val;
    return (int32_t) ((offset * (extent - 1)) / range);
}

static void _hid_pointer(struct tendril_hid *hid, const struct tendril_hid_pointer_event *ev)
{
    if (!_client_ready || ev == NULL)
        return;

    bool left_pressed = (ev->buttons & 1U) != 0;
    if (!ev->absolute) {
        input_send_mouse(&_client, _mouse, ev->dx, ev->dy, left_pressed);
        return;
    }

    usb_hid_state_t *state = tendril_hid_user(hid);
    if (state == NULL)
        return;
    if (limine_framebuffer_request.response == NULL
        || limine_framebuffer_request.response->framebuffer_count == 0)
        return;

    struct limine_framebuffer *fb = limine_framebuffer_request.response->framebuffers[0];
    int32_t x = _scale_axis(ev->x, ev->x_min, ev->x_max, (int32_t) fb->width);
    int32_t y = _scale_axis(ev->y, ev->y_min, ev->y_max, (int32_t) fb->height);
    int32_t dx = state->has_abs_pos ? x - state->last_x : 0;
    int32_t dy = state->has_abs_pos ? y - state->last_y : 0;
    state->last_x = x;
    state->last_y = y;
    state->has_abs_pos = true;
    input_send_mouse(&_client, _mouse, dx, dy, left_pressed);
}

static const struct tendril_hid_callbacks _hid_callbacks = {
    .attach = _hid_attach,
    .detach = _hid_detach,
    .key = _hid_key,
    .pointer = _hid_pointer,
};

static void _add_pci_controllers_of_type(int target_type)
{
    size_t count = pci_device_count();
    for (size_t i = 0; i < count && _controller_count < USB_MAX_CONTROLLERS; i++) {
        const pci_device_t *dev = pci_get_device(i);
        if (dev == NULL)
            continue;

        uint32_t class_code = ((uint32_t) dev->class_code << 16) | ((uint32_t) dev->subclass << 8)
                              | (uint32_t) dev->prog_if;
        int type;
        if (!tendril_pci_hc_type(class_code, &type) || type != target_type)
            continue;

        usb_controller_t *slot = &_controllers[_controller_count];
        memset(slot, 0, sizeof(*slot));
        slot->ctx.pci_address = dev->address;
        slot->type = type;

        size_t regs_size = 0;
        if (type == TENDRIL_HC_UHCI) {
            const pci_bar_t *bar = &dev->bars[4];
            if (!bar->valid || !bar->is_io || bar->base == 0 || bar->base > 0xFFFFU)
                continue;
            pci_enable_io_space(dev);
            pci_enable_bus_mastering(dev);
            slot->ctx.pio = true;
            slot->ctx.port = (uint16_t) bar->base;
            regs_size = (size_t) bar->size;
        } else {
            const pci_bar_t *bar = &dev->bars[0];
            if (!bar->valid || bar->is_io || bar->size == 0)
                continue;
            pci_enable_memory_space(dev);
            pci_enable_bus_mastering(dev);
            void *mapped = pci_map_bar(dev, 0);
            if (mapped == NULL)
                continue;
            slot->ctx.pio = false;
            slot->ctx.mmio = mapped;
            regs_size = (size_t) bar->size;
        }

        pci_set_interrupts(dev, false);

        struct tendril_hc_config config = {
            .type = type,
            .ctx = &slot->ctx,
            .pci = true,
            .irq = false,
            .quirks = 0,
            .regs_size = regs_size,
        };

        int status = tendril_hc_add(&config, &slot->hc);
        if (status != TENDRIL_OK) {
            debug_log(
                "USB %s controller %x:%x.%u failed: %s\n",
                tendril_hc_type_str(type),
                (uintptr_t) dev->address.bus,
                (uintptr_t) dev->address.device,
                (unsigned int) dev->address.function,
                tendril_status_str(status));
            continue;
        }

        _controller_count++;
        debug_log(
            "USB %s controller added at PCI %x:%x.%u (%lu ports)\n",
            tendril_hc_type_str(type),
            (uintptr_t) dev->address.bus,
            (uintptr_t) dev->address.device,
            (unsigned int) dev->address.function,
            (uint64_t) tendril_hc_num_ports(slot->hc));
    }
}

static void _usb_worker(void *context)
{
    (void) context;
    while (!__atomic_load_n(&_stopping, __ATOMIC_ACQUIRE)) {
        uint64_t next_deadline = UINT64_MAX;
        for (size_t i = 0; i < _controller_count; i++) {
            uint64_t deadline = tendril_hc_poll(_controllers[i].hc);
            if (deadline < next_deadline)
                next_deadline = deadline;
        }

        uint64_t now_ns = tendril_glue_time_ns();
        if (next_deadline <= now_ns)
            continue;

        uint64_t delta_ms = USB_POLL_INTERVAL_MS;
        if (next_deadline != UINT64_MAX) {
            uint64_t rem_ms = (next_deadline - now_ns) / USB_NS_PER_MS;
            if (rem_ms == 0)
                rem_ms = 1;
            if (rem_ms < delta_ms)
                delta_ms = rem_ms;
        }

        hal_signal_wait(_signal, timer_get_ticks() + delta_ms);
    }
    __atomic_store_n(&_stopped, true, __ATOMIC_RELEASE);
}

bool usb_init(core_t *core)
{
    _controller_count = 0;
    _client_ready = false;
    _worker_started = false;
    _stopping = false;
    _stopped = false;
    _signal = NULL;

    usb_clock_init();

    _client.core = core;
    if (core_rsrc_task_init(&_client) != CORE_OK || !_open_input(INPUT_KEYBOARD_PATH, &_keyboard)
        || !_open_input(INPUT_MOUSE_PATH, &_mouse)) {
        core_rsrc_task_destroy(&_client);
        return false;
    }
    _client_ready = true;

    if (!_hid_registered) {
        tendril_hid_register(&_hid_callbacks, 0);
        _hid_registered = true;
    }

    _add_pci_controllers_of_type(TENDRIL_HC_XHCI);
    _add_pci_controllers_of_type(TENDRIL_HC_EHCI);
    _add_pci_controllers_of_type(TENDRIL_HC_OHCI);
    _add_pci_controllers_of_type(TENDRIL_HC_UHCI);

    if (_controller_count == 0) {
        debug_log("USB: no host controllers found\n");
        core_rsrc_task_destroy(&_client);
        _client_ready = false;
        return true;
    }

    _signal = hal_signal_create();
    if (_signal == NULL || hal_worker_start(_usb_worker, NULL) != CORE_OK) {
        for (size_t i = 0; i < _controller_count; i++)
            tendril_hc_remove(_controllers[i].hc);
        _controller_count = 0;
        if (_signal != NULL) {
            hal_signal_destroy(_signal);
            _signal = NULL;
        }
        core_rsrc_task_destroy(&_client);
        _client_ready = false;
        return false;
    }

    _worker_started = true;
    debug_log("USB initialized (%lu controllers)\n", (uint64_t) _controller_count);
    return true;
}

void usb_stop(void)
{
    if (_worker_started) {
        __atomic_store_n(&_stopping, true, __ATOMIC_RELEASE);
        hal_signal_raise(_signal);
        while (!__atomic_load_n(&_stopped, __ATOMIC_ACQUIRE))
            asm_hlt();
        _worker_started = false;
    }

    for (size_t i = 0; i < _controller_count; i++)
        tendril_hc_remove(_controllers[i].hc);
    _controller_count = 0;

    if (_signal != NULL) {
        hal_signal_destroy(_signal);
        _signal = NULL;
    }

    if (_client_ready) {
        core_rsrc_task_destroy(&_client);
        _client_ready = false;
    }
}
