#include <CORE/fs.h>
#include <CORE/hal.h>
#include <INPUT/input.h>
#include <asm.h>
#include <i2c/dw_i2c.h>
#include <i2c/i2c_hid.h>
#include <interrupts/timer.h>
#include <io/debug.h>
#include <memory/vmm.h>
#include <string.h>
#include <uacpi/namespace.h>
#include <uacpi/resources.h>
#include <uacpi/types.h>
#include <uacpi/uacpi.h>
#include <uacpi/utilities.h>

#define I2C_HID_BCD_VERSION 0x0100U
#define I2C_HID_MAX_INPUT_LEN 1024U
#define I2C_HID_MAX_RDESC_LEN 4096U
#define I2C_HID_POLL_INTERVAL_MS 4ULL
#define I2C_HID_RESET_WAIT_MS 500ULL

#define I2C_HID_OPCODE_RESET 0x01U
#define I2C_HID_OPCODE_SET_POWER 0x08U
#define I2C_HID_POWER_ON 0x00U

#define AMD_GPIO_PIN_STS_BIT (1U << 16)

#define HID_USAGE(page, id) (((uint32_t) (page) << 16) | (uint32_t) (id))
#define HID_USAGE_GD_MOUSE HID_USAGE(0x01, 0x02)
#define HID_USAGE_GD_X HID_USAGE(0x01, 0x30)
#define HID_USAGE_GD_Y HID_USAGE(0x01, 0x31)
#define HID_USAGE_BUTTON_1 HID_USAGE(0x09, 0x01)

#define HID_PARSER_MAX_STACK 4U
#define HID_PARSER_MAX_USAGES 32U

enum { FIELD_X, FIELD_Y, FIELD_BUTTON, FIELD_COUNT };

static const uint32_t _field_usages[FIELD_COUNT]
    = {HID_USAGE_GD_X, HID_USAGE_GD_Y, HID_USAGE_BUTTON_1};

typedef struct __attribute__((packed))
{
    uint16_t hid_desc_length;
    uint16_t bcd_version;
    uint16_t report_desc_length;
    uint16_t report_desc_register;
    uint16_t input_register;
    uint16_t max_input_length;
    uint16_t output_register;
    uint16_t max_output_length;
    uint16_t command_register;
    uint16_t data_register;
    uint16_t vendor_id;
    uint16_t product_id;
    uint16_t version_id;
    uint32_t reserved;
} i2c_hid_desc_t;

typedef struct
{
    uint32_t offset;
    uint8_t size;
} hid_field_t;

typedef struct
{
    uint32_t usage_page;
    uint32_t report_size;
    uint32_t report_count;
    uint8_t report_id;
} hid_global_state_t;

typedef struct
{
    i2c_hid_desc_t desc;
    hid_field_t fields[FIELD_COUNT];
    bool has_report_id;
    uint8_t report_id;
    uint32_t report_bits;
    volatile uint32_t *gpio_reg;
    bool gpio_active_low;
    bool last_button;
} i2c_hid_device_t;

typedef struct
{
    uacpi_namespace_node *device_node;
    uacpi_namespace_node *controller_node;
    uint16_t slave_addr;
    uint32_t speed_hz;
    uacpi_namespace_node *gpio_node;
    uint16_t gpio_pin;
    bool gpio_active_low;
} i2c_hid_crs_info_t;

static i2c_hid_device_t _dev;
static bool _found;
static vm_task_t _client;
static core_rsrc_handle_t _mouse;
static uint8_t _buffer[I2C_HID_MAX_RDESC_LEN];
static hal_signal_t *_signal;
static bool _stopping;
static bool _stopped;

static void _sleep_ms(uint64_t ms)
{
    uint64_t target = timer_get_ticks() + ms;
    while (timer_get_ticks() < target)
        asm_hlt();
}

static bool _open_mouse(void)
{
    core_rsrc_request_t request
        = {.op = CORE_RSRC_OPEN, .rights = CORE_FS_RIGHT_WRITE, .path = INPUT_MOUSE_PATH};
    core_rsrc_result_t result;
    if (core_rsrc_call(&_client, &request, &result, NULL) != CORE_OK)
        return false;
    _mouse = result.handle;
    return true;
}

static int32_t _extract_field(const uint8_t *data, hid_field_t f)
{
    if (f.size == 0)
        return 0;

    uint32_t raw = 0;
    for (uint8_t i = 0; i < f.size; i++) {
        uint32_t bit = f.offset + i;
        raw |= (uint32_t) ((data[bit / 8U] >> (bit % 8U)) & 1U) << i;
    }
    if (f.size < 32U && (raw >> (f.size - 1U)) != 0)
        raw |= ~0U << f.size;
    return (int32_t) raw;
}

static void _record_field(const hid_global_state_t *g, uint32_t usage, uint32_t offset)
{
    for (size_t k = 0; k < FIELD_COUNT; k++) {
        if (_field_usages[k] != usage || _dev.fields[k].size != 0)
            continue;
        if (_dev.report_bits != 0 && g->report_id != _dev.report_id)
            return;
        _dev.report_id = g->report_id;
        _dev.fields[k] = (hid_field_t){offset, (uint8_t) g->report_size};
        if (offset + g->report_size > _dev.report_bits)
            _dev.report_bits = offset + g->report_size;
        return;
    }
}

static bool _parse_report_descriptor(const uint8_t *rdesc, size_t len)
{
    hid_global_state_t g = {0}, g_stack[HID_PARSER_MAX_STACK];
    size_t g_depth = 0;
    uint32_t usages[HID_PARSER_MAX_USAGES];
    size_t usage_count = 0;
    uint32_t usage_min = 0;
    uint32_t app = 0;
    size_t depth = 0;
    uint32_t bit_offsets[256] = {0};

    for (size_t pos = 0; pos < len;) {
        uint8_t prefix = rdesc[pos++];
        uint8_t size = (prefix & 0x03U) == 3U ? 4U : (prefix & 0x03U);
        uint8_t type = (prefix >> 2) & 0x03U;
        uint8_t tag = prefix >> 4;
        if (pos + size > len)
            return false;

        uint32_t value = 0;
        for (uint8_t i = 0; i < size; i++)
            value |= (uint32_t) rdesc[pos++] << (i * 8U);

        if (type == 1U) {
            if (tag == 0x0U)
                g.usage_page = value;
            else if (tag == 0x7U)
                g.report_size = value;
            else if (tag == 0x8U) {
                g.report_id = (uint8_t) value;
                _dev.has_report_id = true;
            } else if (tag == 0x9U)
                g.report_count = value;
            else if (tag == 0xAU && g_depth < HID_PARSER_MAX_STACK)
                g_stack[g_depth++] = g;
            else if (tag == 0xBU && g_depth > 0)
                g = g_stack[--g_depth];
            continue;
        }

        if (type == 2U) {
            if (size <= 2U)
                value |= g.usage_page << 16;
            if (tag == 0x0U && usage_count < HID_PARSER_MAX_USAGES)
                usages[usage_count++] = value;
            else if (tag == 0x1U)
                usage_min = value;
            continue;
        }

        if (type != 0U)
            continue;
        if (tag == 0xAU) {
            if (depth++ == 0)
                app = usage_count > 0 ? usages[0] : 0;
        } else if (tag == 0xCU && depth > 0) {
            depth--;
        } else if (tag == 0x8U) {
            uint32_t offset = bit_offsets[g.report_id];
            if ((uint64_t) g.report_size * g.report_count > I2C_HID_MAX_INPUT_LEN * 8U - offset)
                return false;
            if (app == HID_USAGE_GD_MOUSE && (value & 0x03U) == 2U && g.report_size <= 32U) {
                for (uint32_t i = 0; i < g.report_count; i++) {
                    uint32_t usage = usage_count > 0
                                         ? usages[i < usage_count ? i : usage_count - 1U]
                                         : usage_min + i;
                    _record_field(&g, usage, offset + i * g.report_size);
                }
            }
            bit_offsets[g.report_id] = offset + g.report_size * g.report_count;
        }
        usage_count = 0;
        usage_min = 0;
    }
    return _dev.fields[FIELD_X].size != 0 && _dev.fields[FIELD_Y].size != 0;
}

static bool _gpio_asserted(void)
{
    if (_dev.gpio_reg == NULL)
        return true;
    bool high = (*_dev.gpio_reg & AMD_GPIO_PIN_STS_BIT) != 0;
    return high != _dev.gpio_active_low;
}

static void _poll(void)
{
    if (!_gpio_asserted() || !dw_i2c_transfer(NULL, 0, _buffer, _dev.desc.max_input_length))
        return;

    uint16_t len = (uint16_t) (_buffer[0] | (_buffer[1] << 8));
    if (len <= 2U || len > _dev.desc.max_input_length)
        return;

    const uint8_t *payload = &_buffer[2];
    size_t payload_len = len - 2U;
    if (_dev.has_report_id) {
        if (payload[0] != _dev.report_id)
            return;
        payload++;
        payload_len--;
    }
    if (payload_len * 8U < _dev.report_bits)
        return;

    int32_t dx = _extract_field(payload, _dev.fields[FIELD_X]);
    int32_t dy = _extract_field(payload, _dev.fields[FIELD_Y]);
    bool pressed = _extract_field(payload, _dev.fields[FIELD_BUTTON]) != 0;
    if (dx != 0 || dy != 0 || pressed != _dev.last_button) {
        _dev.last_button = pressed;
        input_send_mouse(&_client, _mouse, dx, dy, pressed);
    }
}

static void _worker(void *context)
{
    (void) context;
    while (!__atomic_load_n(&_stopping, __ATOMIC_ACQUIRE)) {
        _poll();
        hal_signal_wait(_signal, timer_get_ticks() + I2C_HID_POLL_INTERVAL_MS);
    }
    __atomic_store_n(&_stopped, true, __ATOMIC_RELEASE);
}

static bool _command(uint8_t opcode, uint8_t arg)
{
    uint8_t cmd[4] = {
        (uint8_t) (_dev.desc.command_register & 0xFFU),
        (uint8_t) (_dev.desc.command_register >> 8),
        arg,
        opcode,
    };
    return dw_i2c_transfer(cmd, sizeof(cmd), NULL, 0);
}

static bool _reset(void)
{
    if (!_command(I2C_HID_OPCODE_SET_POWER, I2C_HID_POWER_ON))
        return false;
    _sleep_ms(5);
    if (!_command(I2C_HID_OPCODE_RESET, 0U))
        return false;

    uint64_t deadline = timer_get_ticks() + I2C_HID_RESET_WAIT_MS;
    _sleep_ms(20);
    while (timer_get_ticks() < deadline) {
        if (dw_i2c_transfer(NULL, 0, _buffer, _dev.desc.max_input_length) && _buffer[0] == 0U
            && _buffer[1] == 0U)
            break;
        _sleep_ms(5);
    }
    return true;
}

static uacpi_iteration_decision _extract_gpio_mmio(void *ctx, uacpi_resource *res)
{
    if (res->type != UACPI_RESOURCE_TYPE_FIXED_MEMORY32)
        return UACPI_ITERATION_DECISION_CONTINUE;
    *(uintptr_t *) ctx = res->fixed_memory32.address;
    return UACPI_ITERATION_DECISION_BREAK;
}

static uacpi_iteration_decision _extract_crs(void *ctx, uacpi_resource *res)
{
    i2c_hid_crs_info_t *info = ctx;
    if (res->type == UACPI_RESOURCE_TYPE_SERIAL_I2C_CONNECTION && info->controller_node == NULL) {
        const uacpi_resource_i2c_connection *i2c = &res->i2c_connection;
        info->slave_addr = i2c->slave_address;
        info->speed_hz = i2c->connection_speed;
        if (i2c->common.source.string != NULL)
            (void) uacpi_namespace_node_resolve_from_aml_namepath(
                info->device_node, i2c->common.source.string, &info->controller_node);
        if (info->controller_node == NULL)
            info->controller_node = uacpi_namespace_node_parent(info->device_node);
    } else if (res->type == UACPI_RESOURCE_TYPE_GPIO_CONNECTION && info->gpio_node == NULL) {
        const uacpi_resource_gpio_connection *gpio = &res->gpio_connection;
        if (gpio->type == UACPI_GPIO_CONNECTION_INTERRUPT && gpio->pin_table_length > 0
            && gpio->source.string != NULL
            && uacpi_namespace_node_resolve_from_aml_namepath(
                   info->device_node, gpio->source.string, &info->gpio_node)
                   == UACPI_STATUS_OK) {
            info->gpio_pin = gpio->pin_table[0];
            info->gpio_active_low = gpio->intr.polarity == UACPI_POLARITY_ACTIVE_LOW;
        }
    }
    return UACPI_ITERATION_DECISION_CONTINUE;
}

static bool _eval_hid_desc_addr(uacpi_namespace_node *node, uint16_t *out_addr)
{
    static const uint8_t uuid[16]
        = {0xF7,
           0xF6,
           0xDF,
           0x3C,
           0x67,
           0x42,
           0x55,
           0x45,
           0xAD,
           0x05,
           0xB3,
           0x0A,
           0x3D,
           0x89,
           0x38,
           0xDE};

    uacpi_object *args[4] = {
        uacpi_object_create_buffer((uacpi_data_view){.const_bytes = uuid, .length = sizeof(uuid)}),
        uacpi_object_create_integer(1),
        uacpi_object_create_integer(1),
        uacpi_object_create_package((uacpi_object_array){NULL, 0}),
    };
    uacpi_u64 addr = 0;
    uacpi_status status = UACPI_STATUS_OUT_OF_MEMORY;

    if (args[0] != NULL && args[1] != NULL && args[2] != NULL && args[3] != NULL)
        status = uacpi_eval_integer(node, "_DSM", &(uacpi_object_array){args, 4}, &addr);
    for (size_t i = 0; i < 4U; i++) {
        if (args[i] != NULL)
            uacpi_object_unref(args[i]);
    }
    if (status != UACPI_STATUS_OK || addr > UINT16_MAX)
        return false;
    *out_addr = (uint16_t) addr;
    return true;
}

static void _attach_amd_gpio(const i2c_hid_crs_info_t *crs)
{
    static const uacpi_char *const hids[] = {"AMDI0030", "AMD0030", NULL};
    uintptr_t base = 0;
    if (crs->gpio_node == NULL || !uacpi_device_matches_pnp_id(crs->gpio_node, hids)
        || uacpi_for_each_device_resource(crs->gpio_node, "_CRS", _extract_gpio_mmio, &base)
               != UACPI_STATUS_OK
        || base == 0)
        return;

    size_t offset = (size_t) crs->gpio_pin * 4U;
    volatile uint8_t *mmio
        = vmm_map_hhdm(base, offset + 4U, PTFLAG_P | PTFLAG_RW | PTFLAG_PCD | PTFLAG_PWT);
    if (mmio == NULL)
        return;
    _dev.gpio_reg = (volatile uint32_t *) (mmio + offset);
    _dev.gpio_active_low = crs->gpio_active_low;
}

static uacpi_iteration_decision _probe_device(void *user, uacpi_namespace_node *node, uacpi_u32 depth)
{
    (void) user;
    (void) depth;
    memset(&_dev, 0, sizeof(_dev));
    (void) uacpi_execute_simple(node, "_PS0");

    i2c_hid_crs_info_t crs = {.device_node = node};
    uint16_t desc_addr = 0;
    if (uacpi_for_each_device_resource(node, "_CRS", _extract_crs, &crs) != UACPI_STATUS_OK
        || crs.controller_node == NULL || !_eval_hid_desc_addr(node, &desc_addr)
        || !dw_i2c_init(crs.controller_node, crs.slave_addr, crs.speed_hz)
        || !dw_i2c_transfer(&desc_addr, sizeof(desc_addr), &_dev.desc, sizeof(_dev.desc)))
        return UACPI_ITERATION_DECISION_CONTINUE;

    if (_dev.desc.hid_desc_length != sizeof(_dev.desc)
        || _dev.desc.bcd_version != I2C_HID_BCD_VERSION
        || _dev.desc.report_desc_length > I2C_HID_MAX_RDESC_LEN || _dev.desc.max_input_length < 2U
        || _dev.desc.max_input_length > I2C_HID_MAX_INPUT_LEN || !_reset())
        return UACPI_ITERATION_DECISION_CONTINUE;

    uint16_t reg = _dev.desc.report_desc_register;
    if (!dw_i2c_transfer(&reg, sizeof(reg), _buffer, _dev.desc.report_desc_length)
        || !_parse_report_descriptor(_buffer, _dev.desc.report_desc_length))
        return UACPI_ITERATION_DECISION_CONTINUE;

    _attach_amd_gpio(&crs);
    _found = true;
    debug_log(
        "I2C HID mouse attached [%x:%x]\n",
        (uintptr_t) _dev.desc.vendor_id,
        (uintptr_t) _dev.desc.product_id);
    return UACPI_ITERATION_DECISION_BREAK;
}

bool i2c_hid_init(core_t *core)
{
    static const uacpi_char *const pnp_ids[] = {"PNP0C50", "ACPI0C50", NULL};

    (void) uacpi_find_devices_at(uacpi_namespace_root(), pnp_ids, _probe_device, NULL);
    if (!_found)
        return true;

    _client.core = core;
    if (core_rsrc_task_init(&_client) != CORE_OK)
        return false;

    _signal = hal_signal_create();
    if (_open_mouse() && _signal != NULL && hal_worker_start(_worker, NULL) == CORE_OK)
        return true;

    if (_signal != NULL)
        hal_signal_destroy(_signal);
    _signal = NULL;
    core_rsrc_task_destroy(&_client);
    return false;
}

void i2c_hid_stop(void)
{
    if (_signal == NULL)
        return;
    __atomic_store_n(&_stopping, true, __ATOMIC_RELEASE);
    hal_signal_raise(_signal);
    while (!__atomic_load_n(&_stopped, __ATOMIC_ACQUIRE))
        asm_hlt();

    hal_signal_destroy(_signal);
    _signal = NULL;
    core_rsrc_task_destroy(&_client);
}
