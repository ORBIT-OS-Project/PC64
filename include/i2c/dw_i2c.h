#ifndef PC_DW_I2C_H
#define PC_DW_I2C_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <uacpi/namespace.h>

bool dw_i2c_init(uacpi_namespace_node *node, uint16_t slave_addr, uint32_t speed_hz);
bool dw_i2c_transfer(const void *tx, size_t tx_len, void *rx, size_t rx_len);

#endif
