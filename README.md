# AI 万能控制器

> **把 AI 编程工作台装进一块开发板：说出需求，让设备协助写代码、跑测试、看报错，再把成果变成可以长期独立运行的触屏控制应用。**

视频：www.bilibili.com/video/BV11Y2FzCETQ/

基于 **ESP32-P4 + ESP32-C6** 的触屏 AI 与 MicroPython 控制器。本仓库是 **0.1.0 早期预览版**，当前适配 JC4880P443C_I_W V3 开发板。

系统将 **Agent Harness、MicroPython 解释器、工程与文件管理系统集成到 P4 本地运行**。云端模型负责推理，P4 负责工具调度、文件读写、程序执行和状态管理，C6 通过 ESP-Hosted 提供 Wi-Fi 协处理。

联网并配置模型服务后，你可以通过文字或语音描述需求，让 Agent 读取工程、修改代码、运行程序、观察真实输出并迭代修复。开发完成后，工程可以脱离对话独立运行；即使没有网络和 API Key，也依然能在设备上启动、停止、编辑和调试本地程序。

**使用流程：**

`自然语言 / 语音需求 → Agent 编写与调试 → MicroPython 独立运行 → 触屏面板交互 → 快照保存与继续迭代`

显示、触摸、音频、SD 卡和无线协处理器适配集中在独立的板级组件中，界面根据 LVGL 实际分辨率等比布局，工程、会话、Agent 和程序运行逻辑由通用组件实现。对于采用 ESP32-P4 + ESP32-C6 架构并具备相应存储与外设的开发板，可以通过新增板级组件、调整驱动与资源配置进行移植，无需重写整个应用。

## 已实现功能

- **设备端 Agent Harness**：支持对话、开发、调试三种权限模式和连续工具调用，让模型在设备上完成“读写文件—运行—观察—修复”的闭环；默认启用思考模式，任务可以随时中止。
- **本机 MicroPython 运行时**：内嵌于 ESP-IDF 固件，支持工程运行、交互 REPL、异步停止、解释器重置和受限 `_thread`；工程从干净环境启动，退出后回收面板与 GPIO。
- **完整的工程与文件管理**：工程浏览与启动目标分离，可在运行 A 工程时浏览 B 工程；支持新建、复制、重命名、导入导出、文件浏览、文本编辑、快照创建和恢复。
- **用 Python 创建触屏应用**：通过 `panel` 模块创建标签、按钮、开关、滑块、输入框、下拉框、进度条和日志框，无需编写 LVGL C 代码，也无需手工计算像素坐标。
- **让控制程序自己调用 AI**：提供 `ai.ask()` 与独立多轮 `ai.Session`，程序无需持有 API Key；调用按工程授权、可撤销、可限制次数，也不会继承开发会话的文件和硬件权限。
- **多会话与语音交互**：支持会话自动命名、中文重命名、历史原文、上下文压缩和删除；按住录音、松手识别、上滑取消，识别结果可插入对话或会话名称。
- **权限边界与故障恢复**：系统持有真实硬件和文件句柄，MicroPython 与 Agent 通过受限接口访问；支持三级授权、资源冲突检查、输出限流、SD 拔插恢复和 Agent 自动快照。
- **网络与系统维护**：支持 Wi-Fi 扫描、保存、连接和重试；模型、语音、搜索、抓取四类服务可独立配置地址、模型和 API Key，并进行连接测试。
- **为中文触屏操作打磨的界面**：薄荷绿主题、中文与等宽西文字体、按实际显示尺寸等比适配的 LVGL 界面，并提供 SD 空间明细、资源完整性检查和二次确认格式化。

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
3. **编辑源码**：从工程主页进入文件列表，选择文本文件。保存会显示结果；“上级”返回文件列表，存在未保存修改时先确认。编辑工具支持选区、复制、剪切、粘贴和单步撤销/重做。
4. **Agent 对话**：从工程会话列表新建或打开会话，输入需求后发送。回复按收到的内容实时显示。首轮完成后自动生成本地短标题，可在“管理会话”中重命名、压缩、查看原文或删除。
5. **语音输入**：按住“按住说话”开始，松手上传识别；按住期间上滑取消。语音识别结果只在原输入内容未变化时插入。
6. **快照和恢复**：在工程快照页创建或恢复快照。恢复有独立确认，操作期间不要断电或拔卡。
7. **系统维护**：在“系统”中查看硬件状态、配置 Wi-Fi 和云服务、检查 SD 资源。格式化会清除整张卡，必须连续两次确认。
8. **程序权限**：显示、外设和程序 AI 等能力受工程设置约束；硬件授权页可切换谨慎/普通/自主等级，列表直接显示每个引脚的实时授权和占用状态，同一按钮在当前未授权时执行“授权”、已授权时执行“撤销”。普通模式启动自检后无默认硬件授权；请按实际用途授权，示例不会访问未声明的硬件或网络。

### 面板模块

`panel.add(类型, 可选文本)` 使用位置参数创建 `LABEL`、`BUTTON`、`SWITCH`、`SLIDER`、`INPUT`、`DROPDOWN`、`PROGRESS` 或 `LOG` 控件。控件方法包括 `id()`、`set_text()`、`get_text()`、`set_value()` 和 `get_value()`；文本方法适用于标签、按钮、输入框和日志框，数值方法适用于开关、滑块、选择框和进度条。

`panel.poll()` 返回一个 `(控件 ID, 数值)` 元组，没有事件时返回 `None`；按钮事件的数值为 1。`panel.clear()` 清空当前面板。面板最多 24 个控件，事件队列最多 16 项，日志框单控件上限 8192 字符。页面始终保留“返回 / 终端 / 停止”系统入口，程序退出或解释器重置会回收控件和过期事件。

```python
import panel, time
label = panel.add(panel.LABEL, "等待按钮")
button = panel.add(panel.BUTTON, "计数")
count = 0
while True:
    event = panel.poll()
    if event and event[0] == button.id():
        count += 1
        label.set_text("已点击 " + str(count))
    time.sleep_ms(20)
```

### 模型上下文

“系统 → 云服务 → 模型”中的“上下文 / KiB”控制发送给模型的本地历史裁剪和界面百分比，范围为 16–256 KiB，默认 64 KiB。该数值是序列化消息 JSON 的字节数，不是模型分词后的 token 数，也不会改变服务端模型自身的上下文窗口。

### 编辑器操作

- 点击文本定位光标，或使用编辑主页的“左移 / 右移”逐字符移动；“键盘”控制软键盘显示，键盘上的“完成 / 关闭”键可收起键盘。
- 在“编辑工具”中点击“附加”记录选区起点，再移动光标到终点，然后选择“复制”或“剪切”。点击“粘贴”将剪贴板内容插入当前光标位置。
- “撤销 / 重做”当前为单步操作。“删除”删除光标后一个字符，“附加选区”把选中文字作为下一条 Agent 消息的附件。
- 单文件编辑上限为 64 KiB。保存时会拒绝覆盖编辑期间被外部修改的文件；未保存返回需要再次确认。

## 移植到其他开发板

当前固件只验证了 JC4880P443C_I_W V3，但板级驱动与通用功能已经分层。移植时主要新增一个 `board_*` 组件，并更新组件依赖、硬件配置和开放资源规则。相同或兼容的显示、触摸、音频及 SD 控制器可以直接复用现有驱动代码；更换控制器或总线接口时，需要替换对应的底层实现。

### 硬件基线

完整功能建议以以下配置为起点：

- **主控与存储**：ESP32-P4，建议 32 MB PSRAM 和 16 MB Flash。当前 MicroPython GC 堆为 4 MiB，分区表按 16 MB Flash 设计；容量不同时需要同步调整。
- **显示与触摸**：ESP-IDF 和 `esp_lvgl_port` 可驱动的显示屏及触摸控制器。现有实现使用 480×800、RGB565、ST7701S MIPI-DSI 和 GT911。
- **本地存储**：FAT32 SD 卡。系统具有内部存储降级路径，但标准资源、工程和数据交付以 SD 卡为主。
- **语音输入**：可提供 16 kHz、16 位、单声道录音的 I2S 麦克风或音频编解码器。
- **无线网络**：通过 SDIO 连接 ESP32-C6，并运行配套的 ESP-Hosted `network_adapter` 固件。采用相同架构时可复用 `c6/`。

### 1. 创建板级组件

复制现有板级组件，并将目录名替换为新板型：

```bash
cp -a components/board_jc4880p443 components/board_yourboard
```

保留 `include/board.h` 中的公共接口，根据新硬件修改以下实现：

| 文件 | 需要适配的内容 |
|---|---|
| `include/board.h` | 屏幕分辨率、SD 挂载点和板级函数声明 |
| `board.c` | 显示与触摸初始化、LVGL 端口、背光、SDMMC、内部存储、维护按键和工作区根目录 |
| `board_audio.c` | I2S 引脚、音频编解码器、I2C 控制地址、PA 和录音参数 |
| `board_wifi.c` | Wi-Fi 扫描与连接；继续使用 ESP-Hosted 时通常可以复用 |

初次移植建议保留 `/sdcard`、`/internal` 挂载点和 `storage` 内部分区名称，以减少通用组件中的路径改动。更换显示屏时，需要同步修改初始化命令、总线参数、颜色格式和 `board_lvgl_init()` 中使用的 `esp_lvgl_port` 接口。

### 2. 更新组件依赖与板型名称

在新组件的 `idf_component.yml` 中声明实际使用的显示、触摸和音频驱动，并检查其 `CMakeLists.txt` 中的源文件、依赖及嵌入文件。

将以下文件中 `REQUIRES` 的 `board_jc4880p443` 替换为新组件名：

- `main/CMakeLists.txt`
- `components/cloud/CMakeLists.txt`
- `components/workspace/CMakeLists.txt`
- `components/micropython/CMakeLists.txt`

同时在 `components/micropython/CMakeLists.txt` 更新 `MICROPY_BOARD`，在 `components/micropython/board/mpconfigboard.h` 更新 `MICROPY_HW_BOARD_NAME`。需要调整内存配置时，也应检查该文件中的 GC 堆和任务栈设置。

### 3. 配置 C6、PSRAM 和 Flash

检查 `sdkconfig.defaults`：

- 根据芯片修订和实际容量调整 PSRAM、Flash 配置。
- 根据原理图修改 `CONFIG_ESP_HOSTED_PRIV_SDIO_PIN_*`、C6 复位 GPIO、复位有效电平和 SDIO 位宽。
- SD 与 C6 当前分别使用 SDMMC Slot 0 和 ESP-Hosted SDIO Slot 1；改变插槽或复用引脚时，需要同时检查板级代码和 ESP-Hosted 配置。

16 MB Flash 可以继续使用现有 `partitions.csv`。其他容量需要重新划分应用与 `storage` 分区，并确认固件、资源包和工作数据均有足够空间。C6 型号或接口发生变化时，还需同步调整 `c6/` 中的协处理器固件配置。

### 4. 更新资源清单、Agent 说明和外设权限

在新板级组件中维护两份随固件嵌入的文件：

- `resource_manifest.json`：记录屏幕、触摸、音频、SD、C6、系统保留资源、用户外设和停止后的默认状态。
- `AGENT_BOARD.md`：向 Agent 说明实际接口、驱动能力、接线限制和已确认边界。

`include/board.h` 定义通用的引脚能力与总线映射结构。每款板在自身 `board.c` 中实现 `board_pin_resources()`、`board_pin_resource()` 和 `board_peripheral_pins()`，声明扩展连接器、数字 IO/PWM/ADC 能力及固定用户总线引脚；另通过 `board_uart_config()` 声明 UART 端口、TX/RX 和 `uart_mode_t` 工作模式。普通 UART、RS485 半双工及收发器差异都在板级支持包中处理。`components/micropython/modcontroller.c` 的授权、冲突检查和停止回收使用这些描述，不直接绑定某一款板的扩展引脚。

硬件授权页同样根据 `board_pin_resources()` 返回的数组动态分配行，逐行显示实时读写授权和占用者，并用同一个按钮切换授权/撤销。新增或减少引脚、修改连接器名称时不需要改授权页；没有硬件能力的系统保留引脚不应加入数组。

Agent 系统提示由通用规则和随板嵌入的 `AGENT_BOARD.md` 组成。通用规则保留 Harness、工具使用、权限申请和验证流程；完整通用 MicroPython 接口由 `components/cloud/AGENT_MICROPYTHON.md` 嵌入并注入，接口变化时应同步更新。板级说明只写该板的接口、复用、限制和查询方式。注入的是说明文本本身，板上 Agent 不能凭主机源码或文档路径读取文件，应通过 `resources` 工具、`controller.resources()/permissions()` 和工程 `AGENTS.md` 获取实际信息。

资源清单与代码描述必须一致。系统资源、复用冲突和无法可靠限制的能力不得开放。普通 GPIO 停止后默认通过 `gpio_reset_pin()` 回到浮空输入；新板若需要其他停止状态，应同步调整清理实现并实测外部负载。

### 5. 检查不同屏幕下的界面

通用界面通过 `components/app_ui/ui_layout.c` 读取 LVGL 显示对象的实际宽高，并以 480×800 逻辑坐标等比缩放。大多数页面无需因分辨率变化重新排版，但仍需检查：

- 触摸坐标方向、屏幕旋转和显示偏移；
- 不同宽高比下的留白、滚动区域和系统停止入口；
- 字体实际显示大小、键盘高度及输入框可见性；
- LVGL 缓冲区是否适合新分辨率，以及 PSRAM 余量是否充足。

### 6. 构建并验证移植结果

按照上文的构建步骤先生成 C6 固件，再构建 P4 主固件。烧录后至少验证：

1. 显示、触摸方向、键盘和不同页面之间的导航。
2. SD 挂载、资源安装、文件保存、快照恢复和离线示例。
3. MicroPython REPL、工程运行、停止、重置及重复启动。
4. C6 扫描与联网、云服务、语音识别，以及程序 AI 调用。
5. 仅开放清单中声明的外设，读写授权、资源冲突、撤销和停止后的引脚状态符合硬件设计。

可运行 `tests/serial_smoke.py` 检查基础启动与运行标志；触摸体验、真实语音和外部硬件动作仍需在实际板型上验证。

## 自动回归

连接开发板并确认 `/dev/ttyACM0` 为 P4 串口后，可运行：

```bash
python3 -m pip install pyserial
python3 tests/serial_smoke.py --seconds 50
python3 tests/peripheral_smoke.py
```

这些脚本覆盖启动、MicroPython、`_thread`、工作空间、面板、权限以及用户 GPIO/PWM/ADC/I²C/SPI/UART 的初始化、冲突、撤销、重开和解释器重置回收。当前板的 UART 连接 MAX485。外设专项测试会操作 GPIO20 等扩展引脚并发送一个 SPI 测试字节，连接外部电路后应先核对影响。它们不能替代触摸、语音、真实云服务、传感器采样精度、总线电气收发或外部执行器的现场验收。

## 字体再生成

仓库已包含生成后的字体 C 文件，中文字体覆盖完整 GB2312（7445 个字符，含 6763 个汉字）及当前资源字符，字模直接随固件提供，无需从 SD 卡动态加载。只有修改字体覆盖范围时才需要安装 Node.js 与 `lv_font_conv`，再参考 `tools/generate_ui_font.py` 和 `tools/font_converter` 的配置执行；完整 GB2312 生成使用 `--gb2312` 参数。原始 Noto 字体和 OFL 许可位于 `resources/fonts`。

## 许可

本项目有权授权的自有代码、界面和资源文档采用 **MIT + NO CLAUDE License（MITNC-1.0）**，SPDX 标识为 `LicenseRef-MITNC-1.0`，完整条款见 [LICENSE](LICENSE)。该许可包含针对 Anthropic 的明确排除，属于源码可用许可，不等同于标准 MIT 或 OSI 开源许可。

第三方组件不被重新授权：

- MicroPython、LVGL、cJSON 等保留 MIT 及各自版权文本。
- ESP-IDF、ESP-Hosted 等保留 Apache-2.0 及各自许可。
- Noto、Source Han Sans、Font Awesome 字体数据保留 SIL OFL 1.1。

详见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。`third_party/micropython` 固定自上游提交 `1befe939e149fee32bcdafd8e0a85b7888320817`，并包含本项目运行所需修改，因此发布仓库直接携带完整源码，而不是仅提供子模块引用。
