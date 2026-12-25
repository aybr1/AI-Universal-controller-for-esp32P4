# SD 卡资源包部署（早期预览版）

适用板型：JC4880P443C_I_W V3。当前版本为早期预览资源包，不代表全部验收已完成。

1. 将 `resources` 和 `workspaces` 两个目录复制到 FAT32 SD 卡根目录。格式化会清除整张卡，只能在设备维护页连续两次点击“格式化”确认后执行。
2. 无卡或资源损坏时，固件内最小中文界面仍保留停止和维护入口，不会自动格式化。
3. 将 `resources/config/credentials.example.json` 复制为 `/system/config/credentials.json`，将 Wi-Fi 模板复制为 `/system/config/wifi.json`，再填写测试配置。模板中的 `paste-your-key-here` 不会被视为有效 Key。
4. 资源升级只替换 `/resources`，不得覆盖 `/workspaces`、`/system/sessions`、快照、采集数据或真实配置。
5. 发布包根目录附 `SHA256SUMS`，复制到 SD 卡后可在该目录运行 `sha256sum -c SHA256SUMS` 逐项核对。

## 目录边界

- `/workspaces/<工程>/project`：源码、说明、私有驱动和运行数据。
- `/system/sessions`：Agent 会话原文，不属于模型文件工具或工程导出范围。
- `/system/config`：Wi-Fi 和服务凭据，只允许系统配置服务读取。
- `/resources`：公开配置模板、许可和部署资料。

SD 上的配置是明文。物理持卡者可在其他设备读取；设备内 Agent 和 MicroPython 文件边界不提供对外物理加密。
