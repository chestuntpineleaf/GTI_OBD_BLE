package cn.obd.recorder;
/** Only standard PIDs with complete positive responses in this car's capture.
 * No 0B/5C/5E, private command, or Mode 22 transmit path is included.
 */
public final class PidCatalog {
    public static final int[] OPTIONAL={0x03,0x04,0x06,0x07,0x0e,0x0f,0x10,0x11,0x15,0x1f,0x23,0x2e,0x33,0x34,0x3c,0x42,0x43,0x44,0x45,0x46,0x47,0x49,0x4a,0x4c};
    public static final String[] LABELS={"燃油系统状态","计算负荷","短期燃油修正","长期燃油修正","点火提前角","进气温度","空气质量流量 MAF","绝对节气门位置","后氧电压","发动机运行时间","直喷燃油轨压（不是涡轮压力）","蒸发排放净化指令","大气压力","前氧空燃当量比（另记电流）","催化器温度","ECU 电压","绝对负荷","目标空燃当量比","相对节气门位置","环境温度","节气门位置 B","踏板 D","踏板 E","节气门执行器指令"};
    public static boolean baseline(int p){return p==5||p==12||p==13;}
    public static boolean capability(int p){return p==0||p==0x20||p==0x40;}
    public static boolean allowed(int p){if(baseline(p)||capability(p))return true;for(int x:OPTIONAL)if(x==p)return true;return false;}
    public static int bytes(int p){
        if(capability(p)||p==0x34)return 4;
        switch(p){case 3:case 12:case 0x10:case 0x15:case 0x1f:case 0x23:case 0x3c:case 0x42:case 0x43:case 0x44:return 2;default:return 1;}
    }
    public static String unit(int p){
        switch(p){case 3:return "enum";case 5:case 0x0f:case 0x3c:case 0x46:return "degC";
        case 12:return "rpm";case 13:return "km/h";case 0x0e:return "deg";case 0x10:return "g/s";
        case 0x15:case 0x42:return "V";case 0x1f:return "s";case 0x23:case 0x33:return "kPa";
        case 0x34:case 0x44:return "ratio";default:return "%";}
    }
    public static String label(int p){for(int i=0;i<OPTIONAL.length;i++)if(OPTIONAL[i]==p)return LABELS[i];return baseline(p)?(p==12?"转速":p==13?"车速":"水温"):"能力页";}
    public static double decode(int p,byte[] b){
        int a=Protocol.u(b[8]),word=a*256+Protocol.u(b[9]);
        if(capability(p))return ((long)a<<24)|((long)Protocol.u(b[9])<<16)|((long)Protocol.u(b[10])<<8)|Protocol.u(b[11]);
        switch(p){
        case 5:case 0x0f:case 0x46:return a-40;
        case 12:return word/4.0;
        case 0x06:case 0x07:return (a-128)*100.0/128;
        case 0x0e:return a/2.0-64;
        case 0x10:return word/100.0;
        case 0x15:return a/200.0;
        case 0x1f:return word;
        case 0x23:return word*10.0;
        case 0x34:case 0x44:return word/32768.0;
        case 0x3c:return word/10.0-40;
        case 0x42:return word/1000.0;
        case 0x43:return word*100.0/255;
        case 3:case 13:case 0x33:return a;
        default:return a*100.0/255;
        }
    }
    private PidCatalog(){}
}
