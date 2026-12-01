package cn.obd.recorder;
import java.util.ArrayDeque;

/** Clock-injected recovery; neither reads Bluetooth nor sends a command. */
public final class ReadRecovery {
    public static final long PROBE_GAP_MS=15000, RETRY_WINDOW_MS=180000;
    private boolean probing;
    private int misses,probeMisses;
    private long nextProbe;
    private final ArrayDeque<Long> attempts=new ArrayDeque<>();
    public void reset(){probing=false;misses=probeMisses=0;nextProbe=0;attempts.clear();}
    public boolean probing(){return probing;}
    public boolean mayRead(long now){return !probing || now>=nextProbe;}
    public void probeSent(long now){if(probing)nextProbe=now+PROBE_GAP_MS;}
    public void linkLost(){probing=true;misses=probeMisses=0;nextProbe=0;}
    /** true asks the transport to rebuild. Caller retains read intent. */
    public boolean timeout(long now){
        if(probing){if(nextProbe<now)nextProbe=now+PROBE_GAP_MS;return ++probeMisses>=2;}
        if(++misses>=3){probing=true;probeMisses=0;nextProbe=now+PROBE_GAP_MS;}
        return false;
    }
    public boolean success(){boolean recovered=probing;probing=false;misses=probeMisses=0;nextProbe=0;return recovered;}
    private void expire(long now){while(!attempts.isEmpty() && now-attempts.peekFirst()>=RETRY_WINDOW_MS)attempts.removeFirst();}
    public long nextConnection(long now){expire(now);return attempts.size()<3?now:attempts.peekFirst()+RETRY_WINDOW_MS;}
    public boolean admitConnection(long now){if(nextConnection(now)>now)return false;attempts.addLast(now);return true;}
}
