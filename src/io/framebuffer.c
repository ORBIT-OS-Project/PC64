/*
 * Copyright (c) 2026, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#include <CORE/hal.h>
#include <CORE/rsmgr.h>
#include <GFX/display.h>
#include <boot/boot.h>
#include <io/debug.h>
#include <io/framebuffer.h>
#include <limine.h>
#include <limits.h>

#include <string.h>

typedef struct
{
    mem_allocator_t allocator;
    size_t size;
    uint8_t *buffer;
    uint32_t scale, mode_count;
    display_settings_t modes[];
} _display_t;

static hal_lock_t _lock;

static bool _rgb_channel_fits(uint8_t shift, uint8_t size, uint16_t bpp)
{
    return size > 0 && size <= 8 && shift + size <= bpp;
}

static bool _settings(const struct limine_framebuffer *fb, display_settings_t *settings)
{
    uint16_t bpp = fb->bpp;

    if (fb->memory_model != LIMINE_FRAMEBUFFER_RGB || fb->width == 0 || fb->width > INT32_MAX
        || fb->height == 0 || fb->height > INT32_MAX || fb->pitch > UINT32_MAX)
        return false;
    if (bpp != 8 && bpp != 15 && bpp != 16 && bpp != 24 && bpp != 32)
        return false;
    if (fb->pitch < fb->width * ((bpp + 7u) / 8u)
        || !_rgb_channel_fits(fb->red_mask_shift, fb->red_mask_size, bpp)
        || !_rgb_channel_fits(fb->green_mask_shift, fb->green_mask_size, bpp)
        || !_rgb_channel_fits(fb->blue_mask_shift, fb->blue_mask_size, bpp))
        return false;

    memset(settings, 0, sizeof(*settings));
    settings->mode = DISPLAY_MODE_TRUECOLOR;
    settings->width = fb->width;
    settings->height = fb->height;
    settings->pitch = fb->pitch;
    settings->bpp = bpp;
    settings->scale = 1;
    settings->format.truecolor.red_shift = fb->red_mask_shift;
    settings->format.truecolor.red_size = fb->red_mask_size;
    settings->format.truecolor.green_shift = fb->green_mask_shift;
    settings->format.truecolor.green_size = fb->green_mask_size;
    settings->format.truecolor.blue_shift = fb->blue_mask_shift;
    settings->format.truecolor.blue_size = fb->blue_mask_size;

    return true;
}

static core_status_t _resolve(
    void *context, vm_task_t *caller, const char *path, void **resource, core_rsrc_kind_t *kind)
{
    if (caller->program != NULL)
        return CORE_ERROR_PERMISSION_DENIED;
    if (*path != '\0' && strcmp(path, "/") != 0)
        return CORE_ERROR_NOT_FOUND;
    *resource = context;
    *kind = CORE_RSRC_KIND_RESOURCE;
    return CORE_OK;
}

static core_status_t _control(
    core_rsrc_job_t *job,
    void *context,
    vm_task_t *caller,
    void *resource,
    uint32_t op,
    const void *input,
    uint32_t input_size,
    uint32_t max_bytes,
    void **out_bytes,
    uint32_t *out_size)
{
    _display_t *display = context;
    display_settings_t settings;
    uint64_t offset;
    uint32_t size, value;
    size_t capacity;
    core_status_t status = CORE_OK;
    (void) caller;
    (void) resource;

    settings = display->modes[0];
    settings.scale = __atomic_load_n(&display->scale, __ATOMIC_RELAXED);
    switch (op) {
    case DISPLAY_OP_MODE_INFO:
    case DISPLAY_OP_AVAILABLE_MODES:
        if (input_size != 0)
            return CORE_ERROR_INVALID_ARGUMENT;
        return op == DISPLAY_OP_MODE_INFO
                   ? core_rsrc_copy_out(job, &settings, sizeof(settings), out_bytes, out_size)
                   : core_rsrc_copy_out(
                         job,
                         display->modes,
                         display->mode_count * sizeof(*display->modes),
                         out_bytes,
                         out_size);
    case DISPLAY_OP_SET_SCALE:
    case DISPLAY_OP_SET_MODE:
        if (input_size != sizeof(value))
            return CORE_ERROR_INVALID_ARGUMENT;
        memcpy(&value, input, sizeof(value));
        if (op == DISPLAY_OP_SET_MODE)
            return value < display->mode_count ? CORE_ERROR_NOT_SUPPORTED : CORE_ERROR_OUT_OF_RANGE;
        if (value == 0 || value > INT_MAX)
            return CORE_ERROR_INVALID_ARGUMENT;
        __atomic_store_n(&display->scale, value, __ATOMIC_RELAXED);
        return CORE_OK;
    case DISPLAY_OP_READ:
    case DISPLAY_OP_WRITE:
        if (input_size < sizeof(offset) || (op == DISPLAY_OP_READ && input_size != sizeof(offset)))
            return CORE_ERROR_INVALID_ARGUMENT;
        memcpy(&offset, input, sizeof(offset));
        capacity = (size_t) settings.pitch * settings.height;
        if (offset > capacity)
            return CORE_ERROR_OUT_OF_RANGE;
        size = op == DISPLAY_OP_READ ? max_bytes : input_size - sizeof(offset);
        if (size > capacity - offset) {
            if (op == DISPLAY_OP_WRITE)
                return CORE_ERROR_OUT_OF_RANGE;
            size = (uint32_t) (capacity - offset);
        }
        if (size == 0)
            return CORE_OK;
        hal_lock_acquire(&_lock);
        if (op == DISPLAY_OP_READ)
            status = core_rsrc_copy_out(job, display->buffer + offset, size, out_bytes, out_size);
        else
            memcpy(display->buffer + offset, (const uint8_t *) input + sizeof(offset), size);
        hal_lock_release(&_lock);
        return status;
    default:
        return CORE_ERROR_NOT_SUPPORTED;
    }
}

static core_status_t _describe(
    core_rsrc_job_t *job, void *context, void *resource, void **bytes, uint32_t *size)
{
    return _control(
        job, context, NULL, resource, DISPLAY_OP_MODE_INFO, NULL, 0, UINT32_MAX, bytes, size);
}

static void _destroy(void *context)
{
    _display_t *display = context;
    mem_free(display->allocator, display, display->size);
}

bool framebuffer_mount_displays(core_t *core)
{
    static const core_rsrc_ops_t ops
        = {.resolve = _resolve, .describe = _describe, .control = _control, .destroy = _destroy};
    const struct limine_framebuffer_response *response = limine_framebuffer_request.response;
    uint64_t index;
    if (response == NULL || response->framebuffer_count == 0
        || response->framebuffer_count > UINT32_MAX)
        return false;
    for (index = 0; index < response->framebuffer_count; ++index) {
        struct limine_framebuffer *fb = response->framebuffers[index];
        display_settings_t settings;
        _display_t *display;
        char path[] = "device://display/0000000000";
        char *digits = path + sizeof(path) - 1u;
        uint32_t number = (uint32_t) index;
        uint64_t count;
        uint64_t i;
        core_status_t status;
        if (fb == NULL || fb->address == NULL || !_settings(fb, &settings)) {
            if (index == 0)
                return false;
            continue;
        }
        count = response->revision >= 1 ? fb->mode_count : 0;
        if (count >= (UINT32_MAX - sizeof(*display)) / sizeof(*display->modes))
            return false;
        size_t size = sizeof(*display) + (size_t) (count + 1u) * sizeof(*display->modes);
        display = mem_alloc(core_allocator(core), size);
        if (display == NULL)
            return false;
        display->allocator = core_allocator(core);
        display->size = size;
        display->scale = settings.scale;
        display->buffer = fb->address;
        display->mode_count = 1;
        display->modes[0] = settings;
        for (i = 0; i < count; ++i) {
            const struct limine_video_mode *mode = fb->modes[i];
            struct limine_framebuffer candidate = {0};
            candidate.width = mode->width;
            candidate.height = mode->height;
            candidate.pitch = mode->pitch;
            candidate.bpp = mode->bpp;
            candidate.memory_model = mode->memory_model;
            candidate.red_mask_shift = mode->red_mask_shift;
            candidate.red_mask_size = mode->red_mask_size;
            candidate.green_mask_shift = mode->green_mask_shift;
            candidate.green_mask_size = mode->green_mask_size;
            candidate.blue_mask_shift = mode->blue_mask_shift;
            candidate.blue_mask_size = mode->blue_mask_size;
            if (_settings(&candidate, display->modes + display->mode_count)
                && memcmp(display->modes + display->mode_count, &settings, sizeof(settings)) != 0)
                ++display->mode_count;
        }
        do {
            *--digits = '0' + number % 10u;
            number /= 10u;
        } while (number != 0);
        memmove(path + sizeof("device://display/") - 1u, digits, strlen(digits) + 1u);
        status = core_rsrc_mount(core, path, &ops, display);
        if (status != CORE_OK) {
            _destroy(display);
            return false;
        }
        debug_log(
            "Mounted %s (%ux%u, %u bpp, %u modes)\n",
            path,
            (unsigned int) settings.width,
            (unsigned int) settings.height,
            (unsigned int) settings.bpp,
            (unsigned int) display->mode_count);
    }
    return true;
}
