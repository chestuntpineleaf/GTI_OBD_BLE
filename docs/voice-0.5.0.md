# 圆屏语音与水温提醒

固件 0.5.0，安卓 0.11.0。安卓端入口在「设置 → 语音助手 → 语音设置」。

## 圆屏助手

- 语音互动时显示全屏黑底双眼，依次切换聆听、思考、播报和待机。进入「上传状态图片」可分别替换四张图或恢复默认。方形图片会缩放为 200 × 200 像素，空白处填黑。
- 圆屏播报通过 BLE 边收边播。收到约 0.6 秒的音频便可开始播放，较短的片段收到结束包后开始。播放前仍需完成语音识别、回答和音频合成，实际耗时取决于网络、音色和蓝牙链路。
- 「圆屏音色」可选择安卓系统音色，或在配置 DeepSeek 接口后使用 [Stella / Tide](https://api-docs.deepseek.com/api/tts/)。安卓系统音色仍由圆屏喇叭播放。
- 询问实时车况时，手机只读取当前 OBD 会话里有效且未过期的指标。简单读数问题在转写完成后可以由手机直接回答。分析类问题会把当时可用的读数附给配置的模型。缺失的机油温度和增压表压会标为不可用。

## 水温提醒

- 默认水温达到 85 °C 且持续 20 秒后提示一次，语音为「水温达到设定值，请确认机油温度」。在提高发动机负荷前仍需确认机油温度。
- 默认水温达到 110 °C 且持续 5 秒后显示高温提示并播放「水温偏高，请降低负荷，留意原车警告」。水温比上限低至少 5 °C 且持续 20 秒后，恢复可再次提醒的状态。优先遵循[原车冷却系统警告](https://www.volkswagen.co.uk/en/owners-and-services/my-car/warning-light/engine-cooling-system.html)。
- 两类提醒都可在「水温提醒」里更换提示音、试听、恢复默认或修改阈值。可导入安卓能解码的常见音频，保留开头最多 8 秒。素材和阈值保存在圆屏，后续播报无需连接手机或网络，圆屏静音时仍有画面提醒。

默认眼睛的动作参考了 [FluxGarage RoboEyes](https://github.com/FluxGarage/RoboEyes)，画面由项目自己的 LVGL 元素绘制。

公开默认的开机声由 `firmware/core/boot_sound.hpp` 合成，两条普通话提示音由 [eSpeak NG](https://github.com/espeak-ng/espeak-ng) 合成。构建前可在 Git 忽略的 `firmware/main/local_media/` 放入同名文件，再运行 `idf.py reconfigure`。开机声 `startup.pcm` 使用单声道 16 kHz、16 位小端 PCM。两条提示音 `warm_alert.ulaw` 和 `high_alert.ulaw` 使用单声道 8 kHz μ-law。
