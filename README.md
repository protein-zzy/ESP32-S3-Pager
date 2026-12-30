# 信铃 · ESP32-S3 Pager

一套可以在局域网自托管的中文 BB 机。用手机或电脑打开网页安排事务，桌面、床头和随身的 ESP32-S3 都能收到提醒。短按只让当前设备静音，长按 1.5 秒完成事务，其他设备下一次同步后停止提醒。

[部署指南](DEPLOY.md) · [接线与烧录](firmware/README.md) · [架构设计](ARCHITECTURE.md) · [MIT](LICENSE)

```mermaid
flowchart LR
    web[网页管理后台] --> api[Node.js 24 消息服务]
    api <--> db[(SQLite)]
    api <-->|Wi-Fi| a[桌面机]
    api <-->|Wi-Fi| b[随身机]
```

## 在电脑上试用

在项目根目录使用 Node.js 24，无需安装 npm 依赖。

```sh
node test.mjs
node server.mjs
```

打开 [本机后台](http://127.0.0.1:8787)，用首次运行生成的 `data/admin.key` 登录。创建一条两分钟后的提醒，在「设备」中为每台终端分别签发密钥。想先体验双机操作，可以下载仓库后在浏览器打开 [demo.html](demo.html)，演示数据不会写入服务器。

## 用 Docker 部署

```sh
docker compose up -d --build
docker compose exec bb cat /data/admin.key
```

默认仅本机可访问。要接入真实设备，请在项目根目录创建 `.env`，写入 `LAN_IP=192.168.1.10`，将地址换成服务器自己的局域网 IPv4，再运行上面的启动命令。没有 Compose 的路由器也可使用 [router.sh](router.sh)，具体步骤见 [部署指南](DEPLOY.md)。

## 制作终端

| 项目 | 默认配置 |
| --- | --- |
| 开发板 | ESP32-S3，至少 4 MB Flash，USB 转 UART0 |
| 屏幕 | ST7789，320 × 240 横屏，8 针 SPI |
| 操作 | 上、下、确认三个按键，可接高电平驱动的有源蜂鸣器模块 |
| 固件 | ESP-IDF 6.1，内置中文点阵字库，时区 UTC+8 |
| 网络 | 2.4 GHz Wi-Fi，每 15 秒轮询一次，最多 32 条未过期记录 |

按[接线说明](firmware/README.md)核对屏幕丝印和背光电路。首次烧录使用 `firmware/pager-first.bin`，会覆盖原有固件和配置。然后运行 `python firmware/setup.py COM8`，将 COM8 替换为实际端口，按提示输入网络、服务地址与设备密钥。修改引脚请编辑 [board.h](firmware/main/board.h) 并重新编译。

## 行为及限制

- 终端用 `GET /v1/feed` 获取完整快照，用 `POST /v1/complete` 提交带版本号的完成操作。重复回执不会重复修改事务。
- 已校时的设备断网后可以继续按缓存提醒。离线确认会在重连后核对版本，已修改的事务需要重新确认。断电冷启动要重新校时。
- 预编译固件仅支持可信局域网 HTTP，密钥存放在设备 NVS 中。不要直接将 8787 端口暴露到公网。云端 HTTPS 配置供网页和兼容客户端使用。
- 服务器已通过自动化测试，固件已编译并检查镜像。屏幕方向、颜色、按键及蜂鸣器仍需在具体硬件上验证。

## 许可

项目原创代码使用 [MIT 许可证](LICENSE)。GNU Unifont 字库子集使用 [SIL OFL 1.1](firmware/OFL-1.1.txt)，详见 [字库授权](firmware/COPYING)。固件所含 [ESP-IDF](firmware/ESP-IDF-LICENSE) 与 [cJSON](firmware/cJSON-LICENSE) 等第三方组件保留各自许可。
