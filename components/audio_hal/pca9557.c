#include "pca9557.h"

#include <stdlib.h>

#include "esp_check.h"

#define PCA9557_REG_OUTPUT  0x01
#define PCA9557_REG_CONFIG  0x03

struct pca9557_dev_t {
    i2c_master_dev_handle_t dev;
    uint8_t output;
};

static esp_err_t pca9557_write_reg(pca9557_handle_t dev, uint8_t reg, uint8_t value)
{
    uint8_t buf[2] = {reg, value};
    return i2c_master_transmit(dev->dev, buf, sizeof(buf), 1000);
}

esp_err_t pca9557_init(i2c_master_bus_handle_t bus, uint8_t addr, pca9557_handle_t *out)
{
    esp_err_t ret = ESP_OK;
    ESP_RETURN_ON_FALSE(out, ESP_ERR_INVALID_ARG, "pca9557", "out is null");

    pca9557_handle_t dev = calloc(1, sizeof(*dev));
    ESP_RETURN_ON_FALSE(dev, ESP_ERR_NO_MEM, "pca9557", "no mem");

    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr,
        .scl_speed_hz = 400000,
    };
    ESP_GOTO_ON_ERROR(i2c_master_bus_add_device(bus, &cfg, &dev->dev), fail, "pca9557", "add device");

    dev->output = 0x03;
    ESP_GOTO_ON_ERROR(pca9557_write_reg(dev, PCA9557_REG_OUTPUT, dev->output), fail, "pca9557", "output");
    ESP_GOTO_ON_ERROR(pca9557_write_reg(dev, PCA9557_REG_CONFIG, 0xF8), fail, "pca9557", "config");

    *out = dev;
    return ESP_OK;

fail:
    if (dev) {
        if (dev->dev) {
            i2c_master_bus_rm_device(dev->dev);
        }
        free(dev);
    }
    return ret;
}

esp_err_t pca9557_set_output(pca9557_handle_t dev, uint8_t bit, uint8_t level)
{
    ESP_RETURN_ON_FALSE(dev, ESP_ERR_INVALID_ARG, "pca9557", "dev is null");

    if (level) {
        dev->output |= (1U << bit);
    } else {
        dev->output &= ~(1U << bit);
    }
    return pca9557_write_reg(dev, PCA9557_REG_OUTPUT, dev->output);
}
