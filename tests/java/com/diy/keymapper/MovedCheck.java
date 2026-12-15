package com.diy.keymapper;

import java.io.IOException;
import java.util.*;

/** 換包名搬資料：每種型別都要原樣回來，少一截或被改壞的要整份拒絕。 */
public final class MovedCheck {
    public static void main(String[] a) throws IOException {
        Map<String, Object> p = new LinkedHashMap<>();
        p.put("list", "[{\"name\":\"我的遊戲 🎮\\n第二行\"}]");
        p.put("空 鍵", "");
        p.put("opaque", true);
        p.put("selected", -3);
        p.put("at", 1L << 40);
        p.put("bubbleAlpha", .15f);
        p.put("set", new HashSet<>(Arrays.asList("甲", "", "b,c d")));
        p.put("none", new HashSet<String>());
        Map<String, Map<String, ?>> all = new LinkedHashMap<>();
        all.put("profiles", p);
        all.put("hand", new HashMap<String, Object>());
        String s = Moved.pack(all);
        Map<String, Map<String, Object>> b = Moved.unpack(s);
        if (!p.equals(b.get("profiles"))) throw new AssertionError(b);
        if (b.size() != 1) throw new AssertionError("空的檔案不用搬");
        if (!Moved.unpack(Moved.pack(new HashMap<>())).isEmpty()) throw new AssertionError();
        for (int i = 0; i < s.length(); i++) bad(s.substring(0, i));
        bad(s.replace(" b ", " z "));
        bad(s.replace(" i ", " f,"));
        bad("profiles a s\nEND\n");
        System.out.println("moved checks ok");
    }

    private static void bad(String s) {
        try { Moved.unpack(s); } catch (IOException e) { return; }
        throw new AssertionError("應該拒絕：" + s);
    }
}
