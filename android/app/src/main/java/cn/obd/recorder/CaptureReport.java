package cn.obd.recorder;

import java.io.*;
import java.nio.charset.StandardCharsets;
import java.util.*;
import org.json.*;

/** Derived inventory only. Never supplies or guesses a vehicle measurement. */
public final class CaptureReport {
    private static final class Bounded extends FilterInputStream {
        long left;Bounded(InputStream in,long n){super(in);left=n;}
        public int read()throws IOException{if(left<=0)return -1;int b=in.read();if(b>=0)left--;return b;}
        public int read(byte[] b,int off,int n)throws IOException{if(left<=0)return -1;int k=in.read(b,off,(int)Math.min(left,n));if(k>0)left-=k;return k;}
    }
    private static JSONObject row(int p)throws JSONException{
        return new JSONObject().put("pid",String.format(Locale.ROOT,"%02X",p)).put("label",PidCatalog.label(p))
            .put("write_attempts",0).put("values",0).put("timeouts",0);
    }
    private static void increment(JSONObject o,String k)throws JSONException{o.put(k,o.optInt(k)+1);}
    public static JSONObject analyze(File events,long limit)throws Exception {
        Map<Integer,JSONObject> pids=new LinkedHashMap<>();for(int p:Protocol.PIDS)pids.put(p,row(p));for(int p:PidCatalog.OPTIONAL)pids.put(p,row(p));for(int i=0;i<CompanionProtocol.PIDS.length;i++)pids.put(CompanionProtocol.PIDS[i],row(CompanionProtocol.PIDS[i]).put("label",CompanionProtocol.NAMES[i]));
        JSONObject counts=new JSONObject(),capabilities=new JSONObject(),groups=new JSONObject();
        for(int g:new int[]{1,115,118,134})groups.put(Integer.toString(g),new JSONObject().put("requests",0).put("positive_responses",0).put("candidate_fields",0).put("negative_responses",0).put("verified_on_this_ecu",false));
        JSONArray identities=new JSONArray(),ends=new JSONArray();long start=0,end=0;int malformed=0;
        JSONObject lastHeartbeat=new JSONObject();boolean ended=false,selfTest=false;int latestEpoch=-1;
        try(BufferedReader in=new BufferedReader(new InputStreamReader(new Bounded(new FileInputStream(events),limit),StandardCharsets.UTF_8))){
            String line;while((line=in.readLine())!=null){
                JSONObject e;try{e=new JSONObject(line);}catch(JSONException ex){malformed++;continue;}
                String kind=e.optString("kind");increment(counts,kind);long t=e.optLong("wall_time_ms");if(start==0)start=t;end=t;
                int epoch=e.optInt("connection_epoch",-1);if(epoch>latestEpoch){latestEpoch=epoch;capabilities=new JSONObject();}
                if(kind.equals("self_test"))selfTest=true;
                if(kind.equals("session_end"))ended=true;
                if(kind.equals("heartbeat"))lastHeartbeat=e;
                if(kind.equals("capability_page"))capabilities.put(String.format(Locale.ROOT,"%02X",e.optInt("pid")),e.optString("bitmap"));
                JSONObject r=pids.get(e.optInt("pid",-1));
                if(r!=null){
                    if(kind.equals("tx_attempt"))increment(r,"write_attempts");
                    if(kind.equals("request_timeout"))increment(r,"timeouts");
                    if(kind.equals("vehicle_value")&&e.has("value")){
                        double v=e.getDouble("value");int n=r.optInt("values");increment(r,"values");
                        if(n==0){r.put("first_time_ms",t);r.put("min",v);r.put("max",v);}
                        r.put("min",Math.min(r.getDouble("min"),v));r.put("max",Math.max(r.getDouble("max"),v));
                        r.put("last",v).put("last_time_ms",t).put("unit",e.optString("unit"));
                    }
                }
                if(kind.equals("deep_ecu_identity"))identities.put(e);
                if(kind.equals("deep_probe_end")||kind.equals("deep_probe_interrupted"))ends.put(e);
                if(kind.equals("deep_request")&&e.optString("phase").startsWith("读取测量组 ")){
                    JSONObject g=groups.optJSONObject(e.optString("phase").substring(6).trim());if(g!=null)increment(g,"requests");
                }
                if(kind.equals("deep_kwp_response")){
                    String[] bytes=e.optString("payload_hex").trim().split(" +");
                    if(bytes.length>=2&&bytes[0].equalsIgnoreCase("61"))try{JSONObject g=groups.optJSONObject(Integer.toString(Integer.parseInt(bytes[1],16)));if(g!=null)increment(g,"positive_responses");}catch(NumberFormatException ignored){}
                }
                if(kind.equals("deep_measurement_candidate")){JSONObject g=groups.optJSONObject(Integer.toString(e.optInt("group")));if(g!=null)increment(g,"candidate_fields");}
                if(kind.equals("deep_negative_response")&&e.optInt("service")==0x21){JSONObject g=groups.optJSONObject(Integer.toString(e.optInt("parameter")));if(g!=null){increment(g,"negative_responses");g.put("last_nrc",e.optInt("nrc"));}}
            }
        }
        JSONArray metrics=new JSONArray();for(JSONObject r:pids.values()){r.put("status",r.optInt("values")>0?"observed":r.optInt("write_attempts")>0?"attempted_without_value":"not_attempted");metrics.put(r);}
        return new JSONObject().put("schema",1).put("snapshot_bytes",limit).put("self_test",selfTest).put("start_ms",start).put("end_ms",end)
            .put("session_end_observed",ended).put("malformed_lines",malformed).put("event_counts",counts).put("standard_metrics",metrics)
            .put("latest_connection_capabilities",capabilities).put("deep_groups",groups).put("ecu_identity_responses",identities)
            .put("deep_outcomes",ends).put("last_heartbeat",lastHeartbeat)
            .put("limitations","This app's GATT only, not Android HCI. Unattempted is not unsupported. Deep candidates are unverified. Snapshot can end mid-line. Companion samples are a snapshot stream, not every ECU response; board raw logs remain on ESP32.");
    }
    public static String text(JSONObject r)throws Exception {
        StringBuilder b=new StringBuilder("OBD 采集摘要 0.6.2\n");
        b.append(r.optBoolean("self_test")?"离线模拟测试，不能当成实车证据。\n":"来自本 App 的通信日志。\n");
        b.append("结束事件：").append(r.optBoolean("session_end_observed")).append("；不完整/损坏行：").append(r.optInt("malformed_lines")).append("\n\n标准指标：请求尝试 / 有效值 / 超时；最小～最大值\n");
        JSONArray rows=r.getJSONArray("standard_metrics");int observed=0;
        for(int i=0;i<rows.length();i++){JSONObject x=rows.getJSONObject(i);b.append(x.getString("pid")).append(" ").append(x.getString("label")).append(": ").append(x.getInt("write_attempts")).append(" / ").append(x.getInt("values")).append(" / ").append(x.getInt("timeouts"));
            if(x.getInt("values")>0){observed++;b.append("; ").append(x.getDouble("min")).append(" ～ ").append(x.getDouble("max")).append(" ").append(x.optString("unit"));}else b.append("; ").append(x.optString("status"));b.append('\n');}
        b.append("已取得数值的标准 PID：").append(observed).append(" / ").append(rows.length()).append("\n最新连接能力位：").append(r.getJSONObject("latest_connection_capabilities")).append("\n\nECU 身份原始回复：\n").append(r.getJSONArray("ecu_identity_responses").toString(2));
        b.append("\n\n专用组试读计数（均未完成实车语义确认）：\n").append(r.getJSONObject("deep_groups").toString(2));
        b.append("\n\n专用退出/中断：\n").append(r.getJSONArray("deep_outcomes").toString(2));
        b.append("\n\n最后运行状态（含熄屏、前后台、试读条件）：\n").append(r.getJSONObject("last_heartbeat").toString(2));
        b.append("\n\n事件计数：\n").append(r.getJSONObject("event_counts").toString(2));
        b.append("\n\n未尝试不等于不支持；请求尝试不等于车辆收到。\n万车宝历史专用读数仅为候选；新版 ESP32 同步记录不包含每次 OBD 原始响应。\n保留 events.jsonl 用于核对原始收发；本包不是系统 HCI 日志。\n");return b.toString();
    }
    private CaptureReport(){}
}
