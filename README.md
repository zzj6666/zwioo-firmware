# ZWIOO

ZWIOO 是给 240×240 小电视（ESP8266EX + ST7789）做的自定义固件，带网页控制台、OTA 升级和额度显示。

## 功能

- 显示插件：
  - **Magpie Quota**：magpie 额度（支持 HTTP / HTTPS），与 CLI Proxy 相同的卡片/圆环界面
  - **CLI Proxy**：设备直连 CLIProxyAPI（HTTPS），支持 Codex、Claude、Gemini CLI、Antigravity、Kimi / Kimi AI、OpenCode Go、Grok / xAI、Copilot 等服务的额度显示；最多 6 个账号，超过 3 个自动分页轮播
- 网页控制台（`http://<设备IP>/`）：
  - 显示插件切换
  - 亮度拖动预览、夜间模式（起止时间 + 夜间亮度）
  - WiFi、magpie、管理密码、CLIProxyAPI 地址与 Management Key 配置
  - 固件 OTA 升级、重启、恢复默认
- 配置保存在 LittleFS `/config.json`，重启和 OTA 不会丢失
- WiFi 连接失败 20 秒后自动开启配置热点 `ZWIOO-Setup`（`192.168.4.1`，无密码）
- 可选 HTTP Basic Auth（用户名 `admin`）

## 硬件

| 功能 | GPIO |
| --- | --- |
| SCLK | 14 |
| MOSI | 13 |
| CS | 15 |
| DC | 0 |
| RST | 2 |
| 背光 | 5 |

- 屏幕：ST7789 240×240（SPI）
- 背光低电平点亮，配置见 `include/fubotv_setup.h`
- 建议刷机前先完整备份原厂固件

## 目录结构

```
src/main.cpp                  固件主程序（显示、插件、配网、网页后台、OTA）
include/web_page.h            ZWIOO 控制台网页（PROGMEM）
include/fubotv_setup.h        TFT_eSPI / ST7789 引脚配置
include/secrets.example.h     本地密钥模板
platformio.ini                PlatformIO 工程配置
bridge/                       旧版 NAS 桥接方案（当前固件已无需使用）
```

## 编译与烧录

1. 复制密钥模板并填入自己的配置：

   ```bash
   cp include/secrets.example.h include/secrets.h
   # 编辑 include/secrets.h
   ```

   `include/secrets.h` 已被 `.gitignore` 忽略，不要提交。

2. 编译：

   ```bash
   pio run
   ```

   产物在 `.pio/build/esp12e/firmware.bin`。

3. USB 烧录：

   ```bash
   esptool.py --port /dev/ttyUSB0 --baud 460800 write-flash 0x0 .pio/build/esp12e/firmware.bin
   ```

4. OTA 升级：

   ```bash
   curl -F "firmware=@.pio/build/esp12e/firmware.bin" http://<设备IP>/update
   ```

   也可以直接在网页控制台的「系统」页面上传 `firmware.bin`。

## 网页控制台

设备联网后访问 `http://<设备IP>/`，顶部有五个标签页：

- **概览**：设备状态、WiFi、IP、内存、运行时间、当前插件、magpie / CLI Proxy 额度摘要
- **显示**：插件切换、亮度、夜间模式
- **额度**：magpie 与 CLI Proxy 的额度详情及配置
- **网络**：WiFi 和管理密码
- **系统**：设备信息、OTA、重启 / 恢复默认

## CLI Proxy 额度（设备直连）

固件直接通过 HTTPS 请求 CLIProxyAPI 的 v8 management API，不再需要 NAS 桥接服务：

```
设备 → https://<CLIProxyAPI 地址>/v8/management/credentials
     → https://<CLIProxyAPI 地址>/v8/management/requests/api-call
```

读取流程：

1. `GET /v8/management/credentials` 列出所有凭证（最多取 6 个）
2. 对每个账号 `POST /v8/management/requests/api-call`，按服务调用各自的额度接口：
   - **Codex**：`chatgpt.com/backend-api/wham/usage`（5H / 7D）
   - **Claude**：`api.anthropic.com/api/oauth/usage`（5H / 7D / Opus / Sonnet）
   - **Gemini CLI**：`cloudcode-pa.googleapis.com/v1internal:retrieveUserQuota`
   - **Antigravity**：`cloudcode-pa.googleapis.com/v1internal:fetchAvailableModels`
   - **Kimi / Kimi AI**：`api.kimi.com/coding/v1/usages` / `api.kimi.ai/coding/v1/usages`
   - **OpenCode Go**：`opencode.ai/zen/go/v1/usage`（Rolling / Weekly / Monthly）
   - **Grok / xAI**：`cli-chat-proxy.grok.com/v1/billing?format=credits`
   - **Copilot**：`api.github.com/copilot_internal/user`
3. 其他带标准 QuotaProvider 插件的服务，会自动尝试 `POST /v0/management/quota/fetch` 获取统一格式额度
4. 解析剩余额度并显示在设备屏幕上（每个账号最多显示两个窗口）

配置方式：打开 ZWIOO 控制台的「额度」页面，在 **CLI PROXY（CODEX）** 卡片中填写：

- **CLIProxyAPI 地址**：例如 `https://your-cliproxy.example.com`
- **Management Key**：CLIProxyAPI 的 Management Key
- **刷新间隔（秒）**：默认 300 秒

Management Key 直接保存在设备 LittleFS 的 `/config.json` 中，只通过 HTTPS 发往配置的 CLIProxyAPI 地址。遇到 401/403 会退避 30 分钟，避免反复触发 IP 封禁。

`bridge/` 目录是旧版 NAS 桥接服务，当前固件已经不需要它；如之前部署过 `cliproxy-quota` systemd 服务，可以执行：

```bash
systemctl disable --now cliproxy-quota
```

## 注意

- 不要提交 `include/secrets.h`、`cliproxy-quota/`、`bridge/config.json` 或任何真实密钥。
- 设备直连 CLIProxyAPI 遇到 401/403 会退避 30 分钟，避免反复触发 IP 封禁。
- 修改 WiFi 后设备会断开重连；连不上会自动开启 `ZWIOO-Setup` 热点。
