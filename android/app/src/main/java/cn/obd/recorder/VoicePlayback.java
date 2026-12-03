package cn.obd.recorder;

final class VoicePlayback {
    final int id;
    private final byte[] samples;
    private final int max;
    private final boolean stream;
    private int sent = -1;
    private boolean ended;

    VoicePlayback(int id, byte[] samples, int mtu) {
        this(id, samples, mtu, false);
    }

    VoicePlayback(int id, byte[] samples, int mtu, boolean stream) {
        if (id < 0 || id > 255 || samples.length < 1 || samples.length > VoicePacket.MAX_REPLY || mtu < 67)
            throw new IllegalArgumentException("Invalid audio transfer");
        this.id = id;
        this.samples = samples;
        this.stream = stream;
        max = Math.min(mtu - 3, 244) - 5;
    }

    byte[] next() {
        if (ended) return null;
        if (sent < 0) {
            sent = 0;
            byte[] start = {(byte) (stream ? 8 : 4), (byte) id, 0, 0, 0};
            put24(start, samples.length);
            return start;
        }
        if (sent == samples.length) {
            ended = true;
            return new byte[]{6, (byte) id};
        }
        int n = Math.min(max, samples.length - sent);
        byte[] packet = new byte[n + 5];
        packet[0] = 5;
        packet[1] = (byte) id;
        put24(packet, sent);
        System.arraycopy(samples, sent, packet, 5, n);
        sent += n;
        return packet;
    }

    private static void put24(byte[] packet, int value) {
        packet[2] = (byte) value;
        packet[3] = (byte) (value >> 8);
        packet[4] = (byte) (value >> 16);
    }
}
