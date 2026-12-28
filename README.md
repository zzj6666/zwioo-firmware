# ZWIOO

ZWIOO 是给 240×240 小电视（ESP8266EX + ST7789）做的自定义固件，带网页控制台、OTA 升级和额度显示。

## 功能

- 显示插件：
  - **时钟 + 额度**：NTP 时钟 + magpie 额度
  - **CLI Proxy**：CLI Proxy API（Codex / ChatGPT 账号）的 5h / 周额度
- 网页控制台（`http://<设备IP>/`）：
  - 显示插件切换
  - 亮度拖动预览、夜间模式（起止时间 + 夜间亮度）
  - WiFi、magpie、管理密码、CLI Proxy 桥接地址配置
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
bridge/bridge.py              CLI Proxy 额度 NAS 桥接服务
bridge/cliproxy-quota.service systemd 服务配置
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

## CLI Proxy 额度桥接服务

ESP8266 直接做 HTTPS 握手很慢，容易触发看门狗，所以 CLI Proxy 额度由 NAS 上的桥接服务读取，设备只通过局域网 HTTP 获取：

```
浏览器 / 设备 → http://<NAS-IP>:8790 → CLIProxyAPI (HTTPS)
```

### 部署

```bash
mkdir -p /root/cliproxy-quota
cp bridge/bridge.py /root/cliproxy-quota/bridge.py
cp bridge/cliproxy-quota.service /etc/systemd/system/

systemctl daemon-reload
systemctl enable --now cliproxy-quota
```

然后打开 `http://<NAS-IP>:8790/`：

1. 填写 CLIProxyAPI 地址（例如 `https://your-cliproxy.example.com`）
2. 填写 Management Key
3. 点击「保存并测试」

Management Key 只保存在 NAS 的 `/root/cliproxy-quota/config.json`（权限 600），不会下发给设备。

最后在 ZWIOO 控制台的「额度」页面把 CLI Proxy 桥接服务地址设为 `http://<NAS-IP>:8790`。桥接服务会读取 CLIProxyAPI v8 management API，最多显示 3 个 Codex 账号的 5h / 周额度。

桥接服务接口：

| 路径 | 方法 | 说明 |
| --- | --- | --- |
| `/` | GET | 桥接服务管理页 |
| `/status` | GET | 当前状态与额度（含账号信息） |
| `/quota.json` | GET | 设备使用的精简额度数据 |
| `/config` | POST | 更新 API 地址 / Management Key |
| `/refresh` | POST | 立即刷新 |

## 注意

- 不要提交 `include/secrets.h`、`bridge/config.json` 或任何真实密钥。
- 桥接服务遇到 401/403 会退避 30 分钟，避免反复触发 CLIProxyAPI 的 IP 封禁。
- 修改 WiFi 后设备会断开重连；连不上会自动开启 `ZWIOO-Setup` 热点。
