## 小顾同学 (XiaoguAI) — ESP32-S3 豆包语音助手 系统架构

> 完整规格设计请参考 [SPEC.md](SPEC.md)  
> 硬件平台: 立创·实战派 ESP32-S3 (LCKFB-SZPI-ESP32-S3-VA)

### 整体工作流程

```
[按键触发] → [ES7210录音] → [Wi-Fi上传] → [火山引擎ASR语音识别]
                                                    ↓
[ES8311播放] ← [I2S输出PCM] ← [Wi-Fi下载] ← [火山引擎TTS语音合成] ← [豆包大模型对话]
```

### 模块划分

```
┌──────────────────────────────────────────────────────┐
│                      main.c                          │
│              (应用状态机 / 任务调度)                    │
├──────────┬───────────┬─────────────┬─────────────────┤
│wifi_mgr  │ audio_hal │ doubao_api  │  lcd_display    │
│          │           │             │                 │
│Wi-Fi连接 │ES7210录音 │ ASR语音识别  │ ST7789驱动     │
│配网管理  │ES8311播放 │ LLM大模型   │ LVGL渲染       │
│状态回调  │NS4150B控制│ TTS语音合成  │ 状态UI         │
└──────────┴───────────┴─────────────┴─────────────────┘
          ESP-IDF (FreeRTOS / LWIP / mbedTLS / SPI / I2C)
```

### 状态机设计

```
                    ┌─────────┐
           开机     │         │  配网成功
        ┌────────→ │  IDLE   │ ←──────────┐
        │          │ (待机)  │            │
        │          └────┬────┘            │
        │               │ 按键按下        │
        │               ↓                │
        │          ┌──────────┐          │
        │          │RECORDING │          │
        │          │ (录音中) │          │
        │          └────┬─────┘          │
        │               │ 按键松开       │
        │               ↓                │
        │          ┌─────────┐           │
        │          │   ASR   │ ──失败──→ IDLE
        │          └────┬────┘           │
        │               │ 成功           │
        │               ↓                │
        │          ┌─────────┐           │
        │          │  LLM    │ ──失败──→ IDLE
        │          └────┬────┘           │
        │               │ 流式返回       │
        │               ↓                │
        │     ┌──────────────┐           │
        │     │  TTS+PLAYING │           │
        │     │ (合成+播放)   │           │
        │     └──────┬───────┘           │
        │            │ 播放完毕           │
        └────────────┘                   │
                                         │
        Wi-Fi未连接 ──→ WIFI_CONFIG ─────┘
                        (配网模式)
```

### 硬件引脚配置（立创实战派 ESP32-S3 实测）

| 功能 | GPIO | 说明 |
|------|------|------|
| BOOT 按键 | GPIO0 | 按住说话，低电平有效 |
| 板载 LED | GPIO48 | 状态指示 |
| I2S MCLK | GPIO38 | I2S 主时钟输出 |
| I2S BCLK | GPIO14 | I2S 位时钟输出 |
| I2S WS | GPIO13 | I2S 字选择输出 |
| I2S DIN | GPIO12 | ES7210 麦克风数据输入 |
| I2S DOUT | GPIO45 | ES8311 扬声器数据输出 |
| I2C SDA | GPIO1 | 音频芯片 + IO扩展 + 触摸屏 共用 |
| I2C SCL | GPIO2 | 同上 |
| LCD MOSI | GPIO40 | SPI 数据 (SPI3) |
| LCD SCLK | GPIO41 | SPI 时钟 (SPI3) |
| LCD DC | GPIO39 | 数据/命令选择 |
| LCD 背光 | GPIO42 | PWM 亮度控制，低电平有效 |

> 注: LCD CS 直连（始终有效），LCD RST 通过 PCA9557 IO扩展芯片 bit0 软件控制。
> NS4150B 功放使能通过 PCA9557 bit1 控制（I2C 地址 0x19）。

### 音频芯片

| 芯片 | 型号 | I2C 地址 | 用途 |
|------|------|---------|------|
| ADC | ES7210 | 0x82 | 4通道麦克风输入 |
| DAC | ES8311 | 默认 | 单通道扬声器输出 |
| IO扩展 | PCA9557 | 0x19 | 功放使能/LCD复位/摄像头电源 |
| 功放 | NS4150B | — | 3W Class-D (PCA9557控制) |

### 火山引擎 API

| 服务 | 接口 | 格式 |
|------|------|------|
| ASR | POST openspeech.bytedance.com/api/v3/sauc/bigmodel | PCM Base64 → 文字 |
| LLM | POST ark.cn-beijing.volces.com/api/v3/chat/completions | OpenAI兼容，流式 |
| TTS | POST openspeech.bytedance.com/api/v3/tts/unidirectional/sse | Seed-TTS 2.0，SSE 流式 PCM |

### 内存管理策略

ESP32-S3: 512KB SRAM + 8MB PSRAM (Octal SPI)

| 用途 | 大小 | 存储位置 |
|------|------|---------|
| I2S DMA 缓冲区 | 16KB | SRAM |
| 录音 PCM 数据 (最长10s) | ~320KB | PSRAM |
| HTTP 收发缓冲区 | 4KB | SRAM |
| TTS 音频缓冲 | ~200KB | PSRAM |
| LVGL 显示缓冲 | ~80KB | PSRAM |
| FreeRTOS 任务栈 | ~20KB | SRAM |
