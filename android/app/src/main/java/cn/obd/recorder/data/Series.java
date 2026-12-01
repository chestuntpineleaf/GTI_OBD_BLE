package cn.obd.recorder.data;

/** Fixed-size ring buffer of (elapsedRealtime ms, value). Main thread only. */
public final class Series {
    private final long[] times;
    private final float[] values;
    private int head, size;

    public Series(int capacity) { times = new long[capacity]; values = new float[capacity]; }

    public void add(long time, float value) {
        if (size > 0 && time < lastTime()) time = lastTime(); // keep the time axis monotonic
        times[head] = time; values[head] = value;
        head = (head + 1) % times.length;
        if (size < times.length) size++;
    }

    public int size() { return size; }
    private int slot(int i) { return (head - size + i + times.length) % times.length; }
    /** i = 0 is the oldest point. */
    public long timeAt(int i) { return times[slot(i)]; }
    public float valueAt(int i) { return values[slot(i)]; }
    public long lastTime() { return size == 0 ? 0 : times[slot(size - 1)]; }
    public float lastValue() { return size == 0 ? Float.NaN : values[slot(size - 1)]; }
    public void clear() { head = size = 0; }

    /** Min and max of points newer than since; returns false when there is none. */
    public boolean range(long since, float[] out) {
        float lo = Float.POSITIVE_INFINITY, hi = Float.NEGATIVE_INFINITY;
        for (int i = 0; i < size; i++) {
            if (timeAt(i) < since) continue;
            float v = valueAt(i);
            if (v < lo) lo = v;
            if (v > hi) hi = v;
        }
        if (lo > hi) return false;
        out[0] = lo; out[1] = hi;
        return true;
    }
}
