package cn.obd.recorder;
public final class RecoveryPolicyTest {
    static int checks;
    static void check(boolean value,String message){checks++;if(!value)throw new AssertionError(message);}
    public static void main(String[] args){
        String target="TEST-OBD",peer="02:00:00:00:00:01";
        check(RecoveryPolicy.matches(target,peer,null,peer),"existing system link needs no advertisement/name");
        check(RecoveryPolicy.matches(target,"",target,peer),"first discovery matches exact advertised identity");
        check(!RecoveryPolicy.matches(target,peer,"Different NUS device","01:02:03:04:05:06"),"never connect another NUS device");
        check(!RecoveryPolicy.matches(target,"",null,"01:02:03:04:05:06"),"nameless unknown device rejected");
        check(RecoveryPolicy.matches(peer,"",null,peer.toLowerCase()),"explicit address is case insensitive");
        check(!RecoveryPolicy.softwareScan(0,true),"start with native filtered scan");
        check(RecoveryPolicy.softwareScan(1,true),"first silent window escalates while interactive");
        check(!RecoveryPolicy.softwareScan(1,false),"no unfiltered scan while screen off");
        check(!RecoveryPolicy.softwareScan(2,true),"alternate back to filtered scan");
        check(RecoveryPolicy.nextScan(101,100)==10100,"avoid scan start throttling");
        check(RecoveryPolicy.nextScan(30100,100)==32100,"timeout gets cooldown");
        check(RecoveryPolicy.nearThirtySecondPeerClose(19,29980,0),"captured passive 30 second peer close");
        check(!RecoveryPolicy.nearThirtySecondPeerClose(19,29980,1),"do not claim no request after submitting one");
        check(!RecoveryPolicy.nearThirtySecondPeerClose(8,29980,0),"supervision timeout is distinct");
        check(!RecoveryPolicy.nearThirtySecondPeerClose(19,5000,0),"short peer disconnect is distinct");
        System.out.println("PASS recovery/identity regression checks="+checks);
    }
}
