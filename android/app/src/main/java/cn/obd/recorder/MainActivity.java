package cn.obd.recorder;
import android.os.Bundle;
public final class MainActivity extends CompanionActivity {
 @Override public void onCreate(Bundle b){getIntent().putExtra("tab",1);super.onCreate(b);}
}
