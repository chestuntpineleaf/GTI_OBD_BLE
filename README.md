# GTI Companion

高尔夫 6 GTI 的 ESP32 副仪表与 Android 配置工具。当前目标为 Waveshare ESP32-S3-Touch-AMOLED-1.75C + Vgate iCar Pro 2S。

## 项目状态

- ESP32 0.2.2：BLE / ELM 取数、支持位探测、24 项候选指标、三页 LVGL 仪表、GTI 开机动画、日志与自动恢复。
- Android 0.6.2：连接 ESP32、指标配置、采样节奏、快照接收和导出。**当前 Android UI 已被用户否决，需重新设计；并非最终设计。**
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
