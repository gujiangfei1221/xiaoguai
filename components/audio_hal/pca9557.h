#pragma once

#include "driver/i2c_master.h"
#include "esp_err.h"

typedef struct pca9557_dev_t *pca9557_handle_t;

esp_err_t pca9557_init(i2c_master_bus_handle_t bus, uint8_t addr, pca9557_handle_t *out);
esp_err_t pca9557_set_output(pca9557_handle_t dev, uint8_t bit, uint8_t level);
