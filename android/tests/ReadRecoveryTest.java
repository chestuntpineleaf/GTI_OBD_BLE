package cn.obd.recorder;
import java.util.*;
public final class ReadRecoveryTest {
    static int checks;
    static void check(boolean ok,String message){checks++;if(!ok)throw new AssertionError(message);}
    public static void main(String[] args){
        ReadRecovery r=new ReadRecovery();
        check(!r.timeout(5000)&&!r.probing(),"one lost request does not tear down link");
        check(!r.timeout(10000)&&!r.probing(),"two misses remain ordinary");
        check(!r.timeout(15000)&&r.probing(),"third miss enters recoverable probe state");
        check(!r.mayRead(29999)&&r.mayRead(30000),"probe backoff");
        r.probeSent(30000);check(!r.timeout(35001),"first failed probe keeps intent");
        check(!r.mayRead(44999)&&r.mayRead(45000),"probe rate bounded");
        r.probeSent(45000);check(r.timeout(50001),"second probe asks transport to rebuild");
        r.linkLost();check(r.probing()&&r.mayRead(60000),"new link initially probes");
        check(r.success()&&!r.probing(),"valid matched baseline resumes sampling");
        check(r.admitConnection(0)&&r.admitConnection(10000)&&r.admitConnection(20000),"three connection attempts");
        r.success();check(!r.admitConnection(30000),"single successful value does not reset connection budget");
        check(r.nextConnection(30000)==180000,"cooldown schedules automatic future retry");
        check(r.admitConnection(180000),"budget naturally becomes available");
        r.reset();check(r.admitConnection(180001),"explicit user retry resets budget");

        SamplingPlan p=new SamplingPlan();p.configure(new int[]{3,16,52});
        Set<Integer> observed=new HashSet<>();int last=-1;
        for(int i=0;i<100;i++){
            int pid=p.next();observed.add(pid);
            if(PidCatalog.capability(pid))p.value(pid,pid==0?0xBE1FA813L:pid==32?0xA005B011L:0xFED00400L);
            else {if(!PidCatalog.baseline(pid))check(last<0||PidCatalog.baseline(last),"optional request never runs back-to-back");p.value(pid,1);}
            last=pid;
        }
        check(observed.containsAll(Arrays.asList(0,32,3,16,52,5,12,13)),"capabilities and selected observed values");
        check(!observed.contains(64),"unused capability page is not polled");
        check(!p.timeout(16)&&p.timeout(16),"isolate optional PID after two misses");
        for(int i=0;i<30;i++)check(p.next()!=16,"suppressed PID is not retried in same connection");
        p.linkReset();check(!p.supported(52),"new connection revalidates support");
        p.configure(new int[]{52});
        for(int i=0;i<80;i++){int pid=p.next();check(pid!=52,"unsupported next page never transmitted");p.value(pid,pid==0?0:1);}
        boolean rejected=false;try{p.configure(new int[]{0x5c});}catch(IllegalArgumentException e){rejected=true;}
        check(rejected,"oil temperature is not sent merely because user wants it");

        p.configure(PidCatalog.OPTIONAL);observed.clear();
        for(int i=0;i<240;i++){int pid=p.next();observed.add(pid);p.value(pid,PidCatalog.capability(pid)?(pid==0?0xBE1FA813L:pid==32?0xA005B011L:0xFED00400L):1);}
        for(int pid:PidCatalog.OPTIONAL)check(observed.contains(pid),"all observed optional PIDs get a slot: "+pid);
        check(observed.containsAll(Arrays.asList(0,32,64,5,12,13)),"all three capability pages and baseline retained");

        Protocol.Frame maf=ProtocolTest.response("55 42 0d 60 0a 0b 08 07 e8 04 41 10 01 2e aa aa aa 00");
        byte[] fixed=maf.decoded.clone();int xor=0;for(int i=1;i<fixed.length-1;i++)xor^=Protocol.u(fixed[i]);fixed[fixed.length-1]=(byte)xor;
        maf=new Protocol.Frame(fixed,fixed);
        check(Protocol.value(maf,0x42,16)==3.02,"actual captured MAF bytes decoded");
        fixed[9]=3;xor=0;for(int i=1;i<fixed.length-1;i++)xor^=Protocol.u(fixed[i]);fixed[fixed.length-1]=(byte)xor;
        check(Protocol.value(new Protocol.Frame(fixed,fixed),0x42,16)==null,"incorrect PCI cannot consume CAN padding");
        System.out.println("PASS automatic recovery, connection budget and capability-gated sampling checks="+checks);
    }
}
