package cn.obd.recorder;

import android.content.Context;
import android.os.Build;
import android.os.SystemClock;
import org.json.JSONObject;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.text.SimpleDateFormat;
import java.util.*;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

/** Local append-only JSONL; each event is flushed before publishing to UI. */
public final class SessionLog implements Closeable {
    public static final long LIMIT=64L*1024*1024;
    public final File directory;
    public final String id;
    private final FileOutputStream stream;
    private long bytes, index;
    private boolean closed;
    public SessionLog(Context context,String target) throws Exception {
        id=new SimpleDateFormat("yyyyMMdd_HHmmss_SSS",Locale.ROOT).format(new Date())+"_"+UUID.randomUUID().toString().substring(0,6);
        File root=new File(context.getFilesDir(),"sessions");
        directory=new File(root,id);
        if(!directory.mkdirs())throw new IOException("Cannot create session directory");
        stream=new FileOutputStream(new File(directory,"events.jsonl"),true);
        JSONObject meta=new JSONObject();
        meta.put("schema",1);meta.put("app_version","0.8.1");meta.put("session_id",id);
        meta.put("target",target);meta.put("manufacturer",Build.MANUFACTURER);meta.put("model",Build.MODEL);
        meta.put("android",Build.VERSION.RELEASE);meta.put("sdk",Build.VERSION.SDK_INT);
        meta.put("timezone",TimeZone.getDefault().getID());meta.put("capture_scope","this_app_GATT_and_matching_advertisements");
        meta.put("safety","ESP32 companion only; metric selection and bounded sampling interval. No OBD commands from Android.");
        try(FileOutputStream out=new FileOutputStream(new File(directory,"metadata.json"))) {
            out.write(meta.toString(2).getBytes(StandardCharsets.UTF_8));out.getFD().sync();
        }
        File exits=new File(context.getFilesDir(),"process_exits.json");
        if(exits.isFile())try(InputStream in=new FileInputStream(exits);OutputStream out=new FileOutputStream(new File(directory,"process_exits.json"))) {
            byte[] b=new byte[8192];int n;while((n=in.read(b))>0)out.write(b,0,n);
        }
    }
    public synchronized JSONObject event(String kind,Object... fields) throws Exception {
        if(closed)throw new IOException("Session closed");
        if(bytes>LIMIT || directory.getUsableSpace()<32L*1024*1024)throw new IOException("Log capacity / free storage limit reached");
        JSONObject o=new JSONObject();
        o.put("schema",1);o.put("session_id",id);o.put("event_id",++index);
        o.put("wall_time_ms",System.currentTimeMillis());o.put("elapsed_ns",SystemClock.elapsedRealtimeNanos());
        o.put("kind",kind);
        for(int i=0;i+1<fields.length;i+=2)o.put(fields[i].toString(),fields[i+1]);
        byte[] data=(o.toString()+"\n").getBytes(StandardCharsets.UTF_8);
        stream.write(data);stream.flush();bytes+=data.length;
        // Force durable checkpoints; crashes may still truncate the final line.
        if(index%25==0 || kind.equals("marker") || kind.equals("session_end") || kind.startsWith("recovery_") || kind.equals("request_timeout") || kind.startsWith("deep_probe_") || kind.equals("deep_negative_response") || kind.equals("deep_request_timeout"))stream.getFD().sync();
        return o;
    }
    public synchronized long size() {return bytes;}
    /** Close to the per-file limit: the caller rolls over to a new session file. */
    public synchronized boolean full() {return bytes > LIMIT - 1024L * 1024;}
    /** Phone storage low: the caller stops saving before the hard 32 MB floor in event(). */
    public boolean lowSpace() {return directory.getUsableSpace() < 64L * 1024 * 1024;}
    public synchronized void close() throws IOException {
        if(!closed) {closed=true;try{stream.flush();stream.getFD().sync();}finally{stream.close();}}
    }
    public static File[] sessions(Context c) {
        File[] files=new File(c.getFilesDir(),"sessions").listFiles(File::isDirectory);
        if(files==null)return new File[0];
        Arrays.sort(files,(a,b)->b.getName().compareTo(a.getName()));return files;
    }
    public static final class Summary {
        public File directory;
        public String target="",status="未发现目标广播",lastState="";
        public int values,advertisements,connects,errors,malformedLines;
        public boolean ended,selfTest,ready;
        public long start,end;
        public String label() {
            String time=start==0?directory.getName():new SimpleDateFormat("MM-dd HH:mm:ss",Locale.ROOT).format(new Date(start));
            return time+" · "+status;
        }
    }
    public static Summary summarize(File directory) throws Exception {
        Summary s=new Summary();s.directory=directory;
        File meta=new File(directory,"metadata.json");
        if(meta.isFile()) {
            String raw=new String(java.nio.file.Files.readAllBytes(meta.toPath()),StandardCharsets.UTF_8);
            s.target=new JSONObject(raw).optString("target");s.selfTest=s.target.equals("OFFLINE_SELF_TEST");
        }
        try(BufferedReader in=new BufferedReader(new InputStreamReader(new FileInputStream(new File(directory,"events.jsonl")),StandardCharsets.UTF_8))) {
            String line;
            while((line=in.readLine())!=null) {
                JSONObject o;try{o=new JSONObject(line);}catch(Exception bad){s.malformedLines++;continue;}
                long time=o.optLong("wall_time_ms");if(s.start==0)s.start=time;s.end=time;
                String kind=o.optString("kind");
                if(kind.equals("self_test"))s.selfTest=true;
                if(kind.equals("vehicle_value"))s.values++;
                if(kind.equals("advertisement"))s.advertisements++;
                if(kind.equals("connection_state") && o.optInt("state")==2 && o.optInt("status")==0)s.connects++;
                if(kind.equals("descriptor_write_result") && o.optInt("status")==0)s.ready=true;
                if(kind.equals("state"))s.lastState=o.optString("state");
                if(kind.equals("session_end") || kind.startsWith("recovery_") || kind.equals("request_timeout"))s.ended=true;
                if(kind.equals("parse_error") || kind.equals("exception") || kind.contains("timeout") || kind.equals("scan_failed"))s.errors++;
            }
        }
        s.status=s.values>0?"车况已验证 · "+s.values+" 条":s.ready?"仅 BLE 就绪 · 无车况":s.advertisements>0?"已发现 · 未就绪":"未发现目标广播";
        return s;
    }
    public static String knownPeer(Context c,String target) {
        // Migration: only learn from a successful notification subscription in
        // this app's own existing logs; never from an arbitrary nearby device.
        for(File dir:sessions(c))try {
            File meta=new File(dir,"metadata.json");
            JSONObject m=new JSONObject(new String(java.nio.file.Files.readAllBytes(meta.toPath()),StandardCharsets.UTF_8));
            if(!target.equals(m.optString("target")))continue;
            String address="",confirmed="";
            try(BufferedReader in=new BufferedReader(new InputStreamReader(new FileInputStream(new File(dir,"events.jsonl")),StandardCharsets.UTF_8))) {
                String line;while((line=in.readLine())!=null)try {
                    JSONObject o=new JSONObject(line);
                    if(o.optString("kind").equals("connect_start"))address=o.optString("address");
                    if(o.optString("kind").equals("descriptor_write_result") && o.optInt("status",-1)==0)confirmed=address;
                }catch(Exception ignored){}
            }
            if(!confirmed.isEmpty())return confirmed.toUpperCase(Locale.ROOT);
        }catch(Exception ignored){}
        return "";
    }
    /** Snapshot lengths avoid an ever-growing ZIP while live collection continues. */
    public static void export(Context c,File session,OutputStream output) throws Exception {
        File root=new File(c.getFilesDir(),"sessions").getCanonicalFile();
        if(!session.getCanonicalFile().getParentFile().equals(root))throw new IOException("Invalid session");
        File[] files=session.listFiles(File::isFile);
        if(files==null)throw new IOException("Session missing");
        Map<File,Long> snapshots=new LinkedHashMap<>();
        for(File f:files)snapshots.put(f,f.length());
        try(ZipOutputStream z=new ZipOutputStream(output)) {
            byte[] buffer=new byte[32768];
            for(Map.Entry<File,Long> e:snapshots.entrySet()) {
                z.putNextEntry(new ZipEntry(session.getName()+"/"+e.getKey().getName()));
                try(InputStream in=new FileInputStream(e.getKey())) {
                    long remaining=e.getValue();int n;
                    while(remaining>0 && (n=in.read(buffer,0,(int)Math.min(buffer.length,remaining)))>0) {z.write(buffer,0,n);remaining-=n;}
                }
                z.closeEntry();
            }
            try {
                File events=new File(session,"events.jsonl");
                JSONObject report=CaptureReport.analyze(events,snapshots.get(events));
                z.putNextEntry(new ZipEntry("capture_summary.json"));z.write(report.toString(2).getBytes(StandardCharsets.UTF_8));z.closeEntry();
                z.putNextEntry(new ZipEntry("采集摘要.txt"));z.write(CaptureReport.text(report).getBytes(StandardCharsets.UTF_8));z.closeEntry();
            } catch(Exception reportError) {
                z.putNextEntry(new ZipEntry("summary_error.txt"));z.write(reportError.toString().getBytes(StandardCharsets.UTF_8));z.closeEntry();
            }
            File crash=new File(c.getFilesDir(),"last_crash.txt");
            if(crash.isFile()) {
                z.putNextEntry(new ZipEntry("last_crash.txt"));
                try(InputStream in=new FileInputStream(crash)) {int n;while((n=in.read(buffer))>0)z.write(buffer,0,n);}
                z.closeEntry();
            }
            z.putNextEntry(new ZipEntry("README.txt"));
            z.write(("GTI 副仪表 0.8.1\n本 ZIP 记录本 App 的 BLE 通信，不是系统 HCI 抓包。\n"+
                "wall_time_ms 为手机时间，elapsed_ns 为单调时钟。rx_raw 优先保留原始字节；frame 为解析结果。\n"+
                "采集中导出为文件长度快照，最后一行可能不完整；停止后再次导出可获得完整尾部。\n"+
                "可能包含设备地址、VIN 或设备输出的其他信息，请按需分享。\n").getBytes(StandardCharsets.UTF_8));
            z.closeEntry();
        }
    }
}
