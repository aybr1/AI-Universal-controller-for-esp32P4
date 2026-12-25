# AI 万能控制器

基于 ESP32-P4 + ESP32-C6 的触屏 AI 与 MicroPython 控制器。本仓库是 **0.1.0 早期预览版**，当前适配 JC4880P443C_I_W V3 开发板。

P4 负责界面、文件、MicroPython、Agent 和云服务，C6 通过 ESP-Hosted 提供 Wi-Fi 协处理。系统支持离线运行，也允许经用户授权的程序使用屏幕和 AI 能力。

## 已实现功能

- MicroPython 工程运行、停止、交互调试和受限 `_thread`；示例无需网络或外接硬件。
- 工程浏览与启动目标分离，支持工程切换、文件浏览、文本编辑、快照创建和恢复。
- 多会话 Agent、首轮自动命名、中文重命名、历史原文、上下文压缩和会话删除。
- 默认启用思考模式，支持对话、开发和调试权限模式；程序调用 AI 可独立授权和限制次数。
- 按住录音、松手识别、录音中上滑取消；语音识别可插入对话和会话名称。
- Wi-Fi 扫描、密码保存、连接、重试和忘记网络。
- 模型、语音、搜索、抓取四类服务的地址、模型和 API Key 配置及连接测试。
- SD 容量与空间明细、资源完整性检查、操作驱动的拔插恢复和二次确认格式化。
- 薄荷绿主题、中文与等宽西文字体、按实际显示尺寸等比适配的 LVGL 界面。

## 当前限制

- 仅验证 JC4880P443C_I_W V3；板级驱动与自适应界面分离，但其他板型需要移植和实测。
- 临时工程、编辑器高级选区、外设电气反馈等尚未完整实现或验收。
- SD 写满、模拟断电、外设无响应等极端故障覆盖仍有限。
- SD 卡中的 Wi-Fi 密码和服务凭据为明文，物理持卡者可以读取。
- 本版本用于早期体验和开发验证，不应视为量产固件。

## 目录

```text
main/                  P4 应用入口、资源安装和 C6 更新
components/            板级驱动、界面、工作空间、云服务等组件
c6/                    ESP32-C6 network_adapter 固件
resources/sdcard/      可复制到 SD 卡的资源与离线示例
resources/fonts/       字体源文件及许可
third_party/micropython/ 含本项目修改的完整 MicroPython 源码
tests/                 串口与主机侧回归脚本
tools/                 资源打包和字体再生成工具
partitions.csv         P4 Flash 分区表
```

## 构建环境

- ESP-IDF **v6.1.1** 及对应 ESP32-P4、ESP32-C6 工具链。
- Python 3。ESP-IDF 组件管理器在构建时按锁文件获取托管组件。
- 串口回归脚本需要 `pyserial`。
- 只有重新生成字体才需要 Node.js 和 `lv_font_conv`；正常固件构建不需要安装它们。

精确组件版本见 `dependencies.lock` 和 `c6/dependencies.lock`。

先激活自己的 ESP-IDF 环境，例如：

```bash
source /path/to/esp-idf/export.sh
idf.py --version
```

本项目的开发环境使用以下激活脚本；路径只适用于该环境：

```bash
source "$HOME/.espressif/tools/activate_idf_051e4c4.sh"
```

### 1. 构建 C6 协处理器固件

在仓库根目录执行：

```bash
cd c6
idf.py set-target esp32c6
idf.py build
cd ..
```

必须先构建 C6，因为 P4 构建会嵌入 `c6/build/network_adapter.bin`，用于设备上的 C6 配套更新。

### 2. 构建 P4 主固件

```bash
idf.py set-target esp32p4
idf.py build
```

P4 构建还会把 `resources/sdcard` 自动打成资源包并嵌入固件。构建结果位于 `build/`，主要固件为 `build/ai_universal_controller.bin`。

### 3. 烧录

开发板连接后，按实际 P4 USB 串口调整设备名：

```bash
idf.py -p /dev/ttyACM0 flash
```

需要查看日志时：

```bash
idf.py -p /dev/ttyACM0 monitor
```

串口监视会占用设备，执行主机侧测试前请先退出监视。不要在未确认芯片和串口的情况下擦除 Flash。

## 准备 SD 卡

使用 FAT32 卡，将 `resources/sdcard` **目录内的内容**复制到卡根目录。至少应得到：

```text
/resources/manifest.json
/resources/config/credentials.example.json
/resources/config/wifi.example.json
/workspaces/offline_demo/project/main.py
/SHA256SUMS
```

在 Linux 且 SD 卡挂载于 `/media/$USER/SDCARD` 时，可使用：

```bash
cp -a resources/sdcard/. "/media/$USER/SDCARD/"
cd "/media/$USER/SDCARD"
sha256sum -c SHA256SUMS
```

首次启动也会安装固件内嵌的公开资源，但完整构建验证要求仓库中的资源源文件齐全。

### 配置 Wi-Fi 和 API Key

在 SD 卡创建 `/system/config`，再复制模板：

```bash
mkdir -p /media/$USER/SDCARD/system/config
cp /media/$USER/SDCARD/resources/config/credentials.example.json \
   /media/$USER/SDCARD/system/config/credentials.json
cp /media/$USER/SDCARD/resources/config/wifi.example.json \
   /media/$USER/SDCARD/system/config/wifi.json
```

编辑 `wifi.json` 填入实际 SSID 和密码，编辑 `credentials.json` 填入服务地址、模型和 Key。也可以插卡后通过“系统 → 无线网络 / 云服务”修改。

真实凭据文件不属于公开资源，不要提交到 Git。模板中的 `paste-your-key-here` 不会被当作有效 Key。

## 基本使用

1. **离线体验**：在“运行”页选择启动工程，打开随附的“离线线程示例”，启动后可操作触摸面板；“停止程序”可中断运行。
2. **浏览与运行分离**：“工程”页点击工程只浏览文件和设置。浏览未启动的工程时，使用“切换至该工程”改变运行实例；已有其他工程运行时需要确认停止并运行。
3. **编辑源码**：从工程主页进入文件列表，选择文本文件。保存会显示结果；“上级”返回文件列表，存在未保存修改时先确认。
4. **Agent 对话**：从工程会话列表新建或打开会话，输入需求后发送。首轮完成后自动生成本地短标题，可在“管理会话”中重命名、压缩、查看原文或删除。
5. **语音输入**：按住“按住说话”开始，松手上传识别；按住期间上滑取消。语音识别结果只在原输入内容未变化时插入。
6. **快照和恢复**：在工程快照页创建或恢复快照。恢复有独立确认，操作期间不要断电或拔卡。
7. **系统维护**：在“系统”中查看硬件状态、配置 Wi-Fi 和云服务、检查 SD 资源。格式化会清除整张卡，必须连续两次确认。
8. **程序权限**：显示、GPIO 和程序 AI 等能力受工程设置约束；请按实际用途授权，示例不会访问未声明的硬件或网络。

## 自动回归

连接开发板并确认 `/dev/ttyACM0` 为 P4 串口后，可运行：

```bash
python3 -m pip install pyserial
python3 tests/serial_smoke.py --seconds 50
```

该脚本覆盖启动、MicroPython、`_thread`、工作空间、面板和资源准备等标志。它不能替代触摸、语音、真实云服务或外设的现场验收。

## 字体再生成

仓库已包含生成后的字体 C 文件。只有修改字体覆盖范围时才需要安装 Node.js 与 `lv_font_conv`，再参考 `tools/generate_ui_font.py` 和 `tools/font_converter` 的配置执行。原始 Noto 字体和 OFL 许可位于 `resources/fonts`。

## 许可

本项目有权授权的自有代码、界面和资源文档采用 **MIT + NO CLAUDE License（MITNC-1.0）**，SPDX 标识为 `LicenseRef-MITNC-1.0`，完整条款见 [LICENSE](LICENSE)。该许可包含针对 Anthropic 的明确排除，属于源码可用许可，不等同于标准 MIT 或 OSI 开源许可。

第三方组件不被重新授权：

- MicroPython、LVGL、cJSON 等保留 MIT 及各自版权文本。
- ESP-IDF、ESP-Hosted 等保留 Apache-2.0 及各自许可。
- Noto、Source Han Sans、Font Awesome 字体数据保留 SIL OFL 1.1。

详见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。`third_party/micropython` 固定自上游提交 `1befe939e149fee32bcdafd8e0a85b7888320817`，并包含本项目运行所需修改，因此发布仓库直接携带完整源码，而不是仅提供子模块引用。
