package org.rooddouble;

import static org.rooddouble.MenuStyle.*;

import android.content.Context;
import android.content.SharedPreferences;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Shader;
import android.graphics.Typeface;
import android.os.SystemClock;
import android.view.MotionEvent;
import android.view.View;
import java.util.Arrays;
import java.util.Objects;

final class PanelView extends View {
    private static final int HP = 0, MP = 1, RISK = 2;
    private static final int PLAYING = 0, STATUS_FLAGS = 6, HAS_TARGET = 17, DAMAGE_SERIAL = 36;
    private static final int CAN_CHANGE_GEAR = 37;
    private static final int CHANGE_GEAR_LEFT = 398, CHANGE_GEAR_RIGHT = 575;
    private static final int CHANGE_GEAR_TOP = 463, CHANGE_GEAR_HEIGHT = 36;
    private static final long DIM_DELAY_MS = 5000;
    private static final String[] VITAL = {"HP", "MP", "RISK"};
    static final String[] CLASSES = {"HUMAN", "BEAST", "UNDEAD", "PHANTOM", "DRAGON", "EVIL"};
    static final String[] TYPES = {"Blunt", "Slash", "Piercing"};
    static final String[] AFFINITIES = {"Physical", "Air", "Fire", "Earth", "Water", "Light", "Darkness"};
    private static final int[] AFFINITY_COLOR = {0xffa8c4c4, 0xffa5d98a, 0xffef9b73, 0xffcaab76,
        0xff79b9e8, 0xffe8d9aa, 0xffac9cc2};
    private static final String[] LIMBS = {"R. ARM", "L. ARM", "HEAD", "BODY", "LEGS"};
    private static final int[] LIMB_ORDER = {2, 3, 0, 1, 4};
    // Display order from Battle_StatusIconFlags, including opposing affinities.
    private static final String[] STATUS = {"STR ↓", "STR ↑", "INT ↓", "INT ↑", "AGI ↓", "AGI ↑",
        "Quicken", "Silence", "Paralysis", "Poison", "Numbness", "Curse", "Regen", "Ward",
        "Equip Down", "Equip Up",
        "Air attack ↑", "Fire attack ↑", "Earth attack ↑", "Water attack ↑",
        "Air attack ↓", "Fire attack ↓", "Earth attack ↓", "Water attack ↓",
        "Air defense ↑", "Fire defense ↑", "Earth defense ↑", "Water defense ↑",
        "Air defense ↓", "Fire defense ↓", "Earth defense ↓", "Water defense ↓"};
    private static final Typeface FALLBACK = Typeface.create("sans-serif-condensed", Typeface.BOLD);
    private static final int[][] GRADIENT = {{0xffc5e9ac, 0xff2ad5ca},
        {0xffffeaae, 0xffd47b9c}, {0xff9cde52, 0xff39b94b}};

    private final Paint brush = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final PanelArt art;
    private final Runnable openGear;
    private final SharedPreferences settings;
    private int[] values = new int[CAN_CHANGE_GEAR + 1];
    private String targetName, limbName;
    private boolean target;
    private boolean manual;
    private boolean dimEnabled, dimmed, touching;
    private long lastActivity = SystemClock.uptimeMillis();
    private long lootOpened = -1;
    private float scale = 1, top = 0;

    PanelView(Context context, Runnable openGear) {
        super(context);
        this.openGear = openGear;
        art = new PanelArt(context);
        settings = context.getSharedPreferences("rood_panel", Context.MODE_PRIVATE);
        dimEnabled = settings.getBoolean("dim", false);
        setContentDescription("Ashley and target battle stats");
        setClickable(true);
    }

    void showTarget() {
        target = true;
        manual = true;
        dimmed = false;
        lastActivity = SystemClock.uptimeMillis();
        invalidate();
    }

    void showAshleyAfterCombo() {
        target = false;
        manual = true;
        touching = false;
        dimmed = dimEnabled && values[PLAYING] != 0;
        lastActivity = SystemClock.uptimeMillis() - DIM_DELAY_MS;
        invalidate();
    }

    PanelArt art() { return art; }

    void suspendForLoot() {
        lootOpened = SystemClock.uptimeMillis();
        touching = false;
    }

    void resumeAfterLoot() {
        lastActivity += SystemClock.uptimeMillis() - lootOpened;
        lootOpened = -1;
        if (target != (values[HAS_TARGET] != 0)) manual = true;
        invalidate();
    }

    void update(int[] next, String nextTargetName, String nextLimbName) {
        if (next == null) return;
        if (lootOpened >= 0) {
            values = next;
            targetName = nextTargetName;
            limbName = nextLimbName;
            return;
        }
        boolean targetChanged = next[HAS_TARGET] != values[HAS_TARGET];
        boolean hasTarget = next[HAS_TARGET] != 0;
        if (targetChanged) manual = false;
        if (!manual) target = hasTarget;
        long now = SystemClock.uptimeMillis();
        if (target || hasTarget || targetChanged || next[PLAYING] != values[PLAYING]
                || next[DAMAGE_SERIAL] != values[DAMAGE_SERIAL]) lastActivity = now;
        boolean dim = dimEnabled && !target && !hasTarget && !touching && next[PLAYING] != 0
                && now - lastActivity >= DIM_DELAY_MS;
        if (dim != dimmed || !Arrays.equals(values, next)
                || !Objects.equals(targetName, nextTargetName) || !Objects.equals(limbName, nextLimbName))
            invalidate();
        dimmed = dim;
        values = next;
        targetName = nextTargetName;
        limbName = nextLimbName;
    }

    private void text(Canvas canvas, String content, float x, float y, float size, int color) {
        brush.setTypeface(FALLBACK);
        brush.setTextSize(size);
        brush.setColor(color);
        canvas.drawText(content, x, y, brush);
    }

    private void heading(Canvas canvas, String content, float x, float y, float size, boolean dim) {
        if (!art.heading(canvas, content, x, y, size, dim))
            text(canvas, content, x, y + size, size, dim ? MUTED : TEAL);
    }

    private void block(Canvas canvas, float left, float top, float right, float bottom, int color) {
        brush.setColor(color);
        canvas.drawRect(left, top, right, bottom, brush);
    }

    private void gradient(Canvas canvas, float left, float top, float right, float bottom,
                          int start, int end, boolean horizontal) {
        brush.setColor(Color.WHITE);
        brush.setShader(new LinearGradient(left, top, horizontal ? right : left,
            horizontal ? top : bottom, start, end, Shader.TileMode.CLAMP));
        canvas.drawRect(left, top, right, bottom, brush);
        brush.setShader(null);
    }

    private void frame(Canvas canvas, float x, float y, float w, float h, int edge, int from, int to) {
        block(canvas, x, y, x + w, y + h, edge);
        gradient(canvas, x + 1, y + 1, x + w - 1, y + h - 1, from, to, false);
        block(canvas, x + 1, y + h - 2, x + w - 1, y + h - 1, DEEP);
    }

    private void tab(Canvas canvas, float x, String name, Bitmap badge, boolean active) {
        block(canvas, x, 25, x + 277, 75, active ? ACTIVE_EDGE : EDGE);
        gradient(canvas, x + 1, 26, x + 276, 73, active ? ACTIVE_START : IDLE_START,
            active ? ACTIVE_END : IDLE_END, true);
        if (active) art.badge(canvas, art.marker, x + 238, 36, 26);
        art.badge(canvas, badge, x + 12, 34, 31);
        heading(canvas, name, x + 56, 40, 21, !active);
    }

    @Override protected void onDraw(Canvas canvas) {
        canvas.drawColor(Color.BLACK);
        if (values[0] == 0) return;
        scale = Math.min(getWidth() / 620f, getHeight() / 540f);
        top = (getHeight() - 540 * scale) / 2f;
        canvas.save();
        canvas.translate((getWidth() - 620 * scale) / 2f, top);
        canvas.scale(scale, scale);
        frame(canvas, 14, 13, 592, 514, FRAME_EDGE, FRAME_TOP, FRAME_BOTTOM);
        tab(canvas, 28, "ASHLEY", art.armor, !target);
        tab(canvas, 315, "TARGET", art.weapons, target);
        if (target) drawTarget(canvas); else drawAshley(canvas);
        canvas.restore();
        if (dimmed) canvas.drawColor(0xb8000000);
    }

    private void meter(Canvas canvas, int kind, int value, int max, float x, float y, float w) {
        block(canvas, x, y, x + w, y + 10, 0xff285067);
        block(canvas, x + 1, y + 1, x + w - 1, y + 9, DEEP);
        float fill = max > 0 ? (w - 4) * Math.min(1f, Math.max(0f, value / (float) max)) : 0;
        if (fill > 0) gradient(canvas, x + 2, y + 2, x + 2 + fill, y + 8,
            GRADIENT[kind][0], GRADIENT[kind][1], true);
    }

    private void number(Canvas canvas, String number, float right, float y, float size) {
        if (art.number(canvas, number, right, y, size)) return;
        brush.setTypeface(FALLBACK);
        brush.setTextSize(size);
        text(canvas, number, right - brush.measureText(number), y + size, size, INK);
    }

    private void vital(Canvas canvas, int kind, int value, int max, float x, float y, float w) {
        if (!art.vital(canvas, kind, x, y + 3, 17))
            text(canvas, VITAL[kind], x, y + 20, 18, TEAL);
        String reading = Integer.toString(Math.max(0, value));
        if (kind != RISK) reading += "/" + Math.max(0, max);
        number(canvas, reading, x + w, y, 24);
        meter(canvas, kind, value, max, x, y + 30, w);
    }

    private void card(Canvas canvas, float x, float y, float w, float h) {
        frame(canvas, x, y, w, h, RULE, CARD_TOP, CARD_BOTTOM);
    }

    private int limbColor(int index) {
        int hp = values[7 + index * 2], max = values[8 + index * 2];
        if (hp < 2) return 0xffdc655b;
        if (hp * 4 < max) return 0xffed953e;
        if (hp * 4 < max * 3) return 0xffe4c65f;
        if (hp < max) return 0xff71cf75;
        return 0xff4adfce;
    }

    private void drawAshley(Canvas canvas) {
        card(canvas, 28, 88, 260, 252);
        card(canvas, 300, 88, 292, 252);
        heading(canvas, "VITALS", 45, 104, 15, false);
        heading(canvas, "BODY CONDITION", 317, 104, 15, false);
        vital(canvas, HP, values[1], values[2], 45, 139, 226);
        vital(canvas, MP, values[3], values[4], 45, 205, 226);
        vital(canvas, RISK, values[5], 100, 45, 271, 226);

        for (int i = 0; i < LIMBS.length; ++i) art.limb(canvas, i, 302, 137, 3.7f, limbColor(i));
        for (int i = 0; i < LIMB_ORDER.length; ++i) {
            int part = LIMB_ORDER[i];
            int y = 154 + i * 32;
            block(canvas, 454, y - 9, 460, y - 3, limbColor(part));
            text(canvas, LIMBS[part], 468, y, 13, MUTED);
            number(canvas, Integer.toString(Math.max(0, values[7 + part * 2])), 574, y - 15, 18);
            if (i < LIMB_ORDER.length - 1) block(canvas, 454, y + 8, 574, y + 9, RULE);
        }

        card(canvas, 28, 353, 564, 158);
        heading(canvas, "STATUS EFFECTS", 45, 368, 15, false);
        frame(canvas, 469, 357, 106, 32, dimEnabled ? ACTIVE_EDGE : EDGE,
            dimEnabled ? ACTIVE_START : IDLE_START, dimEnabled ? ACTIVE_END : IDLE_END);
        block(canvas, 485, 366, 498, 379, dimEnabled ? TEAL : MUTED);
        block(canvas, 487, 368, 496, 377, dimEnabled ? GOLD : DEEP);
        heading(canvas, "DIM", 511, 368, 13, !dimEnabled);
        int flags = values[STATUS_FLAGS];
        if (flags == 0) text(canvas, "None", 45, 415, 18, MUTED);
        int count = 0;
        for (int i = 0; i < STATUS.length; ++i) {
            if ((flags & (1 << i)) == 0) continue;
            text(canvas, STATUS[i], 45 + (count / 6) * 136, 405 + (count % 6) * 18, 14, INK);
            ++count;
        }
    }

    private void drawTarget(Canvas canvas) {
        card(canvas, 28, 452, 564, 59);
        heading(canvas, "ASHLEY", 45, 475, 13, false);
        if (!art.vital(canvas, RISK, 122, 472, 17)) heading(canvas, "RISK", 122, 474, 14, false);
        number(canvas, Integer.toString(Math.max(0, values[5])), 230, 468, 25);
        boolean changeGear = values[CAN_CHANGE_GEAR] != 0;
        int gaugeLeft = 247;
        int gaugeRight = changeGear ? CHANGE_GEAR_LEFT - 13 : CHANGE_GEAR_RIGHT;
        meter(canvas, RISK, values[5], 100, gaugeLeft, 477, gaugeRight - gaugeLeft);
        if (changeGear) {
            frame(canvas, CHANGE_GEAR_LEFT, CHANGE_GEAR_TOP,
                CHANGE_GEAR_RIGHT - CHANGE_GEAR_LEFT, CHANGE_GEAR_HEIGHT,
                ACTIVE_EDGE, ACTIVE_START, ACTIVE_END);
            frame(canvas, CHANGE_GEAR_LEFT + 14, CHANGE_GEAR_TOP + 7, 27, 22, EDGE, IDLE_START, IDLE_END);
            text(canvas, "R1", CHANGE_GEAR_LEFT + 20, CHANGE_GEAR_TOP + 23, 14, INK);
            heading(canvas, "CHANGE GEAR", CHANGE_GEAR_LEFT + 50, CHANGE_GEAR_TOP + 12, 11, false);
        }
        if (values[HAS_TARGET] == 0) {
            card(canvas, 28, 88, 564, 350);
            text(canvas, "Highlight a target in battle", 46, 138, 21, MUTED);
            return;
        }

        card(canvas, 28, 88, 564, 127);
        text(canvas, targetName != null ? targetName : "Target", 45, 117, 24, INK);
        int kind = values[22];
        if (!art.targetClass(canvas, kind, 45, 125, 17))
            heading(canvas, kind >= 0 && kind < CLASSES.length ? CLASSES[kind] : "UNKNOWN", 45, 125, 16, false);
        if (limbName != null) {
            brush.setTypeface(FALLBACK);
            brush.setTextSize(19);
            text(canvas, limbName, 575 - brush.measureText(limbName), 140, 19, MUTED);
        }
        vital(canvas, HP, values[18], values[19], 45, 158, 244);
        vital(canvas, MP, values[20], values[21], 328, 158, 247);

        card(canvas, 28, 227, 260, 211);
        card(canvas, 300, 227, 292, 211);
        heading(canvas, "DAMAGE TYPE", 45, 240, 14, false);
        heading(canvas, "AFFINITY", 317, 240, 14, false);
        int physicalMin = Math.min(values[24], Math.min(values[25], values[26]));
        Bitmap[] badges = {art.blunt, art.slash, art.piercing};
        for (int i = 0; i < TYPES.length; ++i) {
            int y = 286 + i * 40, defense = values[24 + i];
            art.badge(canvas, badges[i], 45, y - 23, 29);
            text(canvas, TYPES[i], 84, y, 18, defense == physicalMin ? GOLD : INK);
            resistance(canvas, defense, defense == physicalMin, 45, 272, y);
        }
        text(canvas, "Lowest defense highlighted", 45, 420, 14, MUTED);

        int affinityMin = values[28];
        for (int i = 29; i <= 33; ++i) affinityMin = Math.min(values[i], affinityMin);
        for (int i = 0; i < AFFINITIES.length; ++i) {
            int y = 279 + i * 23, defense = values[27 + i];
            boolean weak = i > 0 && defense == affinityMin;
            block(canvas, 317, y - 9, 323, y - 3, AFFINITY_COLOR[i]);
            if (!art.affinity(canvas, i, 331, y - 14, 14))
                text(canvas, AFFINITIES[i], 331, y, 16, weak ? GOLD : INK);
            resistance(canvas, defense, weak, 317, 575, y);
        }
    }

    private void resistance(Canvas canvas, int defense, boolean weak, int left, int right, int y) {
        String label = defense > 0 ? "+" + defense : Integer.toString(defense);
        brush.setTypeface(FALLBACK);
        brush.setTextSize(18);
        text(canvas, label, right - brush.measureText(label), y, 18, weak ? GOLD : INK);
        block(canvas, left, y + 7, right, y + 8, RULE);
    }

    @Override public boolean onTouchEvent(MotionEvent event) {
        int action = event.getActionMasked();
        touching = action != MotionEvent.ACTION_UP && action != MotionEvent.ACTION_CANCEL;
        lastActivity = SystemClock.uptimeMillis();
        if (dimmed) {
            dimmed = false;
            invalidate();
        }
        if (action == MotionEvent.ACTION_UP && values[PLAYING] != 0) {
            float x = (event.getX() - (getWidth() - 620 * scale) / 2) / scale;
            float y = (event.getY() - top) / scale;
            if (y >= 25 && y <= 75 && ((x >= 28 && x <= 305) || (x >= 315 && x <= 592))) {
                target = x >= 315;
                manual = true;
                performClick();
                invalidate();
            } else if (!target && x >= 469 && x <= 575 && y >= 357 && y <= 389) {
                dimEnabled = !dimEnabled;
                settings.edit().putBoolean("dim", dimEnabled).apply();
                performClick();
                invalidate();
            } else if (target && values[CAN_CHANGE_GEAR] != 0 &&
                    x >= CHANGE_GEAR_LEFT && x <= CHANGE_GEAR_RIGHT &&
                    y >= CHANGE_GEAR_TOP && y <= CHANGE_GEAR_TOP + CHANGE_GEAR_HEIGHT) {
                performClick();
                openGear.run();
            }
        }
        return true;
    }

    @Override public boolean performClick() { return super.performClick(); }
}
