package com.diy.keymapper;
public class Dump {
    private static void check(boolean ok) { if (!ok) throw new AssertionError(); }
    public static void main(String[] a) throws Exception {
        Profile p = Profile.defaults("t");
        // 選鍵分組要剛好涵蓋全部按鍵，不漏不重
        java.util.List<Integer> all = new java.util.ArrayList<>();
        for (int[] g : Keys.GROUPS.values()) for (int c : g) all.add(c);
        check(all.size() == Keys.ALL.size() && new java.util.HashSet<>(all).equals(Keys.ALL.keySet()));
        // 重複綁定
        Profile u = Profile.defaults("u");
        u.nodes.add(new Profile.Node(1, 0xE1, .5f, .5f));
        check(u.uses(0xE1).size() == 1 && u.uses(0x1A).size() == 1 && u.uses(0).isEmpty());
        u.sprintOn = true;
        check(u.uses(0xE1).size() == 2);
        u.joyOn = false;
        check(u.uses(0xE1).size() == 1 && u.uses(0x1A).isEmpty());
        // 複製與復原：內容相同，節點互不影響
        Profile k = new Profile();
        k.sensX = 3; k.copyFrom(u);
        check(java.util.Arrays.equals(k.toBytes(), u.toBytes()) && k.nodes.get(0) != u.nodes.get(0));
        k.nodes.get(0).x = .1f; k.joyCodes[0] = 9;
        check(u.nodes.get(0).x != .1f && u.joyCodes[0] == 0x1A);
        p.rotation = 3; p.screenW = 2712; p.screenH = 1220; p.sensX = 1.5f; p.sensY = .05f; p.lookMode = 1; p.sprintOn = true; p.sprintReach = 3.45f;
        Profile.Node n = new Profile.Node(Profile.SWIPE, 0xE1, 1f, 0f); n.x2 = .25f; n.y2 = 1f; p.nodes.add(n);
        p.cursorX = .25f; p.cursorY = .75f; p.sprintAngle = 30;
        Profile.Node m = new Profile.Node(Profile.MENU, 0x15, .6f, .4f); m.menuR = .2f; m.menuSens = 1.5f; m.size = .08f; p.nodes.add(m);
        // 按鍵大小只存在手機：不影響寫入板子的內容，但復原和存檔要保留
        Profile c = new Profile(); c.copyFrom(p);
        check(c.nodes.get(6).size == .08f && c.nodes.get(6).menuSens == 1.5f);
        m.size = .05f; check(java.util.Arrays.equals(c.toBytes(), p.toBytes()));
        java.nio.file.Files.write(java.nio.file.Paths.get(a[0]), p.toBytes());
        Profile q = new Profile();
        for (int i = 0; i < 60; i++) q.nodes.add(new Profile.Node(1, 4, .5f, .5f));
        q.joyOn = q.lookOn = false;
        java.nio.file.Files.write(java.nio.file.Paths.get(a[1]), q.toBytes());
    }
}
