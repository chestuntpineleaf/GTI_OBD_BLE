package cn.obd.recorder;

import java.io.ByteArrayOutputStream;
import java.util.Arrays;
import java.util.Locale;

/** Observed A300-NE framing, observed Mode01 reads and fixed adapter start/stop. */
public final class Protocol {
    public static final String SERVICE = "6e400001-b5a3-f393-e0a9-e50e24dcca9e";
    public static final String TX = "6e400004-b5a3-f393-e0a9-e50e24dcca9e";
    public static final String RX = "6e400003-b5a3-f393-e0a9-e50e24dcca9e";
    public static final String CCCD = "00002902-0000-1000-8000-00805f9b34fb";
    public static final int[] PIDS = {12, 13, 5};

    public interface Listener {
        void frame(Frame frame);
        void debug(byte[] bytes);
        void error(String kind, byte[] partial);
    }
    public static final class Frame {
        public final byte[] decoded, wire, body;
        public final int sequence, type;
        public final boolean valid;
        Frame(byte[] data, byte[] raw) {
            decoded=data; wire=raw; sequence=u(data[1]); type=u(data[3]);
            body=Arrays.copyOfRange(data,4,data.length-1);
            int sum=0;
            for(int i=1;i<data.length-1;i++)sum^=u(data[i]);
            valid=sum==u(data[data.length-1]);
        }
    }
    public static final class Decoder {
        private final int head, escape;
        private final Listener listener;
        private final ByteArrayOutputStream decoded=new ByteArrayOutputStream();
        private final ByteArrayOutputStream wire=new ByteArrayOutputStream();
        private boolean escaping;
        private int expected=-1;
        private long lastByteMs;
        public Decoder(int head, Listener listener) {
            if(head!=0x55 && head!=0xaa)throw new IllegalArgumentException("direction");
            this.head=head; escape=head+1; this.listener=listener;
        }
        public void reset() { decoded.reset(); wire.reset(); escaping=false; expected=-1; }
        public void expire(long now) {
            if(decoded.size()>0 && now-lastByteMs>3000) {
                listener.error("partial_timeout",wire.toByteArray()); reset();
            }
        }
        public void feed(byte[] data,long now) {
            expire(now);
            if(data.length==0)return;
            if(head==0x55 && u(data[0])==0xcc && decoded.size()==0) {
                listener.debug(data.clone()); return;
            }
            // CC can also be valid payload at a fragment boundary. Preserve and
            // attempt normal framing; do not silently strip ambiguous bytes.
            if(head==0x55 && u(data[0])==0xcc && decoded.size()>0)
                listener.error("cc_at_partial_boundary",wire.toByteArray());
            int noise=0;
            for(byte x:data) {
                int b=u(x);
                if(decoded.size()==0) {
                    if(b!=head) {noise++;continue;}
                    decoded.write(b); wire.write(b); lastByteMs=now;continue;
                }
                wire.write(b); lastByteMs=now;
                if(escaping) {
                    escaping=false;
                    if(b!=1 && b!=2) {
                        listener.error("invalid_escape",wire.toByteArray());reset();
                        if(b==head) {decoded.write(b);wire.write(b);lastByteMs=now;}
                        continue;
                    }
                    decoded.write(b==1?escape:head);
                } else if(b==escape) {escaping=true;continue;}
                else if(b==head) {
                    listener.error("premature_header",wire.toByteArray());reset();
                    decoded.write(b);wire.write(b);lastByteMs=now;continue;
                } else decoded.write(b);
                if(decoded.size()==3)expected=u(decoded.toByteArray()[2])+5;
                if(expected>=0 && decoded.size()==expected) {
                    Frame f=new Frame(decoded.toByteArray(),wire.toByteArray());
                    reset(); listener.frame(f);
                }
                if(wire.size()>520) {listener.error("oversize",wire.toByteArray());reset();}
            }
            if(noise>0)listener.error("outside_frame_bytes_"+noise,data.clone());
        }
    }
    public static byte[] readPid(int sequence,int pid) {
        if(sequence<0 || sequence>255 || !PidCatalog.allowed(pid))
            throw new IllegalArgumentException("Only observed standard Mode 01 PIDs");
        byte[] body={(byte)9,11,8,7,(byte)0xdf,2,1,(byte)pid,0,0,0,0,0};
        byte[] inner=new byte[body.length+4];
        inner[0]=(byte)sequence;inner[1]=(byte)body.length;inner[2]=0x60;
        System.arraycopy(body,0,inner,3,body.length);
        int checksum=0;
        for(int i=0;i<inner.length-1;i++)checksum^=u(inner[i]);
        inner[inner.length-1]=(byte)checksum;
        ByteArrayOutputStream out=new ByteArrayOutputStream();out.write(0xaa);
        for(byte b:inner) {
            if(u(b)==0xaa) {out.write(0xab);out.write(2);}
            else if(u(b)==0xab) {out.write(0xab);out.write(1);}
            else out.write(u(b));
        }
        return out.toByteArray();
    }
    /** Adapter startDiag/stopDiag, not an ECU command. Exact bodies observed in
     * the evening capture; start/stop semantics also verified in ObdImplment. */
    public static byte[] adapterDiagnostic(int sequence,boolean start){
        if(sequence<0||sequence>255)throw new IllegalArgumentException("sequence");
        byte[] body=unhex(start?"01 01 1B FF FF FF FF":"01 01 1B 00 00 00 00");
        ByteArrayOutputStream out=new ByteArrayOutputStream();out.write(0xaa);
        byte[] inner=new byte[body.length+4];inner[0]=(byte)sequence;inner[1]=(byte)body.length;inner[2]=0x60;
        System.arraycopy(body,0,inner,3,body.length);int sum=0;for(int i=0;i<inner.length-1;i++)sum^=inner[i]&255;inner[inner.length-1]=(byte)sum;
        for(byte b:inner){int x=b&255;if(x==0xaa||x==0xab){out.write(0xab);out.write(x==0xaa?2:1);}else out.write(x);}return out.toByteArray();
    }
    public static Double value(Frame f,int expectedSequence,int pid) {
        byte[] b=f.body;
        if(!f.valid || f.type!=0x60 || f.sequence!=expectedSequence || b.length!=13
                || u(b[0])!=10 || u(b[1])!=11 || u(b[2])!=8
                || u(b[3])!=7 || u(b[4])!=0xe8 || u(b[6])!=0x41 || u(b[7])!=pid)return null;
        if(!PidCatalog.allowed(pid) || u(b[5])!=PidCatalog.bytes(pid)+2)return null;
        return PidCatalog.decode(pid,b);
    }
    public static final class Pending {
        public final int sequence,pid;
        public final long started,deadline;
        public Pending(int sequence,int pid,long now) {
            this.sequence=sequence;this.pid=pid;started=now;deadline=now+5000;
        }
        public Double accept(Frame frame,long now) {
            return now>deadline?null:value(frame,sequence,pid);
        }
    }
    public static int u(byte b) {return b&255;}
    public static String hex(byte[] bytes) {
        StringBuilder s=new StringBuilder();
        for(byte b:bytes) {if(s.length()>0)s.append(' ');s.append(String.format(Locale.ROOT,"%02X",u(b)));}
        return s.toString();
    }
    public static byte[] unhex(String s) {
        s=s.replace(" ","").trim();
        if((s.length()&1)!=0)throw new IllegalArgumentException("Odd hex length");
        byte[] b=new byte[s.length()/2];
        for(int i=0;i<b.length;i++)b[i]=(byte)Integer.parseInt(s.substring(i*2,i*2+2),16);
        return b;
    }
    public static String ascii(byte[] bytes) {
        StringBuilder s=new StringBuilder();
        for(byte b:bytes) {int n=u(b);s.append(n>=32 && n<=126?Character.toString((char)n):String.format(Locale.ROOT,"\\x%02X",n));}
        return s.toString();
    }
    private Protocol() {}
}
