# 水草缸与斗鱼轮播固件

适配 ESP32-S3（16 MB Flash、8 MB Octal PSRAM）和 1.54 英寸 240×240 SPI ST7789。开机后在水草缸和斗鱼特写之间每 30 秒自动切换。水草缸保留淡水鱼群、底砂水光与气泡。斗鱼特写用纯黑背景，只显示一条会游动和摆鳍的斗鱼。

两张布景取自 [Aquarium Espresso 的背景素材](https://github.com/mochimochi-man/Aquarium_Espresso/tree/main/assets_640x480)，按 240×240 满幅生成 RGB565，并在量化时加入有序抖动以减轻色带。默认模式使用 IMG_5118，暗景模式使用 IMG_5230。渲染工程基于 [baggioyfan/cyber-aquarium-c3](https://github.com/baggioyfan/cyber-aquarium-c3)，见 [Aquarium Espresso 许可证](upstream/Aquarium-Espresso-LICENSE) 与 [棱镜改造许可证](upstream/LICENSE)。

背景已随固件源码提供。重新生成时，安装 Node.js 和 FFmpeg，在仓库根目录执行 `node tools/pack_aquascapes.cjs 上游目录/assets_640x480/bg_images.cpp`。如 FFmpeg 未在 PATH 中，可通过环境变量 `FFMPEG` 指定可执行文件路径。

## 构建固件

在已激活 ESP-IDF 5.5 环境的终端运行以下命令。项目默认目标为 ESP32-S3，首次构建会下载 LovyanGFX 1.2.29。固件需要的 RGB565 背景和斗鱼索引帧均在 `main/assets`。

```sh
git clone https://github.com/CoderDJT/cyber-fish-tank.git
cd cyber-fish-tank
idf.py build
```

可用 `idf.py -p PORT flash` 烧录，将 `PORT` 换成实际串口。若接线不同，或透过棱镜看到的方向需要调整，运行 `idf.py menuconfig`，打开 **Prism aquarium display**，修改 GPIO、方向或屏幕行偏移后重新编译。固件的自定义分区表给应用保留了 4 MiB，并沿用原来的 NVS 地址。

## Wi-Fi 联网版

联网版保留水草缸、斗鱼和沉木缸，加入时钟和天气画面。默认按水草缸 30 秒、斗鱼 30 秒、时钟 15 秒、天气 15 秒轮播。Wi-Fi 联网后自动校时，天气位置默认是北京（UTC+8）。中文天气画面显示当前气温、湿度、天气状况，以及未来三天的日期、天气和最低、最高温度。天气每 10 分钟从 [Open-Meteo](https://open-meteo.com/en/docs) 更新一次，个人非商业使用无需 API 密钥。

使用单独的配置和构建目录编译联网版。它默认使用适合这块棱镜的方向设置（LovyanGFX 方向值 `5`），应用分区为 8 MiB。

```powershell
$wifiConfig = Join-Path $PWD 'build-wifi/sdkconfig'
idf.py -B build-wifi -D "SDKCONFIG=$wifiConfig" -D 'SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.wifi.defaults' build
idf.py -B build-wifi -p COM18 flash
```

将 `COM18` 换成板子的实际串口。首次换装联网版需要烧录完整固件，以更新分区表，原 NVS 地址保持一致。

上面的 `idf.py flash` 按分区写入，会保留 NVS 数据。使用 `aquarium-wifi-s3-merged.bin` 整包时，烧录地址为 `0x0`，写入范围包含 NVS。

1. 在微信开发者工具中导入 [`miniprogram`](miniprogram)，使用有权限的微信小程序 AppID，在手机微信中真机预览。
2. 首次使用时，打开手机蓝牙，在小程序中点「搜索鱼缸」，选择 `CyberTank WiFi`，然后在手机的配对窗口中输入屏幕上的六位配对码。配对成功后，手机和鱼缸会保存配对信息。之后用同一部手机打开同一个小程序，会直接连接上次配对的鱼缸。鱼缸重启也会保留配对信息。如果清除了手机或鱼缸的配对记录，需要重新配对。
3. 蓝牙配对后，鱼缸会自动搜索附近的 2.4 GHz Wi-Fi。在小程序里选择网络并输入密码。隐藏网络可手动填写。鱼缸最多保留最近成功使用的 4 个网络，开机或掉线后优先连回最近用过的网络，再按最近使用顺序尝试其他已保存网络。小程序会标出当前和已保存的网络，可直接连接已保存的网络，也可以更新密码。
4. 选择固定画面或自动轮播。勾选要显示的画面，用箭头调整顺序，为各画面设置 5–900 秒的停留时间，然后保存。天气支持江苏 13 个、安徽 16 个地级市，也可以填写自定义经纬度与 UTC 时差。配网和显示设置保存在设备上，关掉小程序后仍可运行。

### 定时开关机

联网版默认关闭定时。连接鱼缸后，在新版小程序「定时开关机」中打开开关，选择每天的开机和关机时间，再点「保存定时」。预填时间为 08:00 开机、23:00 关机。关机时间早于开机时间表示次日关机，例如 22:00 至次日 06:00。两个时间不能相同。关闭开关并保存，屏幕会恢复常亮。

鱼缸按「天气位置与时区」中已保存的时区执行定时，保存后立即按当前时刻判断是否亮屏。设置保存在设备上，关闭小程序也可执行。设备重新上电后先保持亮屏，首次联网校时成功后开始执行。之后短时断网仍可计时。

关机时清黑屏幕并暂停绘制，主板保持供电，蓝牙和 Wi-Fi 继续工作。需要配对时会临时显示配对码。背光引脚未配置时，屏幕可能仍有微光。如果模块的高电平使能背光控制端已接到独立 GPIO，可将 `AQUARIUM_TFT_BL` 配置为对应引脚并重新编译，休眠时同步关闭背光。

串口命令 `SCHEDULE` 可查看设置和校时状态，`SCHEDULE ON 08:00 23:00` 可设置每天的开关机时间，`SCHEDULE OFF` 可停用并保留原时间。

### 表盘与黑边

天气页顶部显示天气图标、城市和时间。当前气温使用大号数字，未来三天的低温和高温分别用蓝色和金色标注。天气数据超过 30 分钟未更新时，右上角会显示「缓存天气」。

联网校时后，点小程序「显示画面」中的「时钟」可立即查看效果。在「时钟表盘」中选一种样式，或使用默认的「自动切换」。自动模式每显示 5 秒时钟就换一次表盘。轮播中每次进入时钟会接着上次的进度显示，设为 20 秒可以一次看完四款。表盘与黑边设置自动保存，独立于轮播顺序和时长。

| 表盘 | 显示内容 |
| --- | --- |
| 星轨霓虹 | 24 小时数字、日期、中文星期、秒数和环形进度 |
| 落日飞驰 | 24 小时数字、日期、中文星期和移动透视网格 |
| 深海指针 | 时针、分针、扫动秒针和日期星期 |
| 透明时钟 | 纯黑背景、冰蓝色时分和每秒明暗变化的冒号，配合分光棱镜呈现悬浮效果 |

每边默认留黑 2 像素，显示区域为 236×236。联网版可用滑块在 0–10 像素之间调节，0 为全屏，10 为原来的 220×220。若从棱镜外侧能直接看到屏幕亮边，可逐步加宽黑边。斗鱼画面保留纯黑背景。

联网版支持串口指令 `VIEW CLOCK` 和 `VIEW WEATHER`。用 `VIEW GLASS` 可临时预览透明时钟，重启后恢复已保存的显示设置。要固定显示，在新版小程序中选择「透明时钟」和「时钟」。

搜索蓝牙时可在手机微信中打开真机预览。搜索列表为空时，检查手机蓝牙和微信的蓝牙权限。部分安卓机型还需要允许附近设备或位置权限。

## 本地回归测试

在仓库根目录运行 `node --test tests/control.test.cjs`，用模拟设备检查蓝牙重连、已保存网络和表盘设置。用支持 C++17 的编译器编译并运行 `tests/firmware_test.cpp`，可检查轮播计时和 Wi-Fi 配置管理。测试使用断言，编译时请保留断言。

## 斗鱼素材

斗鱼特写来自 InfinityLooper 的 [黑底红斗鱼视频](https://infinitylooper.com/free/animated-backgrounds/betta-fish-against-a-dark-background)，遵循 [InfinityLooper 素材条款](https://infinitylooper.com/terms)。素材使用网站公开提供的 640×360 无声预览。选取 4.4–12.4 秒，保留原片的抬头、摆鳍和中段游动。首尾取景让斗鱼从右侧游出后再从左侧游入，循环接点落在鱼离开画面时。固件从 Flash 读取 240 帧，以 30 帧/秒播放 8 秒循环。

重新制作视频帧需要 Python、OpenCV、NumPy 和 Pillow。将素材视频放在 `build` 目录，以下命令以 `betta-infinitylooper-public-preview.mp4` 为输入。

```text
python tools/prepare_betta_video.py build/betta-infinitylooper-public-preview.mp4 build/betta-edge-frames.rgb --start 4.4 --end 12.4 --pass-through
python tools/pack_betta_frames.py build/betta-edge-frames.rgb main/assets/betta_loop.bfr --preview build/betta-edge-preview.webp
```

早期预渲染使用的纹理 `main/assets/betta_portrait.rgba` 取自 ivabalk 的 [Male Betta](https://commons.wikimedia.org/wiki/File:Male_Betta_-34245661920.jpg)，按 [CC0 1.0](https://creativecommons.org/publicdomain/zero/1.0/) 授权。`main/assets/betta_veiltail.rgba` 取自 Luca Mandolesi 发布到公有领域的 [蓝红帘尾斗鱼照片](https://commons.wikimedia.org/wiki/File:Betta_splendens_colore.JPG)。

## 默认接线

| TFT 引脚 | 默认接线 |
| --- | --- |
| SCL / SCK / CLK | GPIO12 |
| SDA / MOSI / DIN | GPIO11 |
| DC / A0 | GPIO9 |
| CS | GPIO10 |
| RST / RES | GPIO8 |
| VCC、GND | 对于支持 3.3 V 供电的模块，分别接 3V3、GND |
| BL / BLK | 按模块说明使能。固件默认不驱动背光引脚 |

### 三针振动传感器

适用于支持 3.3 V 供电、带数字输出的 [SW-420 类振动模块](https://docs.sunfounder.com/projects/umsk/en/latest/01_components_basic/24-component_vibration.html)。断电后按实物引脚标记接线，原屏幕接线保持不变。

| 传感器引脚 | ESP32-S3 |
| --- | --- |
| VCC | 3V3 |
| GND | GND |
| DO / D0 | GPIO4 |

模块固定在底座上，上电时保持静止。固件根据启动时的 DO 电平选择触发边沿，连续脉冲间隔不足 1.5 秒时视为一次振动，快速连敲也会合并。计数在重启后清零。

在小程序里选一个具体画面即可进入手动模式。轻敲底座，鱼缸会按已保存的顺序切到下一项。如果当前画面不在列表里，第一次轻敲会从第一项开始。离线版依次切换水草缸、斗鱼和沉木缸。自动轮播、定时熄屏和蓝牙配对期间，敲击只计数。

串口波特率为 115200，输入 `VIB` 查看状态。轻敲底座，观察开关指示灯和输出中的 `count`。若静止时计数持续增加，或轻敲没有反应，小幅调整模块电位器，再保持静止重启。若需换引脚，可在 `menuconfig` 的 `Prism aquarium display` 下修改 `AQUARIUM_VIBRATION_GPIO`，设为 `-1` 可禁用。

## 串口控制

串口波特率为 115200。输入 `VIEW BETTA` 或 `VIEW PLANTED` 可固定斗鱼或水草缸，`VIEW AUTO` 恢复轮播。`VIEW PRISM` 保留旧版的暗底沉木混养缸，手动选择时才显示。切换无需重启。
