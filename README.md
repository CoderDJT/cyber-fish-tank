# 水草缸与斗鱼轮播固件

适配 ESP32-S3（16 MB Flash、8 MB Octal PSRAM）和 1.54 英寸 240×240 SPI ST7789。开机后在水草缸和斗鱼特写之间每 30 秒自动切换。水草缸保留淡水鱼群、底砂水光与气泡。斗鱼特写用纯黑背景，只显示一条会游动和摆鳍的斗鱼。

两张布景取自 [Aquarium Espresso 的背景素材](https://github.com/mochimochi-man/Aquarium_Espresso/tree/main/assets_640x480)，已裁切为方形并转换为内置 RGB565。默认模式使用 IMG_5118，暗景模式使用 IMG_5230。渲染工程基于 [baggioyfan/cyber-aquarium-c3](https://github.com/baggioyfan/cyber-aquarium-c3)，见 [Aquarium Espresso 许可证](upstream/Aquarium-Espresso-LICENSE) 与 [棱镜改造许可证](upstream/LICENSE)。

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
2. 打开手机蓝牙，在小程序中点「搜索鱼缸」，选择 `CyberTank WiFi`。手机弹出蓝牙配对窗口时，输入鱼缸屏幕上的六位配对码。
3. 蓝牙配对后，鱼缸会自动搜索附近的 2.4 GHz Wi-Fi。在小程序里选择网络并输入密码。隐藏网络可手动填写。天气支持江苏 13 个、安徽 16 个地级市，也可以填写自定义经纬度与 UTC 时差。
4. 选择固定画面或自动轮播。勾选要显示的画面，用箭头调整顺序，为各画面设置 5–900 秒的停留时间，然后保存。配网和显示设置保存在设备上，关掉小程序后仍可运行。

联网版还支持串口指令 `VIEW CLOCK` 和 `VIEW WEATHER`。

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

## 串口控制

串口波特率为 115200。输入 `VIEW BETTA` 或 `VIEW PLANTED` 可固定斗鱼或水草缸，`VIEW AUTO` 恢复轮播。`VIEW PRISM` 保留旧版的暗底沉木混养缸，手动选择时才显示。切换无需重启。
