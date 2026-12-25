# JC4880P443C_I_W V3：Agent 板级说明

本说明只描述当前板型。运行时资源状态和授权优先于本文；遇到冲突时系统必须拒绝操作并报告原因。

## 已确认硬件

- ESP32-P4 rev3.2，32 MB PSRAM，16 MB Flash。
- ST7701S 480×800 MIPI-DSI 屏，GT911 电容触摸，ES8311 音频编解码器。
- SD 卡位于 SDMMC Slot 0，4 位总线；C6 位于 ESP-Hosted SDIO Slot 1。
- RS485 和扩展接口存在，但开放前必须核对收发使能、电气限制、引脚复用与当前占用。

## 访问规则

- 显示、触摸、麦克风、SD 底层设备、C6 总线、系统 I2C 和启动键属于系统资源。
- 用户程序通过系统面板、文件、硬件代理和 AI 接口使用能力，不直接接管驱动。
- 运行时开发策略当前只允许 GPIO2/3，用于隔离和输出自检；外部连接器位置、电气反馈及执行器应用尚未通过验收，不得自行换用其他引脚或宣称外设控制已验证。
- 程序停止后普通 GPIO 默认回到输入态。外部执行器需要独立硬件保护，不能把系统停止按钮当作唯一安全措施。

## 驱动入口

- 显示与触摸：`components/board_jc4880p443/board.c`
- 资源清单：`components/board_jc4880p443/resource_manifest.json`
- MicroPython 生命周期：`components/micropython/runtime.c`
- 凭据模板：`resources/sdcard/resources/config/credentials.example.json`

## 实测边界

已确认 ESP32-P4 rev3.2、32 MB PSRAM、16 MB Flash，完整原厂 Flash 已备份。GT911 产品 ID、ES8311 录音和 C6 扫描已有真机结果；显示颜色、中文、等宽字体、字距、基线和键盘布局均已现场确认。SD 拔卡失败与重插自动恢复已通过，扩展口电气反馈尚未验收。最新结果以 `开发规划与日志.md` 为准。
