package cn.obd.recorder;
import java.util.*;
/** Keep three baseline requests in every four slots; optional values are slow.
 * Each GATT epoch revalidates capabilities; two misses suppress one optional PID.
 */
public final class SamplingPlan {
    private int[] selected=new int[0];
    private final long[] masks=new long[3];
    private final boolean[] known=new boolean[3];
    private final int[] tries=new int[3],misses=new int[256];
    private int slot,baseCursor,extraCursor,baselineValues;
    public void configure(int[] pids){
        TreeSet<Integer> clean=new TreeSet<>();
        if(pids!=null)for(int p:pids){if(!PidCatalog.allowed(p)||PidCatalog.capability(p))throw new IllegalArgumentException("Unobserved PID");if(!PidCatalog.baseline(p))clean.add(p);}
        selected=new int[clean.size()];int i=0;for(int p:clean)selected[i++]=p;linkReset();
    }
    public int[] selected(){return selected.clone();}
    public void linkReset(){Arrays.fill(masks,0);Arrays.fill(known,false);Arrays.fill(tries,0);Arrays.fill(misses,0);slot=baseCursor=extraCursor=baselineValues=0;}
    public static boolean support(long bits,int base,int p){int n=p-base;return n>=1&&n<=32&&(bits&(1L<<(32-n)))!=0;}
    public void value(int p,double value){
        if(PidCatalog.baseline(p)){baselineValues++;return;}
        if(PidCatalog.capability(p)){int page=p/32;masks[page]=(long)value;known[page]=true;}
        else misses[p]=0;
    }
    public boolean timeout(int p){if(!PidCatalog.baseline(p)&&!PidCatalog.capability(p))return ++misses[p]>=2;return false;}
    public boolean supported(int p){int page=(p-1)/32;return known[page]&&support(masks[page],page*32,p)&&misses[p]<2;}
    public int next(){
        if(selected.length>0 && baselineValues>=3 && slot++%4==3){
            int maxPage=(selected[selected.length-1]-1)/32;
            for(int page=0;page<=maxPage;page++){
                if(page>0 && (!known[page-1]||!support(masks[page-1],(page-1)*32,page*32)))break;
                if(!known[page]){if(tries[page]<2){tries[page]++;return page*32;}break;}
            }
            for(int i=0;i<selected.length;i++){int p=selected[extraCursor++%selected.length];if(supported(p))return p;}
        }
        return Protocol.PIDS[baseCursor++%Protocol.PIDS.length];
    }
}
