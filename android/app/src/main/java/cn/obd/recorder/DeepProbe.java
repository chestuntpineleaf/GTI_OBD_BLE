package cn.obd.recorder;

import java.util.*;

/** Bounded, engine-only TP2.0 measuring-block experiment; never a generic console.
 * Adapter configuration bytes are from capture messages 1,31..69. No 31 B8 routine,
 * security access, coding, DTC clearing, reset, or persistent periodic keepalive. */
public final class DeepProbe implements DeepWire.Listener {
    public interface Host {void log(String kind,Object... fields);void done(String result,boolean cleanupConfirmed);}
    public static final int[] GROUPS={1,115,118,134,115,134,115};
    private enum Kind{CONFIG,OPEN,PARAM,SESSION,IDENT,BLOCK,CLOSE,OFF}
    private static final class Step {
        final String name;final byte[] inner;final Kind kind;final int parameter;
        Step(String name,String hex,Kind kind){this(name,Protocol.unhex(hex),kind,0);}
        Step(String name,byte[] inner,Kind kind,int p){this.name=name;this.inner=inner;this.kind=kind;parameter=p;}
    }
    private final Host host;private final ArrayDeque<Step> queue=new ArrayDeque<>();
    private final DeepWire.Decoder decoder=new DeepWire.Decoder(true,this);
    private final DeepWire.TpAssembler assembler=new DeepWire.TpAssembler();
    private final Protocol.Decoder legacy=new Protocol.Decoder(0x55,new Protocol.Listener(){
        public void frame(Protocol.Frame f){
            host.log("deep_adapter_mode_reply","sequence",f.sequence,"checksum_ok",f.valid,"body_hex",Protocol.hex(f.body));
            if(!f.valid||f.type!=0x60||f.sequence!=(mode==1?0xe0:0xe1)||!Arrays.equals(f.body,Protocol.unhex("0B 60 01 01")))return;
            if(mode==1){mode=2;settleUntil=clock+10000;host.log("deep_adapter_mode_ready","settle_ms",10000);}
            else if(mode==4)finish(adapterOffConfirmed);
        }
        public void debug(byte[] b){host.log("deep_adapter_debug","hex",Protocol.hex(b));}
        public void error(String s,byte[] b){host.log("deep_adapter_parse_error","reason",s,"hex",Protocol.hex(b));}
    });
    private int mode;private boolean legacySent,adapterOffConfirmed;private long settleUntil;
    private Step pending;private int sequence=1,pendingSequence,acks,txSeq;
    private long started,deadline,nextSend,clock;private boolean active,closing,channel;
    private int successfulBlocks;private String result="completed";
    public DeepProbe(Host host){this.host=host;}
    public boolean active(){return active;}
    public String phase(){return pending==null?(closing?"退出专用通道":"准备专用读取"):pending.name;}
    public void start(long now,boolean cleanupOnly){
        if(active)throw new IllegalStateException("already probing");
        active=true;closing=false;channel=false;pending=null;queue.clear();decoder.reset();assembler.reset();
        started=clock=now;nextSend=now;sequence=1;txSeq=0;successfulBlocks=0;result="completed";mode=1;legacySent=false;adapterOffConfirmed=false;legacy.reset();
        host.log("deep_probe_start","cleanup_only",cleanupOnly,"max_ms",45000,"scope","engine_01_only","groups","1,115,118,134");
        if(cleanupOnly){mode=3;abort("previous_probe_interrupted",now);return;}
        cfg("适配器通道准备","60 06 00");
        cfg("CAN 配置 1","60 05 07 01");cfg("CAN 配置 2","60 01 00 8C 31");
        cfg("CAN 配置 3","60 02 01 04 03 12 00 08");cfg("接收建链回复","60 08 01 02 01 07 FF");
        cfg("CAN 配置 4","61 06 01");cfg("建链超时配置","60 03 00 32 03 E8 00 37 00 05");
        queue.add(new Step("发动机 TP2.0 建链",can(0x200,Protocol.unhex("01 C0 00 10 00 03 01"),1),Kind.OPEN,0));
    }
    private void cfg(String name,String hex){queue.add(new Step(name,hex,Kind.CONFIG));}
    /** Returns a complete wire frame. Caller must serialize <=20-byte ATT fragments. */
    public byte[] next(long now){
        clock=now;if(!active)return null;decoder.expire(now);
        if(mode==1||mode==4){
            legacy.expire(now);
            if(!legacySent){legacySent=true;deadline=now+3000;byte[] wire=Protocol.adapterDiagnostic(mode==1?0xe0:0xe1,mode==1);
                host.log("deep_adapter_mode_request","action",mode==1?"startDiag":"stopDiag","wire_hex",Protocol.hex(wire));return wire;}
            if(now>=deadline){if(mode==4){finish(false);return null;}abort("adapter_start_timeout",now);}
            else return null;
        }
        if(mode==2){if(now<settleUntil)return null;mode=3;}
        if(!closing&&now-started>=45000)abort("probe_total_timeout",now);
        if(pending!=null&&now>=deadline){
            host.log("deep_request_timeout","phase",pending.name,"sequence",pendingSequence);
            if(closing){Kind k=pending.kind;pending=null;if(k==Kind.OFF){stopAdapter(false);return null;}}
            else {abort("request_timeout:"+pending.name,now);}
        }
        if(pending!=null||now<nextSend)return null;
        if(queue.isEmpty()){if(!closing){abort("completed",now);}else{finish(false);return null;}}
        pending=queue.removeFirst();pendingSequence=(sequence++)&65535;acks=0;deadline=now+(closing?1200:4000);nextSend=now+100;
        byte[] wire=DeepWire.packet(pendingSequence,pending.inner);
        host.log("deep_request","phase",pending.name,"sequence",pendingSequence,"inner_hex",Protocol.hex(pending.inner),"wire_hex",Protocol.hex(wire));return wire;
    }
    public void receive(byte[] data,long now){clock=now;if(mode==1||mode==4)legacy.feed(data,now);else if(mode==3)decoder.feed(data,now);else host.log("deep_settle_rx","hex",Protocol.hex(data));}
    @Override public void error(String reason,byte[] bytes){host.log("deep_parse_error","reason",reason,"hex",Protocol.hex(bytes));if(active&&!closing)abort(reason,clock);}
    @Override public void frame(DeepWire.Frame f){
        host.log("deep_frame","sequence",f.sequence,"body_hex",Protocol.hex(f.body),"wire_hex",Protocol.hex(f.wire));
        if(!active||pending==null||f.sequence!=pendingSequence){host.log("deep_unmatched","sequence",f.sequence);return;}
        byte[] b=f.body;
        if(Arrays.equals(b,Protocol.unhex("00 00 02 00 00"))){
            acks++;if(acks>=2&&(pending.kind==Kind.CONFIG||pending.kind==Kind.OFF)){
                if(pending.kind==Kind.OFF)stopAdapter(true);else complete();
            }return;
        }
        if(b.length>0&&b[0]==0){host.log("deep_adapter_rejected","body_hex",Protocol.hex(b));if(closing)stopAdapter(false);else abort("adapter_rejected",clock);return;}
        if(pending.kind==Kind.CLOSE){complete();return;}
        try {
            for(DeepWire.Can c:DeepWire.canFrames(b)){
                host.log("deep_can","can_id",String.format(Locale.ROOT,"%03X",c.id),"hex",Protocol.hex(c.data));
                byte[] d=c.data;
                if(pending==null)break;
                if(pending.kind==Kind.OPEN){
                    if(c.id!=0x201)continue;
                    // These negotiated IDs are confirmed on this user's engine. A changed
                    // allocation is recorded for review, never treated as a different ECU.
                    if(!Arrays.equals(d,Protocol.unhex("00 D0 00 03 40 07 01")))throw new IllegalArgumentException("unexpected engine channel allocation");
                    channel=true;complete();cfg("发动机接收过滤","60 08 01 03 00 07 FF");
                    cfg("发动机响应时限","60 03 00 32 0D AC 00 37 00 05");
                    queue.add(new Step("TP2.0 参数协商",can(0x740,Protocol.unhex("A0 0F 8A FF 32 FF"),1),Kind.PARAM,0));
                }else if(pending.kind==Kind.PARAM){
                    if(c.id!=0x300)continue;
                    if(d.length!=6||(d[0]&255)!=0xa1)throw new IllegalArgumentException("TP parameter reply");
                    complete();cfg("TP2.0 帧处理配置","60 05 09 01");cfg("开启本次接收","60 06 FF");
                    // 6004 periodic A3 configuration deliberately omitted: no keepalive
                    // remains running in the adapter if Android is killed.
                    queue.add(kwp(0x10,0x89,Kind.SESSION));
                }else if(c.id==0x300){
                    if(d.length==1&&(d[0]&255)==0xa8)throw new IllegalArgumentException("ECU closed TP channel");
                    byte[] payload=assembler.accept(d);if(payload!=null)handleKwp(payload);
                }
            }
        }catch(IllegalArgumentException ex){host.log("deep_transport_error","reason",ex.getMessage());abort(ex.getMessage(),clock);}
    }
    private Step kwp(int service,int parameter,Kind kind){
        boolean allowed=service==0x10&&parameter==0x89||service==0x1a&&(parameter==0x9b||parameter==0x91)
            ||service==0x21&&(parameter==1||parameter==115||parameter==118||parameter==134);
        if(!allowed)throw new IllegalArgumentException("KWP request not allowed");
        byte[] data={(byte)(0x10|(txSeq++&15)),0,2,(byte)service,(byte)parameter};
        return new Step(service==0x21?"读取测量组 "+parameter:service==0x1a?"读取 ECU 身份":"进入普通诊断会话",can(0x740,data,255),kind,parameter);
    }
    private static byte[] can(int id,byte[] payload,int count){
        if((id!=0x200&&id!=0x740)||payload.length<1||payload.length>8)throw new IllegalArgumentException("engine-only CAN bounds");
        byte[] inner=new byte[payload.length+8];inner[0]=0x61;inner[1]=4;DeepWire.put16(inner,2,payload.length+3);
        inner[4]=(byte)payload.length;DeepWire.put16(inner,5,id);System.arraycopy(payload,0,inner,7,payload.length);inner[inner.length-1]=(byte)count;return inner;
    }
    private int groupCursor,identCursor;
    private void handleKwp(byte[] p){
        host.log("deep_kwp_response","phase",pending.name,"payload_hex",Protocol.hex(p),"ascii",Protocol.ascii(p));
        int req=pending.kind==Kind.SESSION?0x10:pending.kind==Kind.IDENT?0x1a:0x21;
        if(p.length>=3&&(p[0]&255)==0x7f){
            if((p[1]&255)!=req){abort("mismatched_negative_response",clock);return;}
            int nrc=p[2]&255;host.log("deep_negative_response","service",req,"parameter",pending.parameter,"nrc",nrc);
            if(nrc==0x78)return; // fixed deadline; no indefinite response-pending loop
            if(nrc==0x33||nrc==0x35||nrc==0x36||nrc==0x37){abort("security_access_required",clock);return;}
            if(pending.kind==Kind.SESSION){abort("diagnostic_session_rejected",clock);return;}
        }else{
            if(p.length<2||(p[0]&255)!=req+0x40||(p[1]&255)!=pending.parameter){abort("unexpected_KWP_response",clock);return;}
            if(pending.kind==Kind.IDENT)host.log("deep_ecu_identity","option",pending.parameter,"raw_hex",Protocol.hex(p),"ascii",Protocol.ascii(Arrays.copyOfRange(p,2,p.length)));
            if(pending.kind==Kind.BLOCK){
                if(p.length<=2||(p.length-2)%3!=0){host.log("deep_block_unknown_layout","group",pending.parameter,"raw_hex",Protocol.hex(p));}
                else {successfulBlocks++;fields(pending.parameter,Arrays.copyOfRange(p,2,p.length));}
            }
        }
        Kind kind=pending.kind;complete();
        if(kind==Kind.SESSION){identCursor=0;groupCursor=0;queue.add(kwp(0x1a,0x9b,Kind.IDENT));}
        else if(kind==Kind.IDENT&&identCursor++==0)queue.add(kwp(0x1a,0x91,Kind.IDENT));
        else if(groupCursor<GROUPS.length)queue.add(kwp(0x21,GROUPS[groupCursor++],Kind.BLOCK));
        else abort("completed",clock);
    }
    private void fields(int group,byte[] data){
        for(int i=0;i<data.length;i+=3){int formula=data[i]&255,a=data[i+1]&255,b=data[i+2]&255;
            Double value=null;if(formula==1)value=a*b*0.2;else if(formula==5)value=a*(b-100)*0.1;else if(formula==18)value=a*b*0.04;
            String unit=formula==1?"rpm":formula==5?"degC":formula==18?"mbar":"unknown";
            String expected=group==115&&i==9?"boost_actual":group==115&&i==6?"boost_requested":group==118&&i==9?"pressure_before_throttle":group==134&&i==0?"oil_temperature":"unassigned";
            String candidate=expected.equals("oil_temperature")?formula==5?expected:"unassigned":formula==18?expected:"unassigned";
            host.log("deep_measurement_candidate","group",group,"field",i/3+1,"formula",formula,"a",a,"b",b,"value",value,"unit",unit,"expected_metric",expected,"candidate",candidate,"verified_on_this_ecu",false);
        }
    }
    private void complete(){pending=null;nextSend=Math.max(nextSend,clock+40);}
    public void abort(String reason,long now){
        if(!active||closing)return;closing=true;mode=3;result=reason;queue.clear();pending=null;clock=now;nextSend=now;
        host.log("deep_probe_finishing","reason",reason,"successful_blocks",successfulBlocks);
        if(channel)queue.add(new Step("关闭本次 TP2.0 通道",can(0x740,Protocol.unhex("A8"),0),Kind.CLOSE,0));
        queue.add(new Step("结束适配器专用接收","60 06 00",Kind.OFF));
    }
    private void stopAdapter(boolean confirmed){adapterOffConfirmed=confirmed;pending=null;queue.clear();mode=4;legacySent=false;legacy.reset();host.log("deep_restoring_standard_mode","adapter_off_confirmed",confirmed);}
    private void finish(boolean clean){active=false;pending=null;queue.clear();host.log("deep_probe_end","result",result,"successful_blocks",successfulBlocks,"cleanup_confirmed",clean);host.done(result,clean);}
    public void disconnected(){if(active){active=false;pending=null;queue.clear();host.log("deep_probe_interrupted","reason","BLE disconnected");}}
}
