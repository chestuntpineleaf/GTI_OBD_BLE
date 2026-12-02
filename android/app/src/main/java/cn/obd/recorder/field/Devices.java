package cn.obd.recorder.field;

import java.util.List;
import java.util.Locale;
import java.util.UUID;

/** How a scanned Bluetooth device is classified in the device lists. No Android access. */
public final class Devices {
    /** The ESP32 companion service the board advertises (firmware/main/companion.cpp). */
    public static final UUID BOARD_SERVICE = UUID.fromString("c0de0001-4754-4900-8000-000000000001");

    public static boolean board(String name, List<String> uuids) {
        return "GTI-COMPANION".equals(name) || uuids.contains(BOARD_SERVICE.toString());
    }

    /** Looks like an OBD adapter: the usual Vgate / vLinker / ELM names or their BLE UART services. */
    public static boolean adapter(String name, List<String> uuids) {
        String n = name == null ? "" : name.toLowerCase(Locale.ROOT);
        if (n.contains("vlink") || n.contains("v-link") || n.contains("vgate") || n.contains("icar") || n.contains("obd") || n.contains("elm"))
            return true;
        return uuids.contains("18F0") || uuids.contains("FFF0") || uuids.contains("FFE0");
    }

    /** "18F0" for Bluetooth base UUIDs, the full UUID otherwise. */
    public static String shortUuid(String s) {
        return s.endsWith("-0000-1000-8000-00805f9b34fb") && s.startsWith("0000") ? s.substring(4, 8).toUpperCase(Locale.ROOT) : s;
    }

    private Devices() {}
}
