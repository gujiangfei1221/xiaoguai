# XiaoguAI · 小顾同学

基于 **立创 ESP32-S3 实战派** 的开源桌面语音助手。按住 BOOT 说话，云端识别 → 豆包大模型思考 → 语音播报，屏幕以 **NOMI 风格纯表情脸** 反馈状态与情绪。

---

## 项目亮点

| 能力 | 说明 |
|------|------|
| **完整语音链路** | 火山 ASR → 豆包 LLM → 豆包 TTS 2.0，端到端可在设备上跑通 |
| **多轮对话** | 最多 **5 轮**上下文记忆，支持连续追问（滑动窗口，可配置） |
| **按句情绪表情** | LLM 按句输出 JSON（文本 + emotion），TTS 播放时 **逐句切换表情** |
| **纯表情脸 UI** | 全屏黑底 + 双眼动画，无文字干扰；待机循环调皮小动作（眨眼 / wink / 偷看等） |
| **连贯播报** | 分段 TTS 后 PCM 拼接 + codec 常开，长回答不断句、不卡顿 |
| **角色人设** | System Prompt 可配置，默认 **「小顾同学」** AI 助理人格 |
| **一键烧录** | `build_flash.bat` 自动检测 COM 口，Windows 友好 |
| **密钥安全** | API Key / Wi-Fi 密码仅存本地 `sdkconfig`，仓库模板化，不泄露 |

---

## 演示流程

```
按住 BOOT ──→ 松开 ──→ ASR ──→ LLM（带历史）──→ 按句 TTS ──→ 按句换脸播放
                ↑                                    │
                └──────── 待机表情动画 ←──────────────┘
```

---

## 硬件支持

| 项目 | 规格 |
|------|------|
| 开发板 | 立创·实战派 ESP32-S3（16MB Flash + 8MB PSRAM） |
| 麦克风 | ES7210（双 MIC 混音） |
| 扬声器 | ES8311 + NS4150B 功放（PCA9557 控制） |
| 屏幕 | ST7789 320×240 + LVGL |
| 交互 | BOOT 键按住说话 |

---

## 目录结构

ESP-IDF 标准布局，**无需大改**。源码按模块拆在 `components/`，职责清晰：

```
xiaoguiai/
├── main/                    # 应用入口、状态机、语音流水线
│   ├── main.c
│   └── Kconfig.projbuild    # Wi-Fi / API / 系统配置项
├── components/
│   ├── board/               # 引脚与板级常量
│   ├── audio_hal/           # I2S、ES7210/ES8311、录音/播放
│   ├── wifi_manager/        # STA 连接、SmartConfig 配网
│   ├── doubao_api/          # 火山 ASR / 豆包 LLM / TTS HTTP
│   └── lcd_display/         # ST7789 + LVGL 表情脸 (ui_face)
├── docs/
│   ├── SPEC.md              # 产品规格（部分条目为早期规划，以代码为准）
│   └── ARCHITECTURE.md      # 系统架构与引脚
├── sdkconfig.defaults       # 硬件/系统默认（可提交）
├── sdkconfig.example        # 密钥字段模板
├── build_flash.bat          # Windows 一键编译烧录
└── README.md
```

**本地生成、不提交：** `build/` · `managed_components/` · `sdkconfig`（含密钥）

---

## 快速开始

### 环境

- [ESP-IDF v5.4+](https://docs.espressif.com/projects/esp-idf/)
- USB 数据线（非仅充电）

### 配置密钥

```bash
idf.py menuconfig
```

进入 **XiaoguAI Configuration**，填写：

- Wi-Fi SSID / Password（或留空，使用 SmartConfig）
- 火山 App ID、Token
- 豆包 API Key、Endpoint ID

也可参考 [`sdkconfig.example`](sdkconfig.example)。**切勿提交 `sdkconfig`。**

### 编译烧录

```bat
build_flash.bat COM3 no
```

`no` 表示烧录后不打开串口监视器；省略则自动 `flash monitor`。

---

## 技术栈

| 层级 | 选型 |
|------|------|
| 框架 | ESP-IDF 5.4 · FreeRTOS |
| UI | LVGL 8 · 自研 `ui_face` 表情引擎 |
| 音频 | esp_codec_dev · I2S 双工 |
| 云端 | 火山引擎 ASR v3 · 豆包 Ark LLM · Seed-TTS 2.0 |
| 存储 | 录音/TTS 缓冲优先 PSRAM |

---

## 安全说明

| 文件 | 提交 Git？ | 说明 |
|------|------------|------|
| `sdkconfig` | **否** | 含 Wi-Fi 密码、API Key |
| `sdkconfig.defaults` | 是 | 无密钥 |
| `sdkconfig.example` | 是 | 占位模板 |

若误推送密钥，请立即在火山控制台 **轮换 API Key** 并修改 Wi-Fi 密码。

---

## 文档

- [docs/SPEC.md](docs/SPEC.md) — 产品规格与引脚总表
- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) — 模块划分与状态机

---

## 后续可扩展

- 关键词唤醒（WakeNet）
- NVS 持久化对话 / 配置
- 离线 VAD 免按键
- 更多表情与自定义唤醒词

---

## License

MIT（如未指定，推送 GitHub 前可自行添加 `LICENSE` 文件）
