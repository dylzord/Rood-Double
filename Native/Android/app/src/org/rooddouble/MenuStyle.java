package org.rooddouble;

import android.graphics.drawable.GradientDrawable;

final class MenuStyle {
    static final int INK = 0xffedead8, MUTED = 0xffaabfbf, TEAL = 0xff64d6cb, GOLD = 0xfffac670;
    static final int EDGE = 0xff43636e, DEEP = 0xff060c12, RULE = 0xff29414b;
    static final int FRAME_EDGE = 0xff53727d, FRAME_TOP = 0xff142b35, FRAME_BOTTOM = 0xff071016;
    static final int CARD_TOP = 0xff122631, CARD_BOTTOM = 0xff0b171e;
    static final int ACTIVE_EDGE = 0xff7495a4, ACTIVE_START = 0xff12647a, ACTIVE_END = 0xff151a46;
    static final int IDLE_START = 0xff121d42, IDLE_END = 0xff112c41;
    private static final String[] MATERIALS = {"", "Wood", "Leather", "Bronze",
        "Iron", "Hagane", "Silver", "Damascus"};

    private MenuStyle() {}

    static String materialName(int material) {
        return material > 0 && material < MATERIALS.length ? MATERIALS[material] : "";
    }

    static GradientDrawable surface(int stroke, int edge, int start, int end, boolean horizontal) {
        GradientDrawable gradient = new GradientDrawable(horizontal
            ? GradientDrawable.Orientation.LEFT_RIGHT : GradientDrawable.Orientation.TOP_BOTTOM,
            new int[]{start, end});
        gradient.setStroke(stroke, edge);
        return gradient;
    }
}
