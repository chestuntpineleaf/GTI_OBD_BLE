package cn.obd.recorder;
import java.util.*;
import java.nio.file.*;
import java.io.*;

public final class DeepProbeTest {
    static void check(boolean b,String why){if(!b)throw new AssertionError(why);}
    static byte[] hex(String s){return Protocol.unhex(s);}
    static final class Host implements DeepProbe.Host {
        List<String> events=new ArrayList<>();List<Object[]> data=new ArrayList<>();String result;boolean clean;
        public void log(String kind,Object... fields){events.add(kind);data.add(fields);}
        public void done(String r,boolean c){result=r;clean=c;}
    }
    static byte[] bundle(int id,byte[] data){byte[] b=new byte[data.length+6];b[0]=1;DeepWire.put16(b,1,data.length+3);b[3]=(byte)data.length;DeepWire.put16(b,4,id);System.arraycopy(data,0,b,6,data.length);return b;}
    static void reply(DeepProbe p,int seq,byte[] body,long now){byte[] wire=DeepWire.envelope(seq,body,true);for(byte b:wire)p.receive(new byte[]{b},now);}
    static void legacyReply(DeepProbe p,int seq,long now){byte[] b={(byte)0x55,(byte)seq,4,0x60,0x0b,0x60,1,1,0};int sum=0;for(int i=1;i<b.length-1;i++)sum^=b[i]&255;b[b.length-1]=(byte)sum;p.receive(b,now);}
    static final class Harness {
        Host host=new Host();DeepProbe probe=new DeepProbe(host);int rxSeq;long now=1000;List<byte[]> requests=new ArrayList<>();
        Harness(){probe.start(now,false);}
        void run(String scenario){
            int rounds=0;
            while(probe.active()&&rounds++<400){now+=120;byte[] wire=probe.next(now);if(wire==null)continue;requests.add(wire);
                if((wire[0]&255)==0xaa){int seq=wire[1]&255;check(Arrays.equals(wire,Protocol.adapterDiagnostic(seq,seq==0xe0)),"fixed adapter start/stop only");legacyReply(probe,seq,now);continue;}
                int seq=DeepWire.u16(wire,2);byte[] inner=Arrays.copyOfRange(wire,11,wire.length-1);
                // Both captured replies are required for configuration; a single ACK
                // must not promote a request to a successful vehicle measurement.
                reply(probe,seq,hex("00 00 02 00 00"),now);
                if(inner[0]==0x61&&inner[1]==4){int id=DeepWire.u16(inner,5);byte[] can=Arrays.copyOfRange(inner,7,inner.length-1);
                    check(id==0x200||id==0x740,"only engine CAN IDs");
                    if(id==0x200){reply(probe,seq,bundle(0x201,hex("00 D0 00 03 40 07 01")),now);continue;}
                    if((can[0]&255)==0xa0){reply(probe,seq,bundle(0x300,hex("A1 0F 8A FF 4A FF")),now);continue;}
                    if((can[0]&255)==0xa8){reply(probe,seq,hex("01 FF FF"),now);continue;}
                    check(can.length==5,"two-byte KWP only");int service=can[3]&255,arg=can[4]&255;
                    check(service==0x10&&arg==0x89||service==0x1a&&(arg==0x9b||arg==0x91)||service==0x21&&(arg==1||arg==115||arg==118||arg==134),"no control commands");
                    byte[] response;
                    if(service==0x10)response=hex("50 89");
                    else if(service==0x1a)response=new byte[]{0x5a,(byte)arg,0x45,0x43,0x55};
                    else if(scenario.equals("security")){response=hex("7F 21 33");}
                    else if(arg==134&&scenario.equals("unsupported")){response=hex("7F 21 12");}
                    else if(scenario.equals("wrong_group")){response=hex("61 FE 05 0A 96");}
                    else if(scenario.equals("pending")){response=hex("7F 21 78");}
                    else response=new byte[]{0x61,(byte)arg,1,40,100,5,10,(byte)180,18,100,(byte)250,18,100,(byte)255,(byte)254,1,2};
                    // Split across TP frames, including an unknown formula field.
                    byte[] full=new byte[response.length+2];DeepWire.put16(full,0,response.length);System.arraycopy(response,0,full,2,response.length);
                    for(int i=0;i<full.length;i+=7){int n=Math.min(7,full.length-i);byte[] d=new byte[n+1];d[0]=(byte)((i+n==full.length?0x10:0x20)|(rxSeq++&15));System.arraycopy(full,i,d,1,n);reply(probe,seq,bundle(0x300,d),now);}
                }else{
                    check(!(inner[0]==0x60&&inner[1]==4),"no persistent periodic keepalive");
                    reply(probe,seq,hex("00 00 02 00 00"),now);
                }
            }
            check(!probe.active(),"finite completion: "+scenario);check(host.clean,"adapter cleanup acknowledged: "+scenario);
        }
    }
    public static void main(String[] args)throws Exception{
        check(Arrays.equals(Protocol.adapterDiagnostic(0x4c,true),hex("AA 4C 07 60 01 01 1B FF FF FF FF 30")),"captured startDiag exact bytes");
        check(Arrays.equals(Protocol.adapterDiagnostic(0x4d,false),hex("AA 4D 07 60 01 01 1B 00 00 00 00 31")),"captured stopDiag exact bytes including zeros");
        if(args.length>0){int count=0;for(String line:Files.readAllLines(Paths.get(args[0]))){String[] v=line.split("\t");byte[] bytes=hex(v[1]);final List<DeepWire.Frame> frames=new ArrayList<>();final List<String> errors=new ArrayList<>();
            DeepWire.Decoder d=new DeepWire.Decoder(v[0].equals("RX"),new DeepWire.Listener(){public void frame(DeepWire.Frame f){frames.add(f);}public void error(String s,byte[] b){errors.add(s);}});
            for(byte b:bytes)d.feed(new byte[]{b},100);check(frames.size()==1&&errors.isEmpty(),"captured envelope "+count);check(Arrays.equals(frames.get(0).wire,bytes),"capture byte fidelity");count++;}
            check(count==1461,"all real deep frames");System.out.println("PASS 1461 captured envelopes, one-byte fragmentation, exact bytes");}
        List<String> errors=new ArrayList<>();DeepWire.Decoder bad=new DeepWire.Decoder(true,new DeepWire.Listener(){public void frame(DeepWire.Frame f){throw new AssertionError("corrupt accepted");}public void error(String s,byte[] b){errors.add(s);}});
        byte[] b=DeepWire.envelope(1,hex("00 00 02 00 00"),true);b[b.length-1]^=1;bad.feed(b,0);check(errors.contains("deep_checksum"),"checksum rejection");
        b=DeepWire.envelope(1,hex("00 00 02 00 00"),true);b[6]^=1;bad.feed(b,0);check(errors.contains("deep_length"),"length complement rejection");
        boolean rejected=false;try{DeepWire.canFrames(hex("01 00 04 08 03 00 12"));}catch(IllegalArgumentException e){rejected=true;}check(rejected,"DLC mismatch rejected");
        DeepWire.TpAssembler a=new DeepWire.TpAssembler();rejected=false;try{a.accept(hex("11 00 02 61 01"));}catch(IllegalArgumentException e){rejected=true;}check(rejected,"TP sequence mismatch rejected");
        for(String scenario:new String[]{"success","unsupported","security","wrong_group","pending"}){
            Harness h=new Harness();h.run(scenario);
            if(scenario.equals("success"))check(h.host.events.contains("deep_measurement_candidate")&&h.host.result.equals("completed"),"successful measurements");
            if(scenario.equals("unsupported"))check(h.host.events.contains("deep_negative_response")&&h.host.result.equals("completed"),"negative group continues");
            if(scenario.equals("security"))check(h.host.result.equals("security_access_required"),"no security bypass");
            if(scenario.equals("wrong_group"))check(h.host.result.equals("unexpected_KWP_response"),"request matching");
            if(scenario.equals("pending"))check(h.host.result.startsWith("request_timeout"),"bounded response pending");
        }
        Host host=new Host();DeepProbe p=new DeepProbe(host);p.start(0,false);byte[] q=p.next(0);legacyReply(p,0xe0,0);check(p.next(5000)==null,"ten-second observed settle");q=p.next(10001);reply(p,DeepWire.u16(q,2)+1,hex("00 00 02 00 00"),10002);check(p.next(10120)==null,"wrong sequence ignored");
        p.next(15000);for(int i=1;i<20&&p.active();i++)p.next(15000+i*1500);check(!p.active()&&!host.clean,"unresponsive adapter bounded fallback");
        host=new Host();p=new DeepProbe(host);p.start(0,true);q=p.next(0);check(Arrays.equals(Arrays.copyOfRange(q,11,q.length-1),hex("60 06 00")),"crash recovery only disables reception");p.disconnected();check(!p.active(),"disconnect cancels probe");
        System.out.println("PASS deep trial: bounded success/unsupported/security/pending, strict matching, cleanup, malformed frames, engine-only whitelist; all values synthetic except envelope replay");
    }
}
