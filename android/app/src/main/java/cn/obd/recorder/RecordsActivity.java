package cn.obd.recorder;

import android.Manifest;
import android.app.*;
import android.bluetooth.*;
import android.content.*;
import android.content.pm.PackageManager;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;
import android.os.*;
import android.view.*;
import android.widget.*;
import java.io.*;
import java.util.*;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/** Daily flow: foreground -> permission check -> automatic read-only collection.
 * Diagnostics, PID choices and export are secondary settings, never start modes.
 */
public final class RecordsActivity extends Activity {
    private static final int BG=0xff10191d,CARD=0xff1b282e,TEXT=0xffeff7f5,MUTED=0xffa0b6ba,ACCENT=0xff55dcc7,AMBER=0xffffcc80;
    // Instrumentation-only seam, not exposed through intents, preferences or UI.
    private static boolean offlineTest=false;
    private final Handler ui=new Handler(Looper.getMainLooper());
    private final ExecutorService worker=Executors.newSingleThreadExecutor();
    private TextView headline,detail,links,summary,extra,session;
    private TextView[] values=new TextView[3],ages=new TextView[3];
    private Button contextAction;
    private boolean attempted,requestingPermission,requestingBluetooth,exporting,ending;
    private String uiIssue="",exportSession="";
    private int contextMode;
    @Override public void onCreate(Bundle saved){super.onCreate(saved);if(saved!=null)exportSession=saved.getString("export","");build();}
    private int dp(int n){return Math.round(n*getResources().getDisplayMetrics().density);}
    private LinearLayout column(){LinearLayout v=new LinearLayout(this);v.setOrientation(LinearLayout.VERTICAL);return v;}
    private TextView text(String s,int size,int color){TextView v=new TextView(this);v.setText(s);v.setTextSize(size);v.setTextColor(color);v.setLineSpacing(dp(3),1);return v;}
    private GradientDrawable box(int color){GradientDrawable d=new GradientDrawable();d.setColor(color);d.setCornerRadius(dp(18));return d;}
    private void gap(LinearLayout p,int n){p.addView(new View(this),new LinearLayout.LayoutParams(1,dp(n)));}
    private LinearLayout card(LinearLayout parent){LinearLayout c=column();c.setPadding(dp(20),dp(18),dp(20),dp(18));c.setBackground(box(CARD));parent.addView(c,new LinearLayout.LayoutParams(-1,-2));gap(parent,14);return c;}
    private Button button(String label,Runnable action){Button b=new Button(this);b.setText(label);b.setTextColor(TEXT);b.setTextSize(14);b.setAllCaps(false);b.setBackground(box(CARD));b.setOnClickListener(v->action.run());return b;}
    private void build(){
        LinearLayout root=column();root.setBackgroundColor(BG);root.setPadding(dp(20),dp(12),dp(20),dp(16));
        root.setOnApplyWindowInsetsListener((v,insets)->{android.graphics.Insets i=insets.getInsets(WindowInsets.Type.systemBars()|WindowInsets.Type.displayCutout());v.setPadding(dp(20)+i.left,dp(12)+i.top,dp(20)+i.right,dp(16)+i.bottom);return insets;});
        LinearLayout top=new LinearLayout(this);top.setGravity(Gravity.CENTER_VERTICAL);
        LinearLayout brand=column();TextView title=text("GTI · 行车记录",25,TEXT);title.setTypeface(null,Typeface.BOLD);brand.addView(title);brand.addView(text("OBD 观察站 0.6.2",12,MUTED));top.addView(brand,new LinearLayout.LayoutParams(0,-2,1));
        Button settings=button("设置",this::settings);top.addView(settings,new LinearLayout.LayoutParams(dp(72),dp(45)));root.addView(top);gap(root,22);
        ScrollView scroll=new ScrollView(this);LinearLayout body=column();scroll.addView(body);root.addView(scroll,new LinearLayout.LayoutParams(-1,0,1));
        LinearLayout status=card(body);status.addView(text("自动连接 · 自动记录 · 自动恢复",12,ACCENT));gap(status,13);
        headline=text("正在准备",25,TEXT);headline.setTypeface(null,Typeface.BOLD);status.addView(headline);gap(status,8);
        detail=text("打开后自动开始，无需选择模式。",14,MUTED);status.addView(detail);gap(status,16);links=text("蓝牙：等待连接  ·  车辆数据：等待",12,MUTED);status.addView(links);
        contextAction=button("重试连接",this::contextAction);contextAction.setVisibility(View.GONE);status.addView(contextAction,new LinearLayout.LayoutParams(-1,dp(48)));
        LinearLayout row=new LinearLayout(this);String[] labels={"转速","车速","水温"},units={"rpm","km/h","°C"};
        for(int i=0;i<3;i++){LinearLayout c=column();c.setPadding(dp(12),dp(16),dp(8),dp(16));c.setBackground(box(CARD));c.addView(text(labels[i],13,MUTED));gap(c,10);values[i]=text("—",27,TEXT);values[i].setTypeface(null,Typeface.BOLD);values[i].setAutoSizeTextTypeUniformWithConfiguration(14,27,1,android.util.TypedValue.COMPLEX_UNIT_SP);values[i].setMaxLines(1);c.addView(values[i],new LinearLayout.LayoutParams(-1,dp(39)));c.addView(text(units[i],12,MUTED));gap(c,8);ages[i]=text("等待数据",11,MUTED);c.addView(ages[i]);LinearLayout.LayoutParams p=new LinearLayout.LayoutParams(0,dp(155),1);if(i>0)p.leftMargin=dp(8);row.addView(c,p);}
        body.addView(row);gap(body,14);LinearLayout recording=card(body);recording.addView(text("采集记录",17,TEXT));gap(recording,10);
        summary=text("连接后开始保存车辆数据。",14,TEXT);recording.addView(summary);gap(recording,8);extra=text("",12,MUTED);recording.addView(extra);
        body.addView(button("指标查看 · 采集配置 · 仪表预览",()->startActivity(new Intent(this,CompanionActivity.class))),new LinearLayout.LayoutParams(-1,dp(52)));
        gap(body,8);body.addView(text("保持此页在前台即可。前台自动保持亮屏；出现停更会自动尝试恢复并保存现场。",13,MUTED));gap(body,12);
        body.addView(text("记录只保存在手机。需要导出或调整指标时，打开右上角设置。",12,MUTED));gap(body,14);session=text("",10,MUTED);body.addView(session);
        setContentView(root);root.requestApplyInsets();refresh();
    }
    private int[] selectedPids(){
        android.content.SharedPreferences prefs=getSharedPreferences("sampling",0);
        Set<String> all=new HashSet<>();for(int p:PidCatalog.OPTIONAL)all.add(Integer.toString(p));
        // User requested one complete collection pass. Migrate once; subsequent
        // explicit selections remain respected, including an empty selection.
        if(prefs.getInt("inventory_revision",0)<1)prefs.edit().putStringSet("optional",all).putInt("inventory_revision",1).commit();
        Set<String> saved=prefs.getStringSet("optional",all);ArrayList<Integer> list=new ArrayList<>();
        for(int p:PidCatalog.OPTIONAL)if(saved.contains(Integer.toString(p)))list.add(p);
        int[] result=new int[list.size()];for(int i=0;i<result.length;i++)result[i]=list.get(i);return result;
    }
    private void autoStart(){
        if(offlineTest||ending||attempted)return;
        if(CaptureService.snapshot.running){attempted=true;return;}
        attempted=true;uiIssue="";
        ArrayList<String> missing=new ArrayList<>();
        for(String p:new String[]{Manifest.permission.BLUETOOTH_SCAN,Manifest.permission.BLUETOOTH_CONNECT})if(checkSelfPermission(p)!=PackageManager.PERMISSION_GRANTED)missing.add(p);
        if(Build.VERSION.SDK_INT>=33&&checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS)!=PackageManager.PERMISSION_GRANTED)missing.add(Manifest.permission.POST_NOTIFICATIONS);
        if(!missing.isEmpty()){requestingPermission=true;requestPermissions(missing.toArray(new String[0]),10);return;}
        startWithPermissions();
    }
    private void startWithPermissions(){
        if(offlineTest||ending)return;
        if(checkSelfPermission(Manifest.permission.BLUETOOTH_SCAN)!=PackageManager.PERMISSION_GRANTED||checkSelfPermission(Manifest.permission.BLUETOOTH_CONNECT)!=PackageManager.PERMISSION_GRANTED){uiIssue="需要允许附近设备权限，才能自动连接。";contextMode=1;refresh();return;}
        BluetoothManager manager=getSystemService(BluetoothManager.class);BluetoothAdapter adapter=manager==null?null:manager.getAdapter();
        if(adapter==null){uiIssue="此手机没有可用的 BLE 适配器。";contextMode=0;refresh();return;}
        if(!adapter.isEnabled()){uiIssue="手机蓝牙未开启，等待允许开启蓝牙。";contextMode=2;requestingBluetooth=true;startActivityForResult(new Intent(BluetoothAdapter.ACTION_REQUEST_ENABLE),11);refresh();return;}
        String target=getPreferences(0).getString("target","GTI-COMPANION");
        try{uiIssue="";startForegroundService(new Intent(this,CaptureService.class).setAction(CaptureService.WATCH).putExtra("target",target).putExtra("read_only",true).putExtra("selected_pids",selectedPids()).putExtra("ui_foreground",true));}
        catch(Exception e){uiIssue="自动采集未启动："+e.getMessage();contextMode=3;refresh();}
    }
    private void send(String action){if(!offlineTest&&CaptureService.instance!=null)startService(new Intent(this,CaptureService.class).setAction(action));}
    private void visibility(boolean visible){if(!offlineTest&&CaptureService.instance!=null)startService(new Intent(this,CaptureService.class).setAction(CaptureService.UI_STATE).putExtra("foreground",visible));}
    private void contextAction(){
        if(offlineTest)return;
        if(!uiIssue.isEmpty()){
            if(contextMode==1)startActivity(new Intent(android.provider.Settings.ACTION_APPLICATION_DETAILS_SETTINGS,Uri.parse("package:"+getPackageName())));
            else {attempted=false;autoStart();}
        } else if(CaptureService.snapshot.running)send(CaptureService.RETRY);
        else {attempted=false;autoStart();}
    }
    private void refresh(){
        CaptureService.Snapshot s=CaptureService.snapshot;long now=SystemClock.elapsedRealtime();
        boolean dataFresh=s.ready&&s.lastVehicle>0&&now-s.lastVehicle<10000;
        if(offlineTest){headline.setText("离线界面检查");detail.setText("不扫描、不连接；以下仅用于验证页面与异常状态。");}
        else if(!uiIssue.isEmpty()){headline.setText("等待手机授权");detail.setText(uiIssue);}
        else if(s.running && s.deepActive){headline.setText("尝试发动机专用数据");detail.setText("正在自动尝试压力、温度候选测量项，约一分钟内结束；随后恢复普通采集，无需操作。");}
        else if(s.running){
            boolean cooling=s.state.contains("冷却");
            headline.setText(dataFresh?"正在记录车况":cooling?"稍后自动重试":s.ready?"等待车辆响应":s.recovering?"正在自动恢复":"正在连接 GTI 仪表");
            detail.setText(dataFresh?"正在自动记录。本次数据保存在手机，异常也会留下日志。":cooling?"连接反复失败，稍作等待后会继续，无需反复操作。":s.ready?"已连接仪表，等待 ESP32 读取车辆数据。":s.recovering?"连接暂时中断，正在自动重连并保留现场。":"正在寻找 GTI-COMPANION；ESP32 独立连接 iCar Pro 2S。");
        }
        else {headline.setText(attempted?s.state:"正在准备连接");detail.setText(attempted?s.detail:"打开后自动开始，连接过程和车辆数据都会保存在本机。");}
        links.setText("蓝牙："+(s.ready?"已连接":"等待连接")+"  ·  车辆数据："+(dataFresh?"持续更新":s.lastVehicle>0?"已停更":"等待"));
        for(int i=0;i<3;i++){long age=Math.max(0,(now-s.valueTimes[i])/1000);boolean empty=Double.isNaN(s.values[i]);boolean stale=!s.ready||age>(i==2?20:8);values[i].setText(empty||stale?"—":String.format(Locale.ROOT,i==0?"%.1f":"%.0f",s.values[i]));ages[i].setText(empty?"等待数据":stale?"已过期 · "+age+"s":age+" 秒前");ages[i].setTextColor(stale&&!empty?AMBER:MUTED);}
        boolean retry=s.running&&!s.deepActive&&(s.recovering||s.ready&&s.lastVehicle>0&&now-s.lastVehicle>15000);
        boolean stopped=!s.running&&!s.session.isEmpty();
        contextAction.setVisibility(retry||stopped||!uiIssue.isEmpty()&&contextMode!=0?View.VISIBLE:View.GONE);
        contextAction.setText(!uiIssue.isEmpty()&&contextMode==1?"打开权限设置":!uiIssue.isEmpty()&&contextMode==2?"开启蓝牙":stopped?"重新开始采集":"重试连接");
        summary.setText("已保存 "+s.validValues+" 条车况  ·  "+String.format(Locale.ROOT,"%.1f KiB",s.size/1024.0)+"\n自动重连 "+s.reconnects+" 次  ·  请求超时 "+s.timeouts+" 次");
        extra.setText(s.running?s.deepStatus+"\n"+s.extraStatus.replace("额外选择 ","后台记录 ").replace(" 项，支持检查后低频采集"," 项扩展车况"):"手机只连接 ESP32；不会占用 OBD 的 BLE 连接。");
        session.setText(s.session.isEmpty()?"接收期间保存记录；手机断开不影响 ESP32 仪表。":"本次记录："+s.session);
    }
    private void settings(){
        String[] items={"ESP32 采集配置","历史记录与导出","诊断详情","系统应用设置","结束本次采集并退出"};
        new AlertDialog.Builder(this).setTitle("记录设置").setItems(items,(d,index)->{
            if(index==0)startActivity(new Intent(this,CompanionActivity.class).putExtra("tab",1));else if(index==1)chooseExport();else if(index==2)diagnostics();
            else if(index==3)startActivity(new Intent(android.provider.Settings.ACTION_APPLICATION_DETAILS_SETTINGS,Uri.parse("package:"+getPackageName())));
            else {ending=true;send(CaptureService.STOP);finish();}
        }).setNegativeButton("关闭",null).show();
    }
    private void chooseMetrics(){
        android.content.SharedPreferences p=getSharedPreferences("companion",0);
        String[] labels=Arrays.copyOfRange(CompanionProtocol.NAMES,10,24);boolean[] selected=new boolean[14];int mask=p.getInt("mask",0xffffff);for(int i=0;i<14;i++)selected[i]=(mask&(1<<(i+10)))!=0;
        new AlertDialog.Builder(this).setTitle("额外采集 · 原仪表十项保留")
          .setMultiChoiceItems(labels,selected,(d,i,v)->selected[i]=v)
          .setPositiveButton("保存并应用",(d,w)->{int bits=1023;for(int i=0;i<14;i++)if(selected[i])bits|=1<<(i+10);p.edit().putInt("mask",bits).putBoolean("pending",true).apply();send(CaptureService.CONFIG);toast("已保存；请在首页查看仪表回读确认。未连接时需连接后再应用。");})
          .setNeutralButton("采样节奏",(d,w)->new AlertDialog.Builder(this).setTitle("总请求上限 · 非单指标刷新率")
            .setItems(new String[]{"保守：1 次/秒","默认：2 次/秒","快速：4 次/秒（待实测）"},(x,i)->{p.edit().putInt("interval",new int[]{1000,500,250}[i]).putBoolean("pending",true).apply();send(CaptureService.CONFIG);}).setNegativeButton("取消",null).show())
          .setNegativeButton("取消",null).show();
    }
    private void diagnostics(){CaptureService.Snapshot s=CaptureService.snapshot;StringBuilder b=new StringBuilder("蓝牙就绪：").append(s.ready).append("\n读取意图：").append(s.readRequested).append("\n恢复中：").append(s.recovering).append("\nRSSI：").append(s.rssi).append(" dBm\n本 App 保存 ESP32 通知与连接事件；完整 OBD 原始通信在板端。\n\n");for(int i=s.events.length-1;i>=Math.max(0,s.events.length-16);i--)b.append(s.events[i]).append("\n");new AlertDialog.Builder(this).setTitle("诊断详情").setMessage(b.toString()).setPositiveButton("关闭",null).show();}
    private void chooseExport(){
        if(exporting){toast("正在导出，请稍候");return;}
        worker.execute(()->{ArrayList<File> files=new ArrayList<>();ArrayList<String> labels=new ArrayList<>();for(File dir:SessionLog.sessions(this))try{SessionLog.Summary s=SessionLog.summarize(dir);if(!s.selfTest){files.add(dir);labels.add(s.label());}}catch(Exception e){files.add(dir);labels.add(dir.getName()+" · 原始日志");}
            ui.post(()->{if(isDestroyed())return;if(files.isEmpty()){toast("还没有已保存的记录");return;}new AlertDialog.Builder(this).setTitle("选择记录导出 ZIP").setItems(labels.toArray(new String[0]),(d,i)->{exportSession=files.get(i).getName();startActivityForResult(new Intent(Intent.ACTION_CREATE_DOCUMENT).setType("application/zip").addCategory(Intent.CATEGORY_OPENABLE).putExtra(Intent.EXTRA_TITLE,"OBD_"+exportSession+".zip"),12);}).setNegativeButton("取消",null).show();});});
    }
    @Override public void onRequestPermissionsResult(int request,String[] permissions,int[] results){super.onRequestPermissionsResult(request,permissions,results);if(request==10){requestingPermission=false;startWithPermissions();}}
    @Override protected void onActivityResult(int request,int result,Intent data){super.onActivityResult(request,result,data);
        if(request==11){requestingBluetooth=false;if(result==RESULT_OK)startWithPermissions();else {uiIssue="蓝牙未开启，等待你允许。";contextMode=2;refresh();}}
        if(request==12&&result==RESULT_OK&&data!=null&&data.getData()!=null){Uri uri=data.getData();File dir=new File(new File(getFilesDir(),"sessions"),exportSession);exporting=true;worker.execute(()->{String message;try{OutputStream stream=getContentResolver().openOutputStream(uri,"wt");if(stream==null)throw new IOException("无法创建文件");SessionLog.export(this,dir,stream);message="ZIP 已导出，原始记录保留。";}catch(Exception e){message="导出失败："+e.getMessage()+"；原始记录仍在。";}final String m=message;ui.post(()->{exporting=false;if(!isDestroyed())toast(m);});});}
    }
    private final Runnable pulse=new Runnable(){@Override public void run(){refresh();ui.postDelayed(this,750);}};
    @Override protected void onResume(){super.onResume();getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);ui.post(pulse);visibility(true);autoStart();}
    @Override protected void onPause(){ui.removeCallbacks(pulse);visibility(false);super.onPause();}
    @Override protected void onStop(){if(!requestingPermission&&!requestingBluetooth&&!isChangingConfigurations())attempted=false;super.onStop();}
    @Override protected void onDestroy(){worker.shutdown();super.onDestroy();}
    @Override public void onSaveInstanceState(Bundle out){out.putString("export",exportSession);super.onSaveInstanceState(out);}
    private void toast(String s){Toast.makeText(this,s,Toast.LENGTH_LONG).show();}
}
