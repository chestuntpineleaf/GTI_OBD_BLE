package cn.obd.recorder;
import java.nio.*;import java.util.*;
public final class CompanionTest{
 static void check(boolean b){if(!b)throw new AssertionError();}
 public static void main(String[] args){byte[] c=CompanionProtocol.config(500,0xffffff);check(CompanionProtocol.validConfig(c));check(Arrays.equals(c,new byte[]{1,(byte)244,1,(byte)255,(byte)255,(byte)255,0,0}));c[7]=1;check(!CompanionProtocol.validConfig(c));
 byte[] b=new byte[20];ByteBuffer v=ByteBuffer.wrap(b).order(ByteOrder.LITTLE_ENDIAN);b[0]=1;b[1]=1;b[2]=92;b[3]=5;v.putInt(4,2);v.putInt(8,10000);v.putFloat(12,99);v.putInt(16,250);CompanionProtocol.Sample s=CompanionProtocol.decode(b);check(s.value==99&&s.pid==92&&s.boardSample==9750&&s.epoch==2);b[0]=2;check(CompanionProtocol.decode(b)==null);b[0]=1;b[2]=(byte)255;check(CompanionProtocol.decode(b)==null);b[2]=92;v.putFloat(12,Float.NaN);check(CompanionProtocol.decode(b)==null);check(CompanionProtocol.decode(new byte[19])==null);
 for(int i=0;i<256;i++){boolean ok=false;try{CompanionProtocol.config(i,0xffffff);ok=true;}catch(IllegalArgumentException ex){}check(ok==(i>=100));}
 byte[] t=CompanionProtocol.time(1796142600000L,480);check(t.length==11&&t[0]==1);ByteBuffer tv=ByteBuffer.wrap(t).order(ByteOrder.LITTLE_ENDIAN);check(tv.getLong(1)==1796142600000L&&tv.getShort(9)==480);
 System.out.println("PASS: Android companion schema, config bounds, sample clock/value, invalid frames, time sync packet");}
}
