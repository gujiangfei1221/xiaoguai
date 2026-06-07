# 小乖AI 语音助手 — 产品规格设计 (Spec v1.0)

> 基于立创·实战派 ESP32-S3 开发板的豆包 AI 语音对话助手
> 文档版本: 1.0 | 日期: 2025-06-05

---

## 1. 产品概述

### 1.1 产品定位

"小乖AI"是一款基于 ESP32-S3 的桌面语音助手设备。用户按住按键说话，设备通过 Wi-Fi 将语音上传至火山引擎（字节跳动）进行语音识别，再调用豆包大模型生成回复，最终通过语音合成播报回答，同时在 LCD 屏幕上显示对话文字。

### 1.2 核心用户场景

| 场景编号 | 描述 | 优先级 |
|---------|------|--------|
| UC-01 | 按住按键 → 说一句话 → 松开 → 听到回复 + 屏幕显示 | P0 |
| UC-02 | 设备开机 → 自动连接 Wi-Fi → 显示"按住说话"待机界面 | P0 |
| UC-03 | Wi-Fi 未连接时 → 进入 SmartConfig/蓝牙配网模式 | P0 |
| UC-04 | 查看对话历史（屏幕滚动显示最近几轮） | P1 |
| UC-05 | 多轮对话（记住上下文，支持追问） | P2 |
| UC-06 | 音量调节 | P2 |

### 1.3 MVP 范围（第一版只做这些）

**包含**:
- 按住说话 → 云端 ASR → 豆包大模型 → 云端 TTS → 播放回复
- LCD 显示当前对话文字（用户问题 + AI 回复）
- Wi-Fi 连接与 SmartConfig 配网
- 状态指示（LED + 屏幕提示）

**不包含（后续迭代）**:
- 离线唤醒词
- 多轮对话上下文
- 蓝牙音频
- 摄像头视觉能力
- 本地离线 ASR/TTS
- 电池供电与低功耗管理

---

## 2. 硬件平台

### 2.1 开发板信息

| 项目 | 规格 |
|------|------|
| 品牌/型号 | 立创·实战派 ESP32-S3 (LCKFB-SZPI-ESP32-S3-VA) |
| 主控芯片 | ESP32-S3 (双核 LX7, 240 MHz) |
| Flash | 16 MB |
| PSRAM | 8 MB (Octal SPI) |
| Wi-Fi | 802.11 b/g/n (2.4 GHz) |
| 蓝牙 | BLE 5.0 + Classic |
| 供电 | USB-C, 5V |

### 2.2 音频子系统

| 组件 | 型号 | 说明 |
|------|------|------|
| 音频 ADC (麦克风) | ES7210 | 4通道MIC输入，I2S输出，I2C地址 0x82 |
| 音频 DAC (扬声器) | ES8311 | 单通道DAC，I2S输入 |
| 功放 | NS4150B | 3W Class-D，使能由 PCA9557 IO扩展芯片 bit1 控制 |
| IO扩展 | PCA9557 | I2C地址 0x19，控制功放使能/LCD复位/摄像头电源 |

**I2S 引脚映射**:

| 信号 | GPIO | 方向 | 说明 |
|------|------|------|------|
| MCLK | GPIO38 | OUT | 主时钟 |
| BCLK | GPIO14 | OUT | 位时钟 |
| WS | GPIO13 | OUT | 字选择（左/右声道） |
| DIN | GPIO12 | IN | 麦克风数据 (ES7210 → ESP32) |
| DOUT | GPIO45 | OUT | 扬声器数据 (ESP32 → ES8311) |

**I2C 控制总线**:

| 信号 | GPIO |
|------|------|
| SDA | GPIO1 |
| SCL | GPIO2 |

**音频参数**:

| 参数 | 值 |
|------|-----|
| 采样率 | 16000 Hz (ASR要求) / 16000 Hz (TTS播放) |
| 位深 | 16 bit |
| 声道 | 单声道 (Mono) |
| 录音最大时长 | 10 秒 |
| 单条录音数据量 | ~320 KB (16kHz × 16bit × 10s) |

> 注: ES7210 和 ES8311 共享同一组 I2S 总线（MCLK/BCLK/WS），但 DIN/DOUT 分别为独立引脚。ES7210 作为 I2S Slave 设备，ES8311 同样作为 Slave，由 ESP32-S3 充当 I2S Master 提供时钟。

### 2.3 LCD 显示

| 项目 | 规格 |
|------|------|
| 屏幕类型 | 2.0 寸 IPS TFT |
| 分辨率 | 320 × 240 |
| 驱动芯片 | ST7789 |
| 接口 | SPI |
| 背光控制 | GPIO42 (低电平有效，经 PCA9557 bit0 复位后由 PWM 控制) |

**SPI 引脚映射**:

| 信号 | GPIO | 说明 |
|------|------|------|
| MOSI | GPIO40 | SPI 数据 |
| SCLK | GPIO41 | SPI 时钟 |
| DC | GPIO39 | 数据/命令选择 |
| CS | 无 (直连) | 片选始终有效 |
| RST | 无 (经 PCA9557 bit0) | 软件复位 |

**显示配置**:

| 参数 | 值 |
|------|-----|
| 镜像 X | true |
| 镜像 Y | false |
| XY 交换 | true (横屏模式) |
| SPI 模式 | Mode 2 |
| SPI 时钟 | 80 MHz |

### 2.4 触摸屏（可选）

| 项目 | 规格 |
|------|------|
| 驱动芯片 | FT5x06 |
| 接口 | I2C (共用音频 I2C 总线) |
| I2C 地址 | FT5x06 默认地址 |

> MVP 版本不使用触摸屏，仅用物理按键交互。

### 2.5 按键与 LED

| 组件 | GPIO | 说明 |
|------|------|------|
| BOOT 按键 | GPIO0 | 低电平有效，作为"按住说话"主按键 |
| 板载 LED | GPIO48 | RGB LED (WS2812 或普通LED)，状态指示 |

### 2.6 摄像头 (暂不使用)

型号 GC0308，DVP 接口。MVP 版本不启用摄像头，预留接口供后续视觉功能扩展。

---

## 3. 软件架构

### 3.1 系统架构总览

```
┌─────────────────────────────────────────────────────────┐
│                       main.c                            │
│              (应用状态机 / 任务调度)                       │
├────────────┬────────────┬──────────────┬────────────────┤
│ wifi_mgr   │ audio_hal  │ doubao_api   │  lcd_display   │
│            │            │              │                │
│ Wi-Fi连接  │ ES7210录音 │ 火山ASR识别  │ ST7789驱动     │
│ 配网管理   │ ES8311播放 │ 豆包LLM对话  │ 文字渲染       │
│ 状态回调   │ NS4150B控制│ 火山TTS合成  │ 状态UI         │
├────────────┴────────────┴──────────────┴────────────────┤
│                    ESP-IDF Framework                     │
│          (FreeRTOS / LWIP / mbedTLS / SPI / I2C)         │
└─────────────────────────────────────────────────────────┘
```

### 3.2 模块职责

#### 3.2.1 wifi_mgr — Wi-Fi 连接管理

职责:
- 开机自动连接已保存的 Wi-Fi
- 连接失败时进入 SmartConfig 配网模式（ESP-Touch + BLE）
- 提供连接状态回调（连接中/已连接/断开）
- 断线自动重连（指数退避策略）
- 提供 HTTP/HTTPS 请求封装（用于 API 调用）

关键配置:
- Wi-Fi 模式: Station
- 安全协议: WPA2/WPA3
- 超时: 连接超时 15s，重连间隔 1s~60s
- SmartConfig 超时: 120s 后未配网则重启

#### 3.2.2 audio_hal — 音频硬件抽象层

职责:
- 初始化 ES7210 (录音) 和 ES8311 (播放) 两个音频芯片
- 通过 PCA9557 控制功放 NS4150B 的开关
- 提供录音接口: 开始录音 / 停止录音 / 获取录音数据
- 提供播放接口: 播放 PCM 数据 / 播放 MP3 数据（需解码）
- I2S DMA 双缓冲管理

录音流程:
```
按键按下 → 打开I2S RX通道(ES7210) → DMA双缓冲录制PCM
→ 存入PSRAM环形缓冲区 → 按键松开 → 停止录音 → 返回完整PCM数据
```

播放流程:
```
收到TTS音频数据 → 打开I2S TX通道(ES8311) → 使能功放(PCA9557 bit1=1)
→ 流式写入PCM/解码后数据 → 播放完毕 → 关闭功放 → 关闭TX通道
```

#### 3.2.3 doubao_api — 豆包 AI 云服务对接

职责:
- 封装火山引擎三项 API 的调用逻辑
- 处理鉴权（API Key / Token）
- 流式数据处理（边下载边播放）

**三项 API 详细设计**:

**① ASR — 语音识别 (录音 → 文字)**

```
接口: POST https://openspeech.bytedance.com/api/v3/sauc/bigmodel
认证: Bearer Token (火山引擎 Access Key)
请求体 (JSON):
{
  "app": { "appid": "<APP_ID>", "token": "access_token" },
  "user": { "uid": "<DEVICE_ID>" },
  "audio": {
    "format": "pcm",
    "rate": 16000,
    "bits": 16,
    "channel": 1,
    "data": "<Base64编码的PCM数据>"
  }
}
响应: 识别出的文字
```

> PCM 数据需 Base64 编码。10 秒 16kHz/16bit 录音 ≈ 320KB PCM → ~430KB Base64。
> 利用 PSRAM 存储，分块发送避免内存溢出。

**② LLM — 豆包大模型 (文字 → 回复)**

```
接口: POST https://ark.cn-beijing.volces.com/api/v3/chat/completions
认证: Bearer <API_KEY>
请求体 (OpenAI 兼容格式):
{
  "model": "<endpoint_id>",
  "messages": [
    { "role": "system", "content": "你是一个友好的语音助手..." },
    { "role": "user", "content": "<ASR识别的文字>" }
  ],
  "max_tokens": 200,
  "stream": true
}
响应: SSE 流式返回文字片段
```

> 使用 stream=true 流式返回，可以实现"边生成边发送给TTS"，降低首字延迟。
> max_tokens 限制在 200 以内（语音回复不宜太长，约 100-200 字）。

**③ TTS — 语音合成 (文字 → 语音)**

```
接口: POST https://openspeech.bytedance.com/api/v1/tts
认证: Bearer Token
请求体:
{
  "app": { "appid": "<APP_ID>", "token": "access_token" },
  "user": { "uid": "<DEVICE_ID>" },
  "audio": {
    "voice_type": "BV002_streaming",
    "encoding": "pcm",
    "rate": 16000,
    "speed_ratio": 1.0
  },
  "request": { "text": "<要合成的文字>", "operation": "query" }
}
响应: PCM 音频数据（流式）
```

> TTS 输出 PCM 格式，可直接写入 I2S 播放，无需额外解码。

**API 调用流程（含优化）**:

```
录音完成
   ↓
[ASR 请求] → 获取识别文字 (约 1-3 秒)
   ↓
[LLM 请求 stream=true] → 逐句获取回复文字
   ↓ (每攒够一句就发起TTS)
[TTS 请求 × N] → 获取每句的 PCM 音频
   ↓ (边下载边播放)
播放第1句音频... 同时下载第2句...
```

> 关键优化: LLM 使用流式输出，按标点分句，每句独立调用 TTS 并排队播放。
> 这样首句回复的延迟 = ASR耗时 + LLM首句耗时 + TTS首句耗时 ≈ 3-5 秒。

#### 3.2.4 lcd_display — LCD 显示模块

职责:
- 基于 LVGL 图形库渲染 UI
- 根据设备状态切换显示画面
- 显示对话文字（自动滚动）

### 3.3 应用状态机

```
                    ┌─────────┐
           开机     │         │  配网成功
        ┌────────→ │  IDLE   │ ←──────────┐
        │          │ (待机)  │            │
        │          └────┬────┘            │
        │               │ 按键按下        │
        │               ↓                │
        │          ┌─────────┐           │
        │          │RECORDING│           │
        │          │ (录音中)│           │
        │          └────┬────┘           │
        │               │ 按键松开       │
        │               ↓                │
        │          ┌─────────┐           │
        │          │   ASR   │           │
        │          │(语音识别)│           │
        │          └────┬────┘           │
        │               │ 识别完成       │
        │               ↓                │
        │          ┌─────────┐           │
        │          │  LLM    │           │
        │          │(大模型)  │           │
        │          └────┬────┘           │
        │               │ 回复生成       │
        │               ↓                │
        │          ┌─────────┐           │
        │          │   TTS   │           │
        │          │(语音合成)│           │
        │          └────┬────┘           │
        │               │ 音频就绪       │
        │               ↓                │
        │          ┌─────────┐           │
        │          │PLAYING  │           │
        │          │ (播放中)│           │
        │          └────┬────┘           │
        │               │ 播放完毕       │
        └───────────────┘                │
                                         │
        Wi-Fi未连接 ──→ WIFI_CONFIG ─────┘
                        (配网模式)
```

**状态转换表**:

| 当前状态 | 事件 | 目标状态 | 动作 |
|---------|------|---------|------|
| BOOT | Wi-Fi 已保存 | CONNECTING | 连接 Wi-Fi |
| BOOT | 无 Wi-Fi 配置 | WIFI_CONFIG | 进入配网 |
| CONNECTING | 连接成功 | IDLE | 显示待机界面 |
| CONNECTING | 连接超时 | WIFI_CONFIG | 进入配网 |
| WIFI_CONFIG | 配网成功 | CONNECTING | 重新连接 |
| IDLE | 按键按下 | RECORDING | 开始录音，LCD 显示录音中 |
| RECORDING | 按键松开 | ASR | 停止录音，上传 ASR |
| RECORDING | 超过 10 秒 | ASR | 自动停止录音 |
| ASR | 识别成功 | LLM | 发送识别文字到 LLM |
| ASR | 识别失败 | IDLE | 提示"没听清" |
| LLM | 开始流式返回 | TTS | 攒句并发起 TTS |
| TTS | 音频就绪 | PLAYING | 开始播放 |
| PLAYING | 播放完毕 | IDLE | 恢复待机界面 |
| 任意状态 | Wi-Fi 断开 | CONNECTING | 尝试重连 |
| 任意状态 | 按键按下 (录音/处理中) | — | 忽略或取消当前操作 |

---

## 4. UI 设计

### 4.1 屏幕布局 (320×240, 横屏)

```
┌────────────────────────────────────────────┐
│  [Wi-Fi图标]  小乖AI 语音助手     [音量]   │  ← 状态栏 (24px)
├────────────────────────────────────────────┤
│                                            │
│   AI: 你好！我是小乖AI，有什么可以帮你？    │  ← 对话区 (180px)
│                                            │
│   用户: 今天天气怎么样？                    │
│                                            │
│   AI: 今天北京晴天，气温25度...             │
│                                            │
├────────────────────────────────────────────┤
│            [ 按住说话 ]                     │  ← 提示栏 (36px)
└────────────────────────────────────────────┘
```

### 4.2 各状态 UI 画面

| 状态 | 屏幕显示 | LED |
|------|---------|-----|
| IDLE | "按住说话" + 上次对话摘要 | 熄灭或缓慢呼吸 |
| WIFI_CONFIG | 显示二维码或提示"请用ESP-Touch配网" | 快闪 |
| CONNECTING | "正在连接Wi-Fi..." + 转圈动画 | 慢闪 |
| RECORDING | 显示波形动画 + 录音时长 "00:03" | 常亮 |
| ASR | "正在识别..." + 加载动画 | — |
| LLM | "思考中..." + 动画 或 逐字显示回复 | — |
| TTS+PLAYING | 显示完整对话文字 + 播放波形 | 呼吸灯 |

---

## 5. 引脚总表

| GPIO | 功能 | 方向 | 说明 |
|------|------|------|------|
| 0 | BOOT 按键 | IN | 按住说话 (低电平有效) |
| 1 | I2C SDA | IO | ES7210/ES8311/PCA9557/FT5x06 共用 |
| 2 | I2C SCL | IO | 同上 |
| 5 | 摄像头 XCLK | OUT | MVP 不使用 |
| 12 | I2S DIN | IN | ES7210 麦克风数据输入 |
| 13 | I2S WS | OUT | I2S 字选择 |
| 14 | I2S BCLK | OUT | I2S 位时钟 |
| 38 | I2S MCLK | OUT | I2S 主时钟 |
| 39 | LCD DC | OUT | LCD 数据/命令 |
| 40 | LCD MOSI (SPI) | OUT | LCD SPI 数据 |
| 41 | LCD SCLK (SPI) | OUT | LCD SPI 时钟 |
| 42 | LCD 背光 | OUT | PWM 亮度控制 (低有效) |
| 45 | I2S DOUT | OUT | ES8311 扬声器数据输出 |
| 48 | 板载 LED | OUT | 状态指示 |

---

## 6. 性能指标

| 指标 | 目标值 | 说明 |
|------|-------|------|
| 开机到可用 | < 5 秒 | Wi-Fi 已保存的情况下 |
| 录音延迟 | < 100 ms | 按键到开始录音 |
| ASR 延迟 | < 3 秒 | 含网络上传 + 识别 |
| 首字回复延迟 | < 5 秒 | 从松开按键到开始播放回复 |
| 总延迟 (端到端) | < 8 秒 | 按键 → 听到第一句回复 |
| 最大录音时长 | 10 秒 | 超时自动停止 |
| 连续使用 | 不限 | USB 供电，无电池限制 |
| 内存占用 | SRAM < 400KB | 音频缓冲区放 PSRAM |

---

## 7. 错误处理策略

| 错误场景 | 处理方式 |
|---------|---------|
| Wi-Fi 连接失败 | 进入配网模式，屏幕提示用户 |
| Wi-Fi 中途断开 | 暂停当前操作，自动重连，屏幕提示 |
| ASR 请求超时/失败 | 屏幕提示"网络不太好，再试一次？"，回到 IDLE |
| ASR 识别为空 | 屏幕提示"没听清，再说一次？"，回到 IDLE |
| LLM 请求超时/失败 | 屏幕提示"AI 暂时无法回答"，回到 IDLE |
| TTS 请求失败 | 仅在屏幕上显示文字回复（降级方案） |
| 录音数据为空/异常 | 丢弃并提示，回到 IDLE |
| HTTPS 证书错误 | 编译时嵌入根证书，运行时校验 |
| API 鉴权失败 | 屏幕提示"请检查 API Key 配置" |

---

## 8. 安全设计

- **API Key 存储**: 使用 ESP32 的 NVS (Non-Volatile Storage) 加密分区存储 API Key，不硬编码在代码中
- **HTTPS**: 所有 API 请求均使用 TLS 1.2+，编译时嵌入火山引擎根证书
- **Wi-Fi 密码**: 使用 ESP-IDF 内置的 Wi-Fi 凭据存储（加密）
- **设备标识**: 使用 ESP32 的 MAC 地址或 eFuse 中的芯片 ID 作为设备唯一标识

---

## 9. 开发依赖

| 依赖 | 版本要求 | 用途 |
|------|---------|------|
| ESP-IDF | v5.2+ | 开发框架 |
| LVGL | v8.x (ESP-IDF component) | LCD UI 渲染 |
| cJSON | ESP-IDF 内置 | JSON 解析 |
| mbedTLS | ESP-IDF 内置 | HTTPS/TLS |
| esp_http_client | ESP-IDF 内置 | HTTP 请求 |

---

## 10. 项目文件结构

```
xiaoguiai/
├── CMakeLists.txt                    # 顶层构建文件
├── sdkconfig.defaults                # ESP-IDF 默认配置
├── partitions.csv                    # 自定义分区表
├── main/
│   ├── CMakeLists.txt                # main 组件构建文件
│   ├── main.c                        # 入口：初始化所有模块 + 状态机
│   ├── Kconfig.projbuild             # menuconfig 可配置项(API Key等)
│   └── include/
│       └── board_config.h            # 硬件引脚定义（上文第5节）
├── components/
│   ├── wifi_manager/
│   │   ├── CMakeLists.txt
│   │   ├── wifi_manager.h
│   │   └── wifi_manager.c            # Wi-Fi 连接与配网
│   ├── audio_hal/
│   │   ├── CMakeLists.txt
│   │   ├── audio_hal.h
│   │   ├── es7210.c                  # ES7210 ADC 驱动
│   │   ├── es8311.c                  # ES8311 DAC 驱动
│   │   ├── pca9557.c                 # PCA9557 IO扩展驱动
│   │   └── audio_hal.c               # 音频录放统一接口
│   ├── doubao_api/
│   │   ├── CMakeLists.txt
│   │   ├── doubao_api.h
│   │   ├── doubao_asr.c              # 语音识别 API
│   │   ├── doubao_llm.c              # 豆包大模型 API
│   │   └── doubao_tts.c              # 语音合成 API
│   └── lcd_display/
│       ├── CMakeLists.txt
│       ├── lcd_display.h
│       ├── lcd_display.c             # LCD 初始化与 LVGL 集成
│       └── ui_screens.c              # 各状态 UI 画面定义
└── ARCHITECTURE.md                   # 架构说明文档
```

---

## 11. 配置项 (menuconfig)

用户通过 `idf.py menuconfig` 可配置的参数:

```
XiaoguAI Configuration
├── Wi-Fi Settings
│   ├── Wi-Fi SSID          (string)
│   └── Wi-Fi Password      (string, password)
├── Doubao API Settings
│   ├── Volcengine App ID   (string)
│   ├── Volcengine Token    (string, password)
│   ├── Doubao API Key      (string, password)
│   ├── Doubao Endpoint ID  (string)
│   └── TTS Voice Type      (string, default: BV002_streaming)
├── Audio Settings
│   ├── Max Recording Time  (int, default: 10, unit: seconds)
│   └── Speaker Volume      (int, default: 80, range: 0-100)
└── System Settings
    ├── LLM Max Tokens      (int, default: 200)
    └── System Prompt       (string)
```

---

## 12. 测试计划

### 12.1 单元测试

| 模块 | 测试项 |
|------|-------|
| audio_hal | I2S 录音能正确采集 PCM 数据 |
| audio_hal | I2S 播放能输出声音 |
| audio_hal | 功放开关控制正常 |
| doubao_asr | 构造 PCM 数据调用 ASR，验证返回文字 |
| doubao_llm | 构造请求调用 LLM，验证流式返回 |
| doubao_tts | 构造文字调用 TTS，验证返回 PCM |
| wifi_manager | 模拟连接/断开/重连场景 |

### 12.2 集成测试

| 测试项 | 验证标准 |
|-------|---------|
| 完整对话流程 | 按住说话 → 5 秒内听到回复 |
| Wi-Fi 配网 | SmartConfig 60 秒内完成配网 |
| 连续对话 10 次 | 无崩溃，无内存泄漏 |
| 网络断开恢复 | 断网后重连，功能恢复正常 |
| 10 秒超长录音 | 正确录制和识别 |
| 极短录音 (<1秒) | 友好提示"太短了" |

### 12.3 压力测试

| 测试项 | 验证标准 |
|-------|---------|
| 连续运行 24 小时 | 无内存泄漏，无看门狗复位 |
| 快速连按按键 | 不会导致状态机异常 |
| API 全部超时 | 优雅降级，不崩溃 |

---

## 13. 后续迭代路线图

| 版本 | 特性 | 说明 |
|------|------|------|
| v1.0 | MVP: 按键说话 + 单轮对话 | 本 Spec 范围 |
| v1.1 | 多轮对话 | 维护会话上下文 (最近 5 轮) |
| v1.2 | 流式优化 | ASR 流式上传 + LLM+TTS 流水线 |
| v2.0 | 离线唤醒词 | "小乖" 唤醒，替代按键 |
| v2.1 | 摄像头视觉 | 拍照 + 视觉问答 |
| v2.2 | 蓝牙音箱模式 | 连接手机当蓝牙音箱 |
| v3.0 | 本地小模型 | 离线基础对话能力 |

---

## 14. 风险与对策

| 风险 | 影响 | 对策 |
|------|------|------|
| ESP32-S3 SRAM 不足以同时缓冲音频 + HTTP | 内存溢出 | 利用 8MB PSRAM 存音频，HTTP 使用流式收发 (4KB buffer) |
| 火山引擎 API 响应慢 (>5s) | 用户体验差 | 设置超时机制 + 屏幕友好提示 + 可重试 |
| ASR 对环境噪音敏感 | 识别错误多 | ES7210 支持 AEC 回声消除，利用其降噪能力；提示用户靠近说话 |
| Base64 编码大音频耗时 | 增加延迟 | 使用硬件加速或优化编码算法，PSRAM 中操作 |
| ST7789 LVGL 渲染占用 CPU | 影响音频实时性 | UI 渲染放低优先级任务，音频放高优先级 |
| 火山引擎 API 变更/限流 | 服务不可用 | 预留 API 版本配置，支持降级到纯文字显示 |
