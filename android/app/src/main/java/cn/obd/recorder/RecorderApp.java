package cn.obd.recorder;

import android.app.Application;
import android.app.ActivityManager;
import android.app.ApplicationExitInfo;
import org.json.*;
import java.io.*;

public final class RecorderApp extends Application {
    @Override public void onCreate() {
        super.onCreate();
        saveExitHistory();
        Thread.UncaughtExceptionHandler previous=Thread.getDefaultUncaughtExceptionHandler();
        Thread.setDefaultUncaughtExceptionHandler((thread,error)-> {
            try(FileOutputStream out=new FileOutputStream(new File(getFilesDir(),"last_crash.txt"))) {
                PrintWriter writer=new PrintWriter(out);
                writer.println("wall_time_ms="+System.currentTimeMillis()+" thread="+thread.getName());
                error.printStackTrace(writer);writer.flush();out.getFD().sync();
            } catch(Exception ignored) {}
            if(previous!=null)previous.uncaughtException(thread,error);
            else {android.os.Process.killProcess(android.os.Process.myPid());System.exit(10);}
        });
    }
    private void saveExitHistory() {
        try {
            JSONArray rows=new JSONArray();
            for(ApplicationExitInfo info:getSystemService(ActivityManager.class).getHistoricalProcessExitReasons(getPackageName(),0,16)) {
                JSONObject row=new JSONObject();row.put("timestamp_ms",info.getTimestamp());row.put("reason",info.getReason());
                row.put("status",info.getStatus());row.put("description",info.getDescription());
                row.put("importance",info.getImportance());rows.put(row);
            }
            File temp=new File(getFilesDir(),"process_exits.tmp"),dest=new File(getFilesDir(),"process_exits.json");
            try(FileOutputStream out=new FileOutputStream(temp)){out.write(rows.toString(2).getBytes("UTF-8"));out.getFD().sync();}
            if(!temp.renameTo(dest))temp.delete();
        }catch(Exception ignored){}
    }
}
