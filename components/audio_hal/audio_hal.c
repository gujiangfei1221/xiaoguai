#include "audio_hal.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include "board_config.h"
#include "driver/i2s_common.h"
#include "driver/i2s_std.h"
#include "driver/i2s_tdm.h"
#include "es7210_adc.h"
#include "es8311_codec.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "pca9557.h"
#include "sdkconfig.h"

static const char *TAG = "audio_hal";

#define AUDIO_DMA_DESC_NUM   6
#define AUDIO_DMA_FRAME_NUM  240
#define AUDIO_INPUT_GAIN     32.0f
#define AUDIO_RECORD_CHUNK   512
/* 立创官方例程: TDM 2 通道 = MIC1(SLOT0) + MIC2(SLOT1) */
#define AUDIO_INPUT_CHANNELS 2
#define AUDIO_INPUT_MIC_MASK (ESP_CODEC_DEV_MAKE_CHANNEL_MASK(0) | ESP_CODEC_DEV_MAKE_CHANNEL_MASK(1))

typedef struct {
    i2c_master_bus_handle_t i2c_bus;
    pca9557_handle_t pca9557;
    i2s_chan_handle_t tx_handle;
    i2s_chan_handle_t rx_handle;
    const audio_codec_data_if_t *data_if;
    const audio_codec_ctrl_if_t *out_ctrl_if;
    const audio_codec_if_t *out_codec_if;
    const audio_codec_ctrl_if_t *in_ctrl_if;
    const audio_codec_if_t *in_codec_if;
    const audio_codec_gpio_if_t *gpio_if;
    esp_codec_dev_handle_t output_dev;
    esp_codec_dev_handle_t input_dev;
    SemaphoreHandle_t lock;
    bool input_open;
    bool output_open;
    int volume;
    uint8_t *record_buf;
    size_t record_capacity;
    size_t record_len;
    bool recording;
    int16_t record_raw[AUDIO_RECORD_CHUNK * AUDIO_INPUT_CHANNELS];
} audio_ctx_t;

static audio_ctx_t s_audio;

static esp_err_t audio_create_duplex_channels(void)
{
    i2s_chan_config_t chan_cfg = {
        .id = I2S_NUM_0,
        .role = I2S_ROLE_MASTER,
        .dma_desc_num = AUDIO_DMA_DESC_NUM,
        .dma_frame_num = AUDIO_DMA_FRAME_NUM,
        .auto_clear_after_cb = true,
        .auto_clear_before_cb = false,
        .intr_priority = 0,
    };
    ESP_RETURN_ON_ERROR(i2s_new_channel(&chan_cfg, &s_audio.tx_handle, &s_audio.rx_handle), TAG, "i2s channel");

    i2s_std_config_t std_cfg = {
        .clk_cfg = {
            .sample_rate_hz = BOARD_AUDIO_SAMPLE_RATE,
            .clk_src = I2S_CLK_SRC_DEFAULT,
            .mclk_multiple = I2S_MCLK_MULTIPLE_256,
        },
        .slot_cfg = {
            .data_bit_width = I2S_DATA_BIT_WIDTH_16BIT,
            .slot_bit_width = I2S_SLOT_BIT_WIDTH_AUTO,
            .slot_mode = I2S_SLOT_MODE_STEREO,
            .slot_mask = I2S_STD_SLOT_BOTH,
            .ws_width = I2S_DATA_BIT_WIDTH_16BIT,
            .ws_pol = false,
            .bit_shift = true,
            .left_align = true,
            .big_endian = false,
            .bit_order_lsb = false,
        },
        .gpio_cfg = {
            .mclk = BOARD_I2S_MCLK,
            .bclk = BOARD_I2S_BCLK,
            .ws = BOARD_I2S_WS,
            .dout = BOARD_I2S_DOUT,
            .din = I2S_GPIO_UNUSED,
        },
    };

    i2s_tdm_config_t tdm_cfg = {
        .clk_cfg = {
            .sample_rate_hz = BOARD_AUDIO_SAMPLE_RATE,
            .clk_src = I2S_CLK_SRC_DEFAULT,
            .mclk_multiple = I2S_MCLK_MULTIPLE_256,
            .bclk_div = 8,
        },
        .slot_cfg = {
            .data_bit_width = I2S_DATA_BIT_WIDTH_16BIT,
            .slot_bit_width = I2S_SLOT_BIT_WIDTH_AUTO,
            .slot_mode = I2S_SLOT_MODE_STEREO,
            .slot_mask = I2S_TDM_SLOT0 | I2S_TDM_SLOT1,
            .ws_width = I2S_TDM_AUTO_WS_WIDTH,
            .ws_pol = false,
            .bit_shift = true,
            .left_align = false,
            .big_endian = false,
            .bit_order_lsb = false,
            .skip_mask = false,
            .total_slot = 2,
        },
        .gpio_cfg = {
            .mclk = BOARD_I2S_MCLK,
            .bclk = BOARD_I2S_BCLK,
            .ws = BOARD_I2S_WS,
            .dout = I2S_GPIO_UNUSED,
            .din = BOARD_I2S_DIN,
        },
    };

    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(s_audio.tx_handle, &std_cfg), TAG, "tx std");
    ESP_RETURN_ON_ERROR(i2s_channel_init_tdm_mode(s_audio.rx_handle, &tdm_cfg), TAG, "rx tdm");
    ESP_RETURN_ON_ERROR(i2s_channel_enable(s_audio.tx_handle), TAG, "tx enable");
    ESP_RETURN_ON_ERROR(i2s_channel_enable(s_audio.rx_handle), TAG, "rx enable");
    return ESP_OK;
}

static esp_err_t audio_input_enable(bool enable)
{
    if (enable == s_audio.input_open) {
        return ESP_OK;
    }
    if (enable) {
        esp_codec_dev_sample_info_t fs = {
            .bits_per_sample = 16,
            .channel = AUDIO_INPUT_CHANNELS,
            .channel_mask = AUDIO_INPUT_MIC_MASK,
            .sample_rate = BOARD_AUDIO_SAMPLE_RATE,
        };
        ESP_RETURN_ON_ERROR(esp_codec_dev_open(s_audio.input_dev, &fs), TAG, "in open");
        ESP_RETURN_ON_ERROR(
            esp_codec_dev_set_in_channel_gain(s_audio.input_dev, ESP_CODEC_DEV_MAKE_CHANNEL_MASK(0), AUDIO_INPUT_GAIN),
            TAG, "in gain mic1");
        ESP_RETURN_ON_ERROR(
            esp_codec_dev_set_in_channel_gain(s_audio.input_dev, ESP_CODEC_DEV_MAKE_CHANNEL_MASK(1), AUDIO_INPUT_GAIN),
            TAG, "in gain mic2");
        s_audio.input_open = true;
    } else {
        ESP_RETURN_ON_ERROR(esp_codec_dev_close(s_audio.input_dev), TAG, "in close");
        s_audio.input_open = false;
    }
    return ESP_OK;
}

static esp_err_t audio_output_enable(bool enable)
{
    if (enable == s_audio.output_open) {
        return ESP_OK;
    }
    if (enable) {
        esp_codec_dev_sample_info_t fs = {
            .bits_per_sample = 16,
            .channel = 1,
            .channel_mask = 0,
            .sample_rate = BOARD_AUDIO_SAMPLE_RATE,
        };
        ESP_RETURN_ON_ERROR(esp_codec_dev_open(s_audio.output_dev, &fs), TAG, "out open");
        ESP_RETURN_ON_ERROR(esp_codec_dev_set_out_vol(s_audio.output_dev, s_audio.volume), TAG, "out vol");
        ESP_RETURN_ON_ERROR(pca9557_set_output(s_audio.pca9557, BOARD_PCA9557_PA_BIT, 1), TAG, "pa on");
        s_audio.output_open = true;
    } else {
        ESP_RETURN_ON_ERROR(esp_codec_dev_close(s_audio.output_dev), TAG, "out close");
        ESP_RETURN_ON_ERROR(pca9557_set_output(s_audio.pca9557, BOARD_PCA9557_PA_BIT, 0), TAG, "pa off");
        s_audio.output_open = false;
    }
    return ESP_OK;
}

esp_err_t audio_hal_init(void)
{
    memset(&s_audio, 0, sizeof(s_audio));
    s_audio.volume = CONFIG_XIAOGUIAI_SPEAKER_VOLUME;
    s_audio.lock = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(s_audio.lock, ESP_ERR_NO_MEM, TAG, "lock");

    i2c_master_bus_config_t i2c_cfg = {
        .i2c_port = I2C_NUM_1,
        .sda_io_num = BOARD_I2C_SDA,
        .scl_io_num = BOARD_I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&i2c_cfg, &s_audio.i2c_bus), TAG, "i2c bus");
    ESP_RETURN_ON_ERROR(pca9557_init(s_audio.i2c_bus, BOARD_PCA9557_I2C_ADDR, &s_audio.pca9557), TAG, "pca9557");
    ESP_RETURN_ON_ERROR(audio_create_duplex_channels(), TAG, "i2s");

    audio_codec_i2s_cfg_t i2s_data_cfg = {
        .port = I2S_NUM_0,
        .rx_handle = s_audio.rx_handle,
        .tx_handle = s_audio.tx_handle,
    };
    s_audio.data_if = audio_codec_new_i2s_data(&i2s_data_cfg);
    ESP_RETURN_ON_FALSE(s_audio.data_if, ESP_FAIL, TAG, "data_if");

    audio_codec_i2c_cfg_t i2c_codec_cfg = {
        .port = I2C_NUM_1,
        .addr = ES8311_CODEC_DEFAULT_ADDR,
        .bus_handle = s_audio.i2c_bus,
    };
    s_audio.out_ctrl_if = audio_codec_new_i2c_ctrl(&i2c_codec_cfg);
    ESP_RETURN_ON_FALSE(s_audio.out_ctrl_if, ESP_FAIL, TAG, "out ctrl");

    s_audio.gpio_if = audio_codec_new_gpio();
    ESP_RETURN_ON_FALSE(s_audio.gpio_if, ESP_FAIL, TAG, "gpio_if");

    es8311_codec_cfg_t es8311_cfg = {
        .ctrl_if = s_audio.out_ctrl_if,
        .gpio_if = s_audio.gpio_if,
        .codec_mode = ESP_CODEC_DEV_WORK_MODE_DAC,
        .pa_pin = GPIO_NUM_NC,
        .use_mclk = true,
        .hw_gain = {
            .pa_voltage = 5.0f,
            .codec_dac_voltage = 3.3f,
        },
    };
    s_audio.out_codec_if = es8311_codec_new(&es8311_cfg);
    ESP_RETURN_ON_FALSE(s_audio.out_codec_if, ESP_FAIL, TAG, "es8311");

    esp_codec_dev_cfg_t out_dev_cfg = {
        .dev_type = ESP_CODEC_DEV_TYPE_OUT,
        .codec_if = s_audio.out_codec_if,
        .data_if = s_audio.data_if,
    };
    s_audio.output_dev = esp_codec_dev_new(&out_dev_cfg);
    ESP_RETURN_ON_FALSE(s_audio.output_dev, ESP_FAIL, TAG, "output dev");

    i2c_codec_cfg.addr = BOARD_ES7210_I2C_ADDR;
    s_audio.in_ctrl_if = audio_codec_new_i2c_ctrl(&i2c_codec_cfg);
    ESP_RETURN_ON_FALSE(s_audio.in_ctrl_if, ESP_FAIL, TAG, "in ctrl");

    es7210_codec_cfg_t es7210_cfg = {
        .ctrl_if = s_audio.in_ctrl_if,
        .mic_selected = ES7120_SEL_MIC1 | ES7120_SEL_MIC2,
    };
    s_audio.in_codec_if = es7210_codec_new(&es7210_cfg);
    ESP_RETURN_ON_FALSE(s_audio.in_codec_if, ESP_FAIL, TAG, "es7210");

    esp_codec_dev_cfg_t in_dev_cfg = {
        .dev_type = ESP_CODEC_DEV_TYPE_IN,
        .codec_if = s_audio.in_codec_if,
        .data_if = s_audio.data_if,
    };
    s_audio.input_dev = esp_codec_dev_new(&in_dev_cfg);
    ESP_RETURN_ON_FALSE(s_audio.input_dev, ESP_FAIL, TAG, "input dev");

    size_t max_sec = CONFIG_XIAOGUIAI_MAX_RECORD_SEC;
    if (max_sec == 0 || max_sec > BOARD_MAX_RECORD_SEC) {
        max_sec = BOARD_MAX_RECORD_SEC;
    }
    s_audio.record_capacity = BOARD_AUDIO_SAMPLE_RATE * sizeof(int16_t) * max_sec;
    s_audio.record_buf = heap_caps_malloc(s_audio.record_capacity, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    ESP_RETURN_ON_FALSE(s_audio.record_buf, ESP_ERR_NO_MEM, TAG, "record buf");

    ESP_LOGI(TAG, "ready, sample_rate=%d, record_cap=%u bytes", BOARD_AUDIO_SAMPLE_RATE, (unsigned)s_audio.record_capacity);
    return ESP_OK;
}

esp_err_t audio_hal_start_record(void)
{
    xSemaphoreTake(s_audio.lock, portMAX_DELAY);
    s_audio.record_len = 0;
    s_audio.recording = true;
    esp_err_t err = audio_input_enable(true);
    xSemaphoreGive(s_audio.lock);
    return err;
}

esp_err_t audio_hal_stop_record(uint8_t **pcm, size_t *pcm_bytes)
{
    xSemaphoreTake(s_audio.lock, portMAX_DELAY);
    s_audio.recording = false;
    esp_err_t err = audio_input_enable(false);
    if (pcm) {
        *pcm = s_audio.record_len > 0 ? s_audio.record_buf : NULL;
    }
    if (pcm_bytes) {
        *pcm_bytes = s_audio.record_len;
    }
    xSemaphoreGive(s_audio.lock);
    return err;
}

void audio_hal_release_record_buffer(uint8_t *pcm)
{
    (void)pcm;
}

static esp_err_t audio_hal_record_chunk(void)
{
    int frame_samples = AUDIO_RECORD_CHUNK;
    size_t raw_bytes = frame_samples * AUDIO_INPUT_CHANNELS * sizeof(int16_t);
    size_t mono_bytes = frame_samples * sizeof(int16_t);

    if (xSemaphoreTake(s_audio.lock, 0) != pdTRUE || !s_audio.recording) {
        return ESP_OK;
    }

    if (s_audio.record_len + mono_bytes > s_audio.record_capacity) {
        s_audio.recording = false;
        xSemaphoreGive(s_audio.lock);
        return ESP_ERR_NO_MEM;
    }

    esp_err_t err = esp_codec_dev_read(s_audio.input_dev, s_audio.record_raw, raw_bytes);
    if (err != ESP_OK) {
        xSemaphoreGive(s_audio.lock);
        return err;
    }

    int16_t *mono = (int16_t *)(s_audio.record_buf + s_audio.record_len);
    for (int i = 0; i < frame_samples; ++i) {
        int32_t mic1 = s_audio.record_raw[i * 2 + 0];
        int32_t mic2 = s_audio.record_raw[i * 2 + 1];
        mono[i] = (int16_t)((mic1 + mic2) / 2);
    }
    s_audio.record_len += mono_bytes;
    xSemaphoreGive(s_audio.lock);
    return ESP_OK;
}

esp_err_t audio_hal_play_pcm(const uint8_t *pcm, size_t pcm_bytes)
{
    if (!pcm || pcm_bytes == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = audio_hal_play_pcm_begin();
    if (err == ESP_OK) {
        err = audio_hal_play_pcm_write(pcm, pcm_bytes);
    }
    esp_err_t end_err = audio_hal_play_pcm_end();
    if (err == ESP_OK) {
        err = end_err;
    }
    return err;
}

esp_err_t audio_hal_play_pcm_begin(void)
{
    xSemaphoreTake(s_audio.lock, portMAX_DELAY);
    esp_err_t err = audio_output_enable(true);
    xSemaphoreGive(s_audio.lock);
    return err;
}

esp_err_t audio_hal_play_pcm_write(const uint8_t *pcm, size_t pcm_bytes)
{
    if (!pcm || pcm_bytes == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    xSemaphoreTake(s_audio.lock, portMAX_DELAY);
    esp_err_t err = ESP_OK;
    if (!s_audio.output_open) {
        err = audio_output_enable(true);
    }
    if (err == ESP_OK) {
        err = esp_codec_dev_write(s_audio.output_dev, (void *)pcm, pcm_bytes);
    }
    xSemaphoreGive(s_audio.lock);
    return err;
}

esp_err_t audio_hal_play_pcm_end(void)
{
    xSemaphoreTake(s_audio.lock, portMAX_DELAY);
    esp_err_t err = audio_output_enable(false);
    xSemaphoreGive(s_audio.lock);
    return err;
}

int audio_hal_get_recording_level(void)
{
    int level = 0;
    xSemaphoreTake(s_audio.lock, portMAX_DELAY);
    if (s_audio.recording && s_audio.record_len >= 2) {
        size_t tail = s_audio.record_len > 1024 ? s_audio.record_len - 1024 : 0;
        int peak = 0;
        const int16_t *samples = (const int16_t *)(s_audio.record_buf + tail);
        size_t count = (s_audio.record_len - tail) / sizeof(int16_t);
        for (size_t i = 0; i < count; ++i) {
            int v = abs((int)samples[i]);
            if (v > peak) {
                peak = v;
            }
        }
        level = (peak * 100) / 16000;
        if (level > 100) {
            level = 100;
        }
    }
    xSemaphoreGive(s_audio.lock);
    return level;
}

esp_err_t audio_hal_set_volume(int volume_percent)
{
    if (volume_percent < 0) {
        volume_percent = 0;
    }
    if (volume_percent > 100) {
        volume_percent = 100;
    }
    s_audio.volume = volume_percent;
    return ESP_OK;
}

esp_err_t audio_hal_enable_pa(bool enable)
{
    return pca9557_set_output(s_audio.pca9557, BOARD_PCA9557_PA_BIT, enable ? 1 : 0);
}

esp_err_t audio_hal_lcd_reset_for_init(void)
{
    /* Match xiaozhi lichuang-dev: hold PCA9557 bit0 low during panel_init */
    return pca9557_set_output(s_audio.pca9557, BOARD_PCA9557_LCD_RST_BIT, 0);
}

void audio_hal_poll(void)
{
    if (s_audio.recording) {
        audio_hal_record_chunk();
    }
}

int audio_hal_get_record_peak(const uint8_t *pcm, size_t pcm_bytes)
{
    if (!pcm || pcm_bytes < 2) {
        return 0;
    }
    const int16_t *samples = (const int16_t *)pcm;
    size_t count = pcm_bytes / sizeof(int16_t);
    int peak = 0;
    for (size_t i = 0; i < count; ++i) {
        int v = abs((int)samples[i]);
        if (v > peak) {
            peak = v;
        }
    }
    return peak;
}

void audio_hal_analyze_record(const uint8_t *pcm, size_t pcm_bytes, audio_record_stats_t *stats)
{
    if (stats) {
        memset(stats, 0, sizeof(*stats));
    }
    if (!stats || !pcm || pcm_bytes < 2) {
        return;
    }

    const int16_t *samples = (const int16_t *)pcm;
    size_t count = pcm_bytes / sizeof(int16_t);
    int peak = 0;
    int min_abs = INT16_MAX;
    int hot = 0;

    for (size_t i = 0; i < count; ++i) {
        int v = abs((int)samples[i]);
        if (v > peak) {
            peak = v;
        }
        if (v < min_abs) {
            min_abs = v;
        }
        if (v > 12000) {
            hot++;
        }
    }

    stats->peak = peak;
    stats->min_abs = min_abs;
    stats->hot_pct = count ? (int)((hot * 100) / count) : 0;
}

bool audio_hal_record_usable(const audio_record_stats_t *stats)
{
    if (!stats) {
        return false;
    }
    if (stats->peak < 800) {
        return false;
    }
    /* 恒定满幅 = 通道/增益异常，不是正常人声 */
    if (stats->hot_pct > 85) {
        return false;
    }
    return true;
}
