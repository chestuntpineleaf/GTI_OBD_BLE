# GTI Companion

高尔夫 6 GTI 的 ESP32 副仪表与 Android 配置工具。当前目标为 Waveshare ESP32-S3-Touch-AMOLED-1.75C + Vgate iCar Pro 2S。

## 项目状态

- ESP32 屏幕（0.3 开发中）：7 页轮播（主页 / 三段式温度 / 增压 / 30 秒曲线 / 本次峰值 / 扩展数据 / 连接），外圈颜色表示连接状态，连上后自检扫表，6500 转起全屏红边闪，峰值 5 秒后淡出；页面切换滑动动画；当前页的指标优先读取。主机预览：`firmware/tools/preview/build.sh`。
- ESP32 0.2.2：BLE / ELM 取数、支持位探测、24 项候选指标、三页 LVGL 仪表、GTI 开机动画、日志与自动恢复。
- 取数节奏（0.8）：ESP32 向车请求的总次数默认 4 次/秒（原 2 次/秒），可选 1 / 2 / 4 / 10 次/秒（10 次/秒为实验档）。转速、进气压力、节气门、车速的目标间隔缩短到 250 / 300 / 500 / 600 ms；当前页面上的指标再按 3 倍优先；任何指标在过期前都会被补读。合成 ECU 测试：4 次/秒时转速 0.64 → 0.85 Hz，10 次/秒时 0.66 → 2.18 Hz；均未上车验证。
- Android 0.8.0（在 0.7.0 基础上加仪表三模式：转速表 / 三段式温度 / 增压，左右滑动切换）：界面重做（与 ESP32 仪表同一套黑红设计）。单 Activity + 底部四栏：仪表（270° 转速表、增压/油温/水温/进气温/电压卡片、近 60 秒曲线，支持横屏）、数据（24 项按组浏览、状态与迷你曲线、点开看 2 分钟曲线和本次最低/平均/最高）、记录（本次采集、手机·ESP32·2S·ECU 链路、历史导出、诊断事件）、设置（采集方案、同步状态、演示模式）。数据层统一到 `TelemetryStore`（主线程单写、≤10 Hz 合并刷新、每指标环形历史、唯一的过期规则）；离线保存的方案在下次连接读到板端方案后自动同步一次；演示模式只用模拟数据并处处标注，不写入记录。
- 表情助手已停用，不包含在当前固件中。
- 编译及离线逻辑验证已完成；新 2S 和 ESP32 的实机联调尚未完成。机油温度、增压不能保证本车标准 PID 支持；VAG 专用数据流尚未实现。

## 目录

- `firmware/`：ESP-IDF 5.5.5 / LVGL / NimBLE 工程，使用已锁定的 1.75C BSP。
- `android/`：Android 12+ 原生 Java 配置伴侣，SDK 36，构建脚本不依赖 Maven。

## 构建

固件：安装 ESP-IDF 5.5.5，运行 export.sh，进入 firmware 后执行 `idf.py build`。
主机测试：`cmake -S firmware/tests -B build-tests && cmake --build build-tests && ctest --test-dir build-tests`。
Android：`python3 android/build.py --java-home <JDK路径> --android-jar <android.jar路径> --build-tools <SDK构建工具路径> --keystore <你自己的签名文件> --out build-android`。
Android 纯逻辑测试：`python3 android/test.py --java-home <JDK路径>`。
私有开发签名未上传。使用新签名不能直接覆盖已安装的不同签名 APK，先保留原有日志。

## 联动

ESP32 通过 BLE 独立连接 2S；手机通过 BLE 连接 GTI-COMPANION。手机只传固定配置，不发送任意车辆命令。实时快照不等于全部 OBD 原始报文；板端历史原始日志目前通过 USB 导出。

BLE 预适配：18F0 服务、2AF0 通知、2AF1 写入；确切设备名称和特征需到货确认。
仅实现白名单只读取数，不包含清码、ECU 写入、认证绕过或车辆控制。

## 参考

参考 copfee/car-hud-143c、steveEcode/obd_brz_gauge、zhaizhaitao/open_obd_dsp、cerary/OBD-HUB-WATCH 的架构与呈现思路。没有将其他车型私有 PID 直接套用到 GTI。
依赖及字体声明保留在 firmware/licenses；仓库不包含车辆抓包、私人照片、手机备份、签名密钥或本地 Git 历史。
