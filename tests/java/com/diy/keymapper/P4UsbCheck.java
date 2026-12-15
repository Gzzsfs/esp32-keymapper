package com.diy.keymapper;
import java.io.*;
import java.util.HashSet;

public class P4UsbCheck {
    static void check(boolean ok, String reason) { if (!ok) throw new AssertionError(reason); }
    public static void main(String[] args) throws Exception {
        BufferedReader in = new BufferedReader(new InputStreamReader(System.in));
        String line, want=BoardId.of("001122334455");
        int n=0;
        HashSet<String> pairs=new HashSet<>();
        while ((line=in.readLine())!=null) {
            String[] fields=line.split("\t");
            int v=Integer.parseInt(fields[0]), p=Integer.parseInt(fields[1]), ios=Integer.parseInt(fields[4]);
            String name=fields[2], serial=fields[3];
            byte[] info=new byte[24];
            for(int i=0;i<24;i++) info[i]=(byte)Integer.parseInt(fields[5].substring(i*2,i*2+2),16);
            int mode=BoardId.candidate(v,p,name,2-ios,true,ios==0);
            pairs.add(v+":"+p+":"+ios);
            check(mode==ios && BoardId.p4Name(name),"P4 candidate");
            check(want.equals(BoardId.verified(info,24,v,p,name,serial,mode)),"P4 identity");
            check(BoardId.verified(info,24,v,p,name,serial,1-mode)==null,"wrong mode");
            check(BoardId.verified(info,23,v,p,name,serial,mode)==null,"short response");
            check(BoardId.verified(info,24,v,p,name,"112233445566",mode)==null,"wrong MAC");
            check(BoardId.candidate(v,p,name,2-ios,false,false)<0,"missing HID");
            info[6]=2;
            check(BoardId.verified(info,24,v,p,name,serial,mode)==null,"wrong board");
            check(want.equals(BoardId.verified(info,24,v,p,"HYA0011",serial,mode)),"S3-B regression");
            n++;
        }
        // 固件庫 2026-12-14 的 P4：三個介面（觸控、鼠標鍵盤、APP），不認得 0x4E
        check(BoardId.candidate(0x303A,0x4010,"Input Bridge P4",3,true,true)==0,"old P4 with three interfaces");
        check(BoardId.candidate(0x303A,0x4010,"Input Bridge P4",3,true,false)<0,"old P4 without vendor");
        check(BoardId.candidate(0x303A,0x4010,"HYA0011 P4",3,true,true)<0,"random name with three interfaces");
        check(BoardId.candidate(0x222A,1,"Input Bridge P4",3,true,true)<0,"other VID with three interfaces");
        check(BoardId.candidate(0x303A,0x4015,"Input Bridge P4",3,true,true)<0,"iOS with three interfaces");
        check(n==pairs.size()*64 && pairs.size()>=102,"coverage");
        check(BoardId.candidate(0x303A,0x4016,"P4 Key Setup",2,true,true)<0,"NCM");
        check(BoardId.candidate(0x303A,0x1001,"Input Bridge P4",2,true,true)<0,"ROM");
        check(BoardId.candidate(0x222A,1,"Unknown P4",2,true,true)<0,"unrelated device");
        check(BoardId.verified(null,-1,0x303A,0x4010,"HYA0011 P4","001122334455",0)==null,"random legacy bypass");
        check(want.equals(BoardId.verified(null,-1,0x303A,0x4010,"Input Bridge P4","001122334455",0)),"legacy");
        System.out.println("P4 USB C → Android OK: "+n+" cases, "+pairs.size()+" mode-specific pairs");
    }
}
