package cn.obd.recorder.ui;

import android.view.LayoutInflater;
import android.view.View;
import cn.obd.recorder.MainActivity;
import cn.obd.recorder.data.TelemetryStore;

/** One tab. Views are inflated once and kept while the activity lives, so scroll position survives tab changes. */
public abstract class Screen {
    protected final MainActivity host;
    public final View view;

    protected Screen(MainActivity host, int layout) {
        this.host = host;
        this.view = LayoutInflater.from(host).inflate(layout, null, false);
    }

    @SuppressWarnings("unchecked")
    protected <T extends View> T find(int id) { return (T) view.findViewById(id); }

    public abstract int title();
    public void onShow() {}
    public void onHide() {}
    /** Called on store changes (at most 10 per second) and once per second for ages. */
    public abstract void render(TelemetryStore s, long now);
}
