package cn.obd.recorder;

/** Testable timing/identity decisions; never enables vehicle requests itself. */
public final class RecoveryPolicy {
    public static final long SCAN_WINDOW_MS=30000, HEARTBEAT_MS=10000, MIN_SCAN_GAP_MS=10000;
    public static long nextScan(long now,long lastStart) {return Math.max(now+2000,lastStart+MIN_SCAN_GAP_MS);}
    public static boolean softwareScan(int silentWindows,boolean interactive) {return interactive && silentWindows%2==1;}
    public static boolean matches(String target,String learnedAddress,String advertisedName,String address) {
        if(address==null)return false;
        return target.equals(advertisedName) || target.equalsIgnoreCase(address)
            || (!learnedAddress.isEmpty() && learnedAddress.equalsIgnoreCase(address));
    }
    public static boolean nearThirtySecondPeerClose(int status,long connectedMs,int submittedRequests) {
        return status==19 && submittedRequests==0 && connectedMs>=27000 && connectedMs<=33000;
    }
    public static String disconnectMeaning(int status) {
        switch(status) {
            case 19:return "对端结束连接 (0x13)";
            case 8:return "连接监督超时 (0x08)";
            case 22:return "本地结束连接 (0x16)";
            case 133:return "Android GATT 错误 (133)";
            case 0:return "连接已关闭";
            default:return "GATT 状态 "+status;
        }
    }
    private RecoveryPolicy() {}
}
