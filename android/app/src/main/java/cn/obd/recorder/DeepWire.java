package cn.obd.recorder;

import java.io.ByteArrayOutputStream;
import java.util.*;

/** A300 diagnostic envelope, validated against the 2026-11-29 capture.
 * This class has no Bluetooth access. A frame is not an authorization to send it. */
public final class DeepWire {
    public interface Listener { void frame(Frame f); void error(String reason,byte[] bytes); }
    public static final class Frame {
        public final int sequence; public final byte[] body,wire;
        Frame(byte[] b){wire=b;sequence=u16(b,2);body=Arrays.copyOfRange(b,8,b.length-1);}
    }
    public static byte[] packet(int sequence,byte[] inner) {
        if(sequence<0||sequence>65535||inner.length>1024)throw new IllegalArgumentException("envelope bounds");
        byte[] body=new byte[inner.length+3];body[0]=1;put16(body,1,inner.length);System.arraycopy(inner,0,body,3,inner.length);
        return envelope(sequence,body,false);
    }
    static byte[] envelope(int sequence,byte[] body,boolean rx) {
        byte[] b=new byte[body.length+9];b[0]=(byte)(rx?0xaa:0x55);b[1]=(byte)(rx?0x55:0xaa);
        put16(b,2,sequence);put16(b,4,body.length);put16(b,6,(~body.length)&65535);
        System.arraycopy(body,0,b,8,body.length);int sum=0;for(int i=0;i<b.length-1;i++)sum^=b[i]&255;b[b.length-1]=(byte)sum;return b;
    }
    public static final class Decoder {
        private final Listener listener;private final boolean rx;
        private final ByteArrayOutputStream buffer=new ByteArrayOutputStream();private long last;
        public Decoder(boolean rx,Listener listener){this.rx=rx;this.listener=listener;}
        public void reset(){buffer.reset();}
        public void expire(long now){if(buffer.size()>0&&now-last>3000){listener.error("deep_partial_timeout",buffer.toByteArray());reset();}}
        public void feed(byte[] bytes,long now){
            expire(now);int head=rx?0xaa:0x55,second=rx?0x55:0xaa;
            for(byte v:bytes){int x=v&255;last=now;
                if(buffer.size()==0){if(x==head)buffer.write(x);continue;}
                if(buffer.size()==1&&x!=second){reset();if(x==head)buffer.write(x);continue;}
                buffer.write(x);byte[] b=buffer.toByteArray();
                if(b.length>=8){int len=u16(b,4);
                    if((len^u16(b,6))!=65535||len>8192){listener.error("deep_length",b);reset();continue;}
                    if(b.length==len+9){int sum=0;for(byte q:b)sum^=q&255;reset();if(sum!=0)listener.error("deep_checksum",b);else listener.frame(new Frame(b));}
                }
            }
        }
    }
    public static final class Can {public final int id;public final byte[] data;Can(int id,byte[] data){this.id=id;this.data=data;}}
    public static List<Can> canFrames(byte[] body){
        List<Can> out=new ArrayList<>();if(Arrays.equals(body,Protocol.unhex("01 FF FF")))return out;
        if(body.length<1)throw new IllegalArgumentException("empty CAN bundle");
        int n=body[0]&255,pos=1;if(n==0||n>64)throw new IllegalArgumentException("CAN bundle count");
        for(int i=0;i<n;i++){
            if(pos+2>body.length)throw new IllegalArgumentException("CAN bundle header");int len=u16(body,pos);pos+=2;
            if(len<3||len>11||pos+len>body.length||(body[pos]&255)!=len-3)throw new IllegalArgumentException("CAN DLC/length");
            int id=u16(body,pos+1);if(id>0x7ff)throw new IllegalArgumentException("CAN ID");
            out.add(new Can(id,Arrays.copyOfRange(body,pos+3,pos+len)));pos+=len;
        }
        if(pos!=body.length)throw new IllegalArgumentException("CAN trailing bytes");return out;
    }
    public static final class TpAssembler {
        private final ByteArrayOutputStream data=new ByteArrayOutputStream();private int size=-1,next;
        public void reset(){data.reset();size=-1;next=0;}
        public byte[] accept(byte[] b){
            if(b.length<1)throw new IllegalArgumentException("TP empty");int op=(b[0]&255)>>4;
            if(op>3)return null;
            if((b[0]&15)!=next)throw new IllegalArgumentException("TP sequence");next=(next+1)&15;
            int start=1;if(size<0){if(b.length<3)throw new IllegalArgumentException("TP first");size=u16(b,1);start=3;if(size<1||size>1024)throw new IllegalArgumentException("TP size");}
            data.write(b,start,b.length-start);if(data.size()>size)throw new IllegalArgumentException("TP overflow");
            if((op&1)==1){if(data.size()!=size)throw new IllegalArgumentException("TP final length");byte[] result=data.toByteArray();size=-1;data.reset();return result;}
            return null;
        }
    }
    static int u16(byte[] b,int p){return (b[p]&255)*256+(b[p+1]&255);}
    static void put16(byte[] b,int p,int n){b[p]=(byte)(n>>8);b[p+1]=(byte)n;}
    private DeepWire(){}
}
