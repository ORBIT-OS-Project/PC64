#ifndef PC_I2C_HID_H
#define PC_I2C_HID_H

#include <CORE/core.h>
#include <stdbool.h>

bool i2c_hid_init(core_t *core);
void i2c_hid_stop(void);

#endif
