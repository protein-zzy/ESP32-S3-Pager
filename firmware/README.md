# 信铃 · ESP32-S3 固件 1.0

目标为 ESP32-S3、至少 4 MB Flash、ST7789 四线 SPI、320 × 240 横屏。预编译使用 DIO 80 MHz，不要求 PSRAM。默认使用带 USB 转 UART0 芯片的开发板。若仅有原生 USB 口，固件烧录后需另接 3.3 V USB 转串口到 UART0，或修改配置通道。尚未在实物上测试。

## 1　先看排针丝印，再接线

以下为本工程选用的 GPIO，**表中顺序并非排针的物理顺序**。断电接线，先确认具体开发板上这些脚可用。若屏上标记不同，请先核对原理图。参考乐鑫 [ESP32-S3 GPIO](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/peripherals/gpio.html) 与 [SPI LCD 驱动](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/peripherals/lcd/spi_lcd.html)。

| 屏幕丝印 | 开发板 | 说明 |
|---|---|---|
| GND | GND | 共地 |
| VCC | 3V3 | 仅限确认支持 3.3 V 供电的模组 |
| SCL / CLK / SCK | GPIO12 | SPI 时钟 |
| SDA / DIN / MOSI | GPIO11 | SPI 数据输出 |
| RES / RST | GPIO8 | 屏幕复位 |
| DC / A0 | GPIO9 | 数据与指令选择 |
| CS | GPIO10 | 片选 |
| BLK / BL / LED | 依模组而定 | 若是带限流或驱动的高有效 3.3 V 背光使能脚，可按手册接 3V3。裸 LED 需匹配限流和驱动。未核实前勿直接接电源或 GPIO |

固件不控制背光。若 8 针中没有 CS 或 BLK，不能只凭针数判断接法。接线变更在 main/board.h。颜色反相改 LCD_INVERT，红蓝颠倒改 LCD_BGR，横屏倒置同时翻转 LCD_MIRROR_X 和 LCD_MIRROR_Y，画面偏移调整 LCD_X/Y，花屏可将 LCD_MHZ 降到 10。改动后重新编译。

| 外设 | 引脚 | 接法 |
|---|---|---|
| 上、下、确认 | GPIO4、5、6 | 各接常开按键至 GND，内部上拉 |
| 有源蜂鸣器 | GPIO7 | 高电平驱动，接兼容 3.3 V 的驱动模块输入，负载单独供电并共地 |

只接屏也可查看首屏和自动同步第一条。没有按键就不能翻页及确认。请勿直接用 GPIO 为大电流器件供电。

## 2　烧录与配网

先在后台「设备」签发 **ESP32** 密钥，每台单独签发。固件不含真实 Wi-Fi 或密钥。使用 ESP-IDF 6.1 终端中的 Python，或本机 PowerShell，进入本目录。运行以下两行检查端口。下方示例使用安装了 esptool 5.x 和 pyserial 的 Python。

```powershell
$py = 'python'
& $py -m serial.tools.list_ports -v
```

首次烧录前确认芯片和串口。示例 COM8 必须替换成自己板子的端口。**首次镜像从 0x0 开始写，会覆盖引导、分区、NVS 及原有程序，先备份重要数据。** 不用于已启用安全启动或 Flash 加密的设备。关闭占用串口的监视器。

```powershell
& $py -m esptool --chip esp32s3 -p COM8 -b 460800 write-flash 0x0 pager-first.bin
& $py setup.py COM8
```

输入 2.4 GHz Wi-Fi 名称、密码、服务器根地址和设备密钥。密码、密钥输入时不回显。例如 http://192.168.1.10:8787 ，不填 /v1/feed。配置写入设备 NVS 后重启。已配过的设备需要同时按住上、下再复位，显示 USB 配置后松开。重新配网会清空缓存和未上传确认。若连接超时，确认系统实际识别了 USB 转串口，必要时按住 BOOT 点按复位再释放 BOOT 进入下载模式。

后续**仅在已使用本项目同一分区表时**可保留配置更新应用。两种烧录方式选其一。

```powershell
& $py -m esptool --chip esp32s3 -p COM8 -b 460800 write-flash 0x60000 pager-app.bin
```

## 3　验收和边界

1. 首次上电应看到 USB 配置。配置完成后等待「已同步」。时间默认北京时间，联网通过 SNTP 及服务器 HTTP Date 校时。冷启动未校时只显示缓存，不响铃。
2. 网页创建两分钟后的测试事务，截止时间再延后十分钟。两机应在约 15 秒轮询周期内收到。检查标题、正文、优先级、时间。下键继续翻页或进入下一条，上键返回。
3. 普通提醒响两声，紧急提醒最多三轮，轮间约 30 秒。短按确认仅本机静音，长按约 1.5 秒提交全局完成。完成后该条从设备消失，后台保留记录。未到期的事务也可提前完成。
4. 断开一台 Wi-Fi，离线长按应显示待确认同步。重连先取快照，只对同一 ID 和版本提交回执。若服务器已修改，本机丢弃旧操作，按新事务重新显示。重启后缓存和待确认记录从 NVS 恢复。
5. 本版针对随附的局域网服务，使用 HTTP、16 位十六进制事务 ID、48 位设备密钥。仅适合可信内网，密钥在设备中未加密。路由器重启后检查容器和防火墙，见 [部署指引](../DEPLOY.md)。缺字以问号替代。没有 OTA、触控或电池管理。

## 4　构建与字库

将固件目录放到短英文路径，如 C:\esp\pager。在 ESP-IDF 6.1 终端中运行 `idf.py build`。工程指定 esp32s3 和 espressif/cjson 1.7.19~2。可直接使用已打包的 main/glyphs.bin。重建首次烧录镜像时在工程根目录执行以下命令。

```powershell
python -m esptool --chip esp32s3 merge-bin -o pager-first.bin --flash-mode dio --flash-size 4MB --flash-freq 80m 0x0 build/bootloader/bootloader.bin 0x8000 build/partition_table/partition-table.bin 0x60000 build/pager.bin
```

字库为 GNU Unifont 16.0.04 的子集，版权归 GNU Unifont 作者及贡献者，按 SIL OFL 1.1 使用，见 COPYING 和 OFL-1.1.txt。font.py 将 [原始 hex.gz](https://ftp.gnu.org/gnu/unifont/unifont-16.0.04/unifont_all-16.0.04.hex.gz) 转为本工程定长字形表。需重新生成时把原文件保存为 unifont.hex.gz 并执行 python font.py。
