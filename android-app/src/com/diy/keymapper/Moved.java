package com.diy.keymapper;

import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.Base64;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.Map;
import java.util.Set;

/**
 * 換包名時搬的資料：把幾份 SharedPreferences 排成文字，一行一項「檔名 鍵 型別 值」，鍵和值用 Base64，最後一行 END。
 * 不用 Android 的類別，tests/java 在電腦上測。
 */
final class Moved {
    private static final String END = "END";

    private Moved() {}

    static String pack(Map<String, Map<String, ?>> all) {
        StringBuilder s = new StringBuilder();
        for (Map.Entry<String, Map<String, ?>> f : all.entrySet()) for (Map.Entry<String, ?> e : f.getValue().entrySet()) {
            Object v = e.getValue();
            String type, text;
            if (v instanceof String) { type = "s"; text = b64((String) v); }
            else if (v instanceof Boolean) { type = "b"; text = b64(v.toString()); }
            else if (v instanceof Integer) { type = "i"; text = b64(v.toString()); }
            else if (v instanceof Long) { type = "l"; text = b64(v.toString()); }
            else if (v instanceof Float) { type = "f"; text = b64(v.toString()); }
            else if (v instanceof Set) {
                type = "t";
                StringBuilder t = new StringBuilder();
                for (Object x : (Set<?>) v) t.append(b64((String) x)).append(',');
                text = t.length() == 0 ? "," : t.toString();
            } else continue;
            s.append(f.getKey()).append(' ').append(b64(e.getKey())).append(' ').append(type).append(' ').append(text).append('\n');
        }
        return s.append(END).append('\n').toString();
    }

    /** 沒傳完或格式不對就丟 IOException，不會回傳一半的資料。 */
    static Map<String, Map<String, Object>> unpack(String s) throws IOException {
        Map<String, Map<String, Object>> all = new LinkedHashMap<>();
        if (!s.endsWith(END + "\n")) throw new IOException("資料不完整");
        try {
            for (String line : s.split("\n")) {
                if (line.equals(END)) return all;
                String[] p = line.split(" ", -1);
                if (p.length != 4) throw new IOException("資料格式不對");
                Object v;
                switch (p[2]) {
                    case "s": v = text(p[3]); break;
                    case "b": v = Boolean.valueOf(text(p[3])); break;
                    case "i": v = Integer.valueOf(text(p[3])); break;
                    case "l": v = Long.valueOf(text(p[3])); break;
                    case "f": v = Float.valueOf(text(p[3])); break;
                    case "t": {
                        Set<String> t = new HashSet<>();
                        if (!p[3].equals(",")) for (String x : p[3].substring(0, p[3].length() - 1).split(",", -1)) t.add(text(x));
                        v = t;
                        break;
                    }
                    default: throw new IOException("資料格式不對");
                }
                all.computeIfAbsent(p[0], k -> new LinkedHashMap<>()).put(text(p[1]), v);
            }
        } catch (IllegalArgumentException | StringIndexOutOfBoundsException e) { throw new IOException("資料格式不對", e); }
        throw new IOException("資料不完整");
    }

    private static String b64(String s) { return Base64.getEncoder().encodeToString(s.getBytes(StandardCharsets.UTF_8)); }
    private static String text(String s) { return new String(Base64.getDecoder().decode(s), StandardCharsets.UTF_8); }
}
