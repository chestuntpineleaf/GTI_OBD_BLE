package cn.obd.recorder;
import java.util.*;
import java.nio.file.*;

/** Plain Java regression harness, including optional real HCI-derived fixtures. */
public final class ProtocolTest {
    static int assertions;
    static void check(boolean value,String message) {assertions++;if(!value)throw new AssertionError(message);}
    static class Sink implements Protocol.Listener {
        List<Protocol.Frame> frames=new ArrayList<>();int errors,debug;
        public void frame(Protocol.Frame f){frames.add(f);}
        public void error(String reason,byte[] bytes){errors++;}
        public void debug(byte[] bytes){debug++;}
    }
    static Protocol.Frame response(String hex) {
        Sink s=new Sink();new Protocol.Decoder(0x55,s).feed(Protocol.unhex(hex),0);
        check(s.frames.size()==1,"frame count");return s.frames.get(0);
    }
    public static void main(String[] args)throws Exception {
        String rpm="55 27 0D 60 0A 0B 08 07 E8 04 41 0C 0B D8 AA AA AA 9C";
        String speed="55 26 0D 60 0A 0B 08 07 E8 03 41 0D 00 AA AA AA AA E2";
        String water="55 3B 0D 60 0A 0B 08 07 E8 03 41 05 7C AA AA AA AA 8B";
        check(Protocol.value(response(rpm),0x27,12)==758,"RPM");
        check(Protocol.value(response(speed),0x26,13)==0,"speed zero is valid");
        check(Protocol.value(response(water),0x3b,5)==84,"water");
        check(Protocol.value(response(rpm),0x26,12)==null,"wrong sequence");
        check(Protocol.value(response(rpm),0x27,13)==null,"wrong PID");
        Protocol.Frame corrupt=response(rpm.substring(0,rpm.length()-2)+"9D");
        check(!corrupt.valid && Protocol.value(corrupt,0x27,12)==null,"bad XOR rejected");
        Protocol.Pending p=new Protocol.Pending(0x27,12,0);
        check(p.accept(response(rpm),5001)==null,"late response");
        check(p.accept(response(rpm),5000)==758,"deadline boundary");
        for(int seq=0;seq<256;seq++)for(int pid=0;pid<256;pid++) {
            if(!PidCatalog.allowed(pid))continue;
            byte[] wire=Protocol.readPid(seq,pid);
            check(wire.length<=20,"whitelist frame fits 20 byte ATT");
            for(int split=0;split<=wire.length;split++) {
                Sink sink=new Sink();Protocol.Decoder decoder=new Protocol.Decoder(0xaa,sink);
                decoder.feed(Arrays.copyOfRange(wire,0,split),0);decoder.feed(Arrays.copyOfRange(wire,split,wire.length),1);
                check(sink.frames.size()==1 && sink.errors==0,"TX arbitrary fragmentation");
                Protocol.Frame f=sink.frames.get(0);
                check(f.valid && f.sequence==seq && Protocol.u(f.body[7])==pid,"TX roundtrip");
            }
        }
        for(int pid:new int[]{9,0x0b,0x22,0x56,0x5c,0x5e,256}) {
            boolean rejected=false;try{Protocol.readPid(1,pid);}catch(IllegalArgumentException e){rejected=true;}
            check(rejected,"nonwhitelist PID blocked");
        }
        for(int seq:new int[]{-1,256}) {
            boolean rejected=false;try{Protocol.readPid(seq,12);}catch(IllegalArgumentException e){rejected=true;}
            check(rejected,"invalid sequence blocked");
        }
        byte[] r=Protocol.unhex(rpm);
        for(int split=0;split<=r.length;split++) {
            Sink sink=new Sink();Protocol.Decoder d=new Protocol.Decoder(0x55,sink);
            d.feed(Arrays.copyOfRange(r,0,split),0);d.feed(Arrays.copyOfRange(r,split,r.length),1);
            check(sink.frames.size()==1 && sink.frames.get(0).valid,"RX fragmentation");
        }
        Sink s=new Sink();Protocol.Decoder d=new Protocol.Decoder(0x55,s);
        d.feed(new byte[]{0x55,1},0);d.expire(3001);d.feed(r,3002);
        check(s.errors==1 && s.frames.size()==1,"partial timeout recovery");
        s=new Sink();d=new Protocol.Decoder(0x55,s);
        d.feed(new byte[]{0x55,0x56,0x55},0);d.feed(Arrays.copyOfRange(r,1,r.length),1);
        check(s.errors==1 && s.frames.size()==1,"invalid escape resync on header");
        s=new Sink();d=new Protocol.Decoder(0x55,s);
        d.feed(new byte[]{(byte)0xcc,65,66},0);d.feed(r,1);
        check(s.debug==1 && s.frames.size()==1,"debug demultiplex");
        s=new Sink();d=new Protocol.Decoder(0x55,s);
        byte[] two=new byte[r.length*2];System.arraycopy(r,0,two,0,r.length);System.arraycopy(r,0,two,r.length,r.length);
        d.feed(two,0);check(s.frames.size()==2,"coalesced frames");
        Random random=new Random(20261128);s=new Sink();d=new Protocol.Decoder(0x55,s);
        for(int i=0;i<10000;i++){byte[] data=new byte[random.nextInt(50)];random.nextBytes(data);d.feed(data,i*10L);s.frames.clear();}
        check(true,"malformed stream does not crash");
        System.out.println("PASS protocol assertions="+assertions+"; fuzz chunks=10000");
        if(args.length>0)realCapture(Paths.get(args[0]));
    }
    static void realCapture(Path path)throws Exception {
        Map<String,Protocol.Decoder> decoders=new HashMap<>();
        Map<String,Protocol.Frame> requests=new HashMap<>();
        int[] count={0,0,0,0,0}; // frames, errors, debug, invalid XOR, values
        for(String line:Files.readAllLines(path)) {
            String[] a=line.split("\t");if(a.length!=4)continue;
            String session=a[0],direction=a[1],key=session+":"+direction;
            Protocol.Decoder decoder=decoders.get(key);
            if(decoder==null) {
                decoder=new Protocol.Decoder(direction.equals("tx")?0xaa:0x55,new Protocol.Listener(){
                    public void frame(Protocol.Frame f){
                        count[0]++;if(!f.valid)count[3]++;
                        String k=session+":"+f.sequence;
                        if(direction.equals("tx"))requests.put(k,f);
                        else {
                            Protocol.Frame q=requests.get(k);
                            if(q!=null && q.valid && q.body.length==13 && q.body[0]==9 && q.body[5]==2 && q.body[6]==1
                                    && Protocol.value(f,q.sequence,Protocol.u(q.body[7]))!=null)count[4]++;
                        }
                    }
                    public void error(String k,byte[] b){count[1]++;}
                    public void debug(byte[] b){count[2]++;}
                });decoders.put(key,decoder);
            }
            decoder.feed(Protocol.unhex(a[3]),Long.parseLong(a[2]));
        }
        check(Arrays.equals(count,new int[]{416,0,460,0,91}),"real capture counts "+Arrays.toString(count));
        System.out.println("PASS real capture: 416 frames, 460 debug notifications, 91 matched capability/value responses, 0 parser errors, 0 bad XOR");
    }
}
