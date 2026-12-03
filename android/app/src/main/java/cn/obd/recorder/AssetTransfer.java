package cn.obd.recorder;

import java.util.zip.CRC32;

final class AssetTransfer {
    static final int FACE_BYTES = 200 * 200 * 2, AUDIO_MAX = 8000 * 8;
    final int id, slot;
    private final byte[] bytes;
    private final int max;
    private final boolean preview;
    private int sent = -1;
    private boolean ended;

    AssetTransfer(int id, int slot, byte[] bytes, int mtu) {
        this(id, slot, bytes, mtu, false);
    }

    AssetTransfer(int id, int slot, byte[] bytes, int mtu, boolean preview) {
        if (id < 1 || id > 255 || slot < 0 || slot > 6 || mtu < 67 ||
                (bytes.length != 0 && (slot < 4 ? bytes.length != FACE_BYTES
                        : slot < 6 ? bytes.length < 80 || bytes.length > AUDIO_MAX : bytes.length != 2)))
            throw new IllegalArgumentException("Invalid asset");
        this.id = id;
        this.slot = slot;
        this.bytes = bytes;
        this.preview = preview;
        max = Math.min(mtu - 3, 244) - 5;
    }

    byte[] next() {
        if (ended) return null;
        if (preview) {
            ended = true;
            return new byte[]{12, (byte) id, (byte) slot};
        }
        if (sent < 0) {
            sent = 0;
            CRC32 crc = new CRC32();
            crc.update(bytes);
            byte[] begin = {9, (byte) id, (byte) slot, 0, 0, 0, 0, 0, 0, 0};
            put(begin, 3, bytes.length, 3);
            put(begin, 6, crc.getValue(), 4);
            return begin;
        }
        if (sent == bytes.length) {
            ended = true;
            return new byte[]{11, (byte) id};
        }
        int n = Math.min(max, bytes.length - sent);
        byte[] part = new byte[n + 5];
        part[0] = 10;
        part[1] = (byte) id;
        put(part, 2, sent, 3);
        System.arraycopy(bytes, sent, part, 5, n);
        sent += n;
        return part;
    }

    private static void put(byte[] packet, int at, long v, int size) {
        for (int i = 0; i < size; i++) packet[at + i] = (byte) (v >> (8 * i));
    }
}
