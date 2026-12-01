Android 0.7.0 source. Framework-only Java (no AndroidX / Gradle), built by build.py.

Layout:
  cn.obd.recorder            MainActivity (single activity, 4 tabs), CaptureService (BLE client of the ESP32), legacy protocol/log classes
  cn.obd.recorder.data       Metric/Metrics registry, MetricState + Series history, TelemetryStore (single source of truth), Plan (prefs), DemoFeed
  cn.obd.recorder.ui         Screens (Dashboard, Metrics, Records, Settings), MetricDetail dialog, Ui helpers
  cn.obd.recorder.ui.widget  GaugeView, SparklineView, TrendChartView, LinkChainView (Canvas-drawn)

Rules kept from 0.6: read-only; the phone sends only the 8-byte collection plan; stale values show a dash, never an old number;
demo data is labelled on every screen and never written to session logs.
See root README.md for build and integration boundaries.
