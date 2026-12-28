# MicroPython API：Agent 通用说明

本说明随固件注入 Agent，描述当前可用的通用接口。具体引脚、连接器、复用、电气限制和已验证范围以 BOARD 说明及 resources 实时结果为准，不要猜测或自行换用其他引脚。不要依赖 `__doc__` 探测接口；`dir()` 只能确认名称存在，不能确认参数签名，以本说明为准。

## 执行与权限

- 工程文件从干净解释器运行；正常 REPL 命令之间保留变量。异常、停止或重置会重建解释器并回收用户外设、面板和程序 AI 任务。
- 文件系统根目录是当前工程。反斜杠、绝对越界和任意 `..` 路径段均被拒绝。不得读取系统凭据、其他工程或内部会话。
- 禁止导入 `machine`、`network`、`esp32`、`uctypes`，禁止原生机器码和直接寄存器访问。
- 硬件受引脚、读写授权和占用者共同限制。普通模式首次授权；谨慎模式输出消耗确认；自主模式仍不能使用系统保留、冲突或已撤销资源。
- 未授权通常抛出 `OSError(EACCES)`；已关闭或重复占用通常抛出 `RuntimeError`；无效参数抛出 `ValueError`；超时可能抛出 `OSError(ETIMEDOUT)` 或包含驱动错误的 `RuntimeError`。
- 每个外设对象都应尽早 `close()`（别名 `deinit()`）。撤销会立即使旧对象失效。停止后普通 GPIO 为浮空输入，外部执行器仍需独立保护。
- 可用标准模块包括 `json`、`os`、`time`、`gc`、`random`、`_thread`。`_thread` 用户线程总数最多 4（含主线程），新线程最小栈 16 KiB。GC 堆为 4 MiB PSRAM。

## controller：查询

- `controller.resources()` -> `str`：公开板级资源清单 JSON。
- `controller.permissions()` -> `str`：实时授权等级、各引脚读写授权、确认次数和占用者。
- `controller.memory()` -> `dict`：`{'internal': 片内空闲字节, 'psram': PSRAM 空闲字节}`。

## controller.Pin：数字 GPIO

构造：`controller.Pin(pin[, mode[, pull]])`，参数按位置传递。

- `mode`：`controller.IN`（默认）、`OUT`、`OPEN_DRAIN`。
- `pull`：`PULL_NONE`（默认）、`PULL_UP`、`PULL_DOWN`。
- `value()` -> 0/1；`value(v)` 设置输出。
- `on()`、`off()`：输出高/低电平。
- `close()` / `deinit()`：释放引脚。

```python
import controller
pin = 20  # 仅为示例；实际使用前先查 BOARD 和授权
p = controller.Pin(pin, controller.OUT)
p.on()
p.off()
p.close()
```

## controller.PWM：脉冲宽度调制

构造：`controller.PWM(pin[, frequency[, duty]])`，仅使用位置参数。默认频率 1000 Hz、占空比 0。频率允许 10–50000 Hz，实际精度由 LEDC 决定。

- `duty()` -> 当前 10 位占空比；`duty(v)` 设置 0..1023。
- `duty_u16()` -> 当前 16 位占空比；`duty_u16(v)` 设置 0..65535。
- `freq()` -> 实际频率；`freq(hz)` 修改频率。
- `close()` / `deinit()`：停止输出并释放通道、引脚；定时器暂停供后续复用。
- 占空比在下一 PWM 周期生效；立即读回可能是旧值，需要验证时至少等待一个周期。

```python
pwm = controller.PWM(pin, 1000, 0)
import time
pwm.duty(512)
time.sleep_ms(5)
print(pwm.duty(), pwm.duty_u16(), pwm.freq())
pwm.duty_u16(0)
pwm.close()
```

## controller.ADC：原始模拟采样

构造：`controller.ADC(pin)`。通道和衰减由板级定义。

- `read([samples])` -> 原始整数；`samples` 默认 1，允许 1..64，返回平均值。
- `close()` / `deinit()`：释放通道引用和引脚。
- 返回值不是经过校准的电压。分压、耐压和校准必须依据实际电路，不得直接接入高电压。

```python
adc = controller.ADC(pin)
raw_average = adc.read(16)
adc.close()
```

## controller.I2C：受限用户 I²C 主机

构造：`controller.I2C(id=0, *, sda=板级值, scl=板级值, freq=100000, timeout=50)`。只能使用 BOARD 指定的用户控制器和引脚，不能访问系统 I²C。频率 10 kHz–1 MHz，超时 1–1000 ms，单次最多 1024 字节，7 位设备地址。

- `scan()` -> 地址整数列表；扫描覆盖 0x08..0x77，无设备返回 `[]`。
- `readfrom(addr, nbytes)` -> `bytes`。
- `writeto(addr, data[, stop])` -> 发送字节数；`stop=False` 当前明确拒绝。
- `readfrom_mem(addr, memaddr, nbytes[, addrsize])` -> `bytes`。
- `writeto_mem(addr, memaddr, data[, addrsize])` -> 数据字节数。
- 寄存器地址 `memaddr` 为 0..255；`addrsize` 只能为 8。
- `close()` / `deinit()`：删除用户总线并释放引脚。

```python
bus = controller.I2C(freq=100000, timeout=50)
print(bus.scan())
# 以下地址仅为示例，必须换成实际器件地址并按其手册操作
# bus.writeto(0x40, b"\x01")
# value = bus.readfrom(0x40, 2)
bus.close()
```

无应答、空总线或超时是实际结果，应捕获并检查，不能把扫描成功当作器件功能已验证。

## controller.SPI：受限用户 SPI 主机

构造：`controller.SPI(id=1, *, baudrate=1000000, mode=0)`。只能使用 BOARD 指定的 SPI2 引脚。频率 1 kHz–10 MHz，模式 0–3，8 位传输，单次最多 1024 字节。

- `write(data)` -> 发送字节数。
- `read(n)` -> n 字节 `bytes`。
- `transfer(data)` -> 全双工接收的等长 `bytes`。
- `close()` / `deinit()`：移除设备、释放总线和引脚。
- 不自动管理 CS。CS 必须使用另一个已授权 GPIO，并按器件有效电平操作；不能复用已占用的 SCK/MOSI/MISO。

```python
spi = controller.SPI(baudrate=1000000, mode=0)
# 按实际器件协议操作 CS 后再传输
received = spi.transfer(b"\x00")
spi.close()
```

## controller.UART：板级串口

构造：`controller.UART([id], baudrate=115200, *, bits=8, parity=None, stop=1)`。`id` 可省略，表示 BOARD 指定的 UART 端口；若提供，只能使用该端口。TX/RX 和 `uart_mode_t` 工作模式都由板级支持包配置，通用接口不假定存在 RS485 收发器。电气接口可能是普通 UART、RS485 半双工或其他板级实现，以 BOARD 为准。

波特率 1200–1000000；当前支持 8 数据位、1/2 停止位。`parity=None` 无校验，0 偶校验，1 奇校验。

- `any()` -> 接收缓冲中的字节数。
- `read([nbytes[, timeout_ms]])` -> `bytes`；默认最多 1024 字节、立即返回。`nbytes` 0..1024，`timeout_ms` 0..1000，超时返回已读数据，无数据为 `b''`。
- `write(data)` -> 实际发送字节数，单次最多 1024 字节。
- `close()` / `deinit()`：删除 UART 驱动并释放引脚。

```python
serial = controller.UART(1, baudrate=115200)  # 端口以 BOARD 为准
# 仅在用户授权且外部总线允许时发送
# serial.write(b"PING\r\n")
data = serial.read(64, 100)
serial.close()
```

初始化和空读写成功不代表外部串行通信成功；真实收发需要外部设备或回环证据。

## panel：轻量应用面板

控件常量：`LABEL`、`BUTTON`、`SWITCH`、`SLIDER`、`INPUT`、`DROPDOWN`、`PROGRESS`、`LOG`。

- `panel.add(TYPE[, text])` -> Widget；只使用位置参数，不使用关键字。
- 所有 Widget 支持 `id()`。
- 标签、按钮、输入框、日志框支持 `set_text(value)`、`get_text()`；按钮文本也可读写。
- 开关、滑块、选择框、进度条支持 `set_value(value)`、`get_value()`。
- `panel.poll()` -> `(widget_id, value)` 或 `None`。按钮事件 value 为 1；输入文本通过该 Widget 的 `get_text()` 获取。
- `panel.clear()` 清空应用控件和过期事件。
- 最多 24 个控件、16 个排队事件；队列满时丢弃最旧事件。系统返回和停止入口始终保留。

```python
import panel, time
label = panel.add(panel.LABEL, "ready")
button = panel.add(panel.BUTTON, "count")
bar = panel.add(panel.PROGRESS)
count = 0
while True:
    event = panel.poll()
    if event and event[0] == button.id():
        count += 1
        label.set_text(str(count))
        bar.set_value(count % 101)
    time.sleep_ms(30)
```

## ai：程序调用模型

默认禁止。需要用户在系统配置中启用 `allow_program_ai` 并设置每次解释器运行的调用上限。程序不能读取 API Key，不继承开发 Agent 的会话、文件工具或硬件授权。

- `ai.ask(prompt)` -> `str`：单次独立请求。
- `ai.Session([system_prompt])`：创建独立多轮会话。
- `session.ask(prompt)` -> `str`：保留本会话上下文。
- `session.close()`：释放会话，之后 `ask` 抛出 `ValueError`。
- `ai.cancel_all()` / `session.cancel()`：取消当前解释器的等待调用，可在另一线程调用；`session.cancel()` 同样是全局取消，不只取消一个 Session。
- `ai.calls()` -> 当前设备启动以来已开始的程序 AI 请求数，用于检查限额。
- 最多 2 个未完成请求。禁用、未配置、超限、取消、断网和服务错误以异常返回，不做失控重试。

```python
import ai
answer = ai.ask("Reply briefly")
session = ai.Session("You are a concise assistant")
first = session.ask("First question")
second = session.ask("Follow-up question")
session.close()
```

## traceback：真实异常栈

`traceback.print_exception(exc[, file])` 输出异常保存的真实文件名、行号、调用栈、类型和值。`file` 可选，必须是可写文本流；模块不提供底层帧对象或寄存器访问。

```python
import traceback
try:
    int("bad")
except Exception as exc:
    traceback.print_exception(exc)
```

## 验证要求

先查询资源和授权，再创建对象；捕获真实异常并读取实际输出。创建对象、调用返回或捕获异常都不等于硬件效果已验证。需要外接设备、总线回环、采样精度或执行器反馈时，明确区分“驱动调用成功”和“外部效果已确认”。
