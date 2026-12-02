package cn.obd.recorder;
import java.nio.*;
public final class CompanionProtocol {
 /** Minimum spacing between OBD requests on the ESP32: 100 ms (10/s, experimental) .. 1000 ms (1/s). */
 public static final int MIN_INTERVAL=100,MAX_INTERVAL=1000,DEFAULT_INTERVAL=250;
 public static final int[] PIDS={12,13,5,92,11,51,15,17,66,4,16,14,6,7,35,60,67,68,70,73,74,69,76,94};
 public static final String[] NAMES={"转速","车速","水温","机油温度","进气绝对压力","大气压力","进气温度","节气门","ECU 电压","计算负荷","空气流量","点火提前角","短期燃油修正","长期燃油修正","燃油轨压","催化器温度","绝对负荷","目标当量比","环境温度","踏板 D","踏板 E","相对节气门","目标节气门","燃油流量"};
 public static final String[] UNITS={"rpm","km/h","°C","°C","kPa","kPa","°C","%","V","%","g/s","°","%","%","kPa","°C","%","λ","°C","%","%","%","%","L/h"};
 public static final long[] STALE={7000,8000,20000,20000,7000,45000,30000,15000,40000,25000,60000,60000,60000,60000,60000,60000,60000,60000,60000,60000,60000,60000,60000,60000};
 public static byte[] config(int interval,int mask){if(interval<MIN_INTERVAL||interval>MAX_INTERVAL||(mask&1023)!=1023||(mask&~0xffffff)!=0)throw new IllegalArgumentException("config bounds");return ByteBuffer.allocate(8).order(ByteOrder.LITTLE_ENDIAN).put((byte)1).putShort((short)interval).putInt(mask).put((byte)0).array();}
 /** Time v1 for characteristic 0004: version 1, unix ms LE64, UTC offset minutes LE16. Matches firmware decodeTime. */
 public static byte[] time(long unixMs,int tzMinutes){return ByteBuffer.allocate(11).order(ByteOrder.LITTLE_ENDIAN).put((byte)1).putLong(unixMs).putShort((short)tzMinutes).array();}
 public static boolean validConfig(byte[] b){if(b==null||b.length!=8||b[0]!=1||b[7]!=0)return false;try{ByteBuffer v=ByteBuffer.wrap(b).order(ByteOrder.LITTLE_ENDIAN);config(v.getShort(1)&65535,v.getInt(3));return true;}catch(Exception e){return false;}}
 public static final class Sample {public int type,pid,flags;public long epoch,uptime,age,boardSample;public float value;}
 public static Sample decode(byte[] b){if(b==null||b.length!=20||b[0]!=1||(b[1]!=1&&b[1]!=2))return null;ByteBuffer v=ByteBuffer.wrap(b).order(ByteOrder.LITTLE_ENDIAN);Sample s=new Sample();s.type=b[1];s.pid=b[2]&255;s.flags=b[3]&255;s.epoch=v.getInt(4)&0xffffffffL;s.uptime=v.getInt(8)&0xffffffffL;s.value=v.getFloat(12);s.age=v.getInt(16)&0xffffffffL;s.boardSample=(s.uptime-s.age)&0xffffffffL;
 if(s.type==1){boolean known=false;for(int p:PIDS)known|=p==s.pid;if(!known||!Float.isFinite(s.value))return null;}return s;}
}
