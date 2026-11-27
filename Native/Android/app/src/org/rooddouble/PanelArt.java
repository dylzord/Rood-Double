package org.rooddouble;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.LightingColorFilter;
import android.graphics.Paint;
import android.graphics.Rect;
import android.graphics.RectF;

final class PanelArt {
    private static final String TEAL = "9F8A5175F34347CA";
    private static final String BADGE = "04763BAD5CD988E4";
    private static final int[][] LETTERS = {{1,70}, {82,142}, {145,206}, {211,276}, {291,349},
        {355,412}, {419,484}, {500,558}, {560,583}, {593,647}, {657,719}, {733,792}, {801,878},
        {905,968}, {979,1044}, {1060,1124}, {1137,1206}, {1217,1279}, {1280,1344}, {1363,1428},
        {1443,1508}, {1523,1590}, {1605,1697}, {1718,1784}, {1794,1855}, {1856,1920}};
    private static final int[][] NUMBERS = {{0,47}, {55,96}, {98,141}, {146,190}, {192,240},
        {242,289}, {290,334}, {338,381}, {385,431}, {434,478}};
    private static final int[][] VITAL = {{0,128}, {128,272}, {282,502}};
    private static final int[] CLASS_WIDTH = {27,25,29,31,31,17};
    private static final int[] AFFINITY_WIDTH = {31,14,18,25,25,23,36};
    // U, V, width, height, and placement within the game's five-piece silhouette.
    private static final int[][] BODY = {{16,24,12,20,8,8}, {32,0,12,18,24,8},
        {0,0,12,12,16,0}, {0,12,12,14,16,8}, {44,0,28,24,8,16}};

    private final Bitmap font, digits, gauge, classes, affinities, body;
    final Bitmap armor, weapons, marker, blunt, slash, piercing;
    private final Rect src = new Rect();
    private final RectF dst = new RectF();
    private final Paint brush = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);

    PanelArt(Context context) {
        String[] files = HdUiArt.list(context);
        font = HdUiArt.panelImage(context, files, "C5DBCE552D387569", TEAL);
        digits = HdUiArt.panelImage(context, files, "0F13A213B8EAF218", TEAL);
        gauge = HdUiArt.panelImage(context, files, "7F915802249DEA01", TEAL);
        classes = HdUiArt.panelImage(context, files, "ECB5D35CFC197F2E", TEAL);
        affinities = HdUiArt.panelImage(context, files, "A221C16A2EE15BD0", TEAL);
        body = HdUiArt.panelImage(context, files, "A9FBF4E578AF475A", TEAL);
        armor = HdUiArt.panelImage(context, files, "AD64CFEEF9AC4182", BADGE);
        weapons = HdUiArt.panelImage(context, files, "ADEA00972F8BF0A3", BADGE);
        marker = HdUiArt.panelImage(context, files, "EC7516EF3A0814FA", "3449EFD8F4382281");
        blunt = HdUiArt.panelImage(context, files, "7D4405E464E7BFEA", BADGE);
        slash = HdUiArt.panelImage(context, files, "E957689F9EA7BE2F", BADGE);
        piercing = HdUiArt.panelImage(context, files, "7A083D969F08747E", BADGE);
    }

    private void region(Canvas canvas, Bitmap bitmap, int left, int top, int right, int bottom,
                        float x, float y, float height) {
        src.set(left, top, right, bottom);
        dst.set(x, y, x + height * (right - left) / (bottom - top), y + height);
        canvas.drawBitmap(bitmap, src, dst, brush);
    }

    void badge(Canvas canvas, Bitmap bitmap, float x, float y, float size) {
        if (bitmap == null) return;
        region(canvas, bitmap, 0, 0, bitmap.getWidth(), bitmap.getHeight(), x, y, size);
    }

    boolean heading(Canvas canvas, String label, float x, float y, float height, boolean dim) {
        if (font == null) return false;
        brush.setAlpha(dim ? 166 : 255);
        for (int i = 0; i < label.length(); ++i) {
            char letter = label.charAt(i);
            if (letter < 'A' || letter > 'Z') {
                x += height * 0.44f;
                continue;
            }
            int[] bounds = LETTERS[letter - 'A'];
            region(canvas, font, bounds[0], 96, bounds[1], 168, x, y, height);
            x += height * ((bounds[1] - bounds[0]) / 72f + 0.12f);
        }
        brush.setAlpha(255);
        return true;
    }

    boolean number(Canvas canvas, String label, float right, float y, float height) {
        if (digits == null) return false;
        for (int i = label.length() - 1; i >= 0; --i) {
            char digit = label.charAt(i);
            if (digit == '/') {
                right -= height * 0.4f;
                brush.setColor(0xffc5d5c9);
                brush.setStrokeWidth(1.3f);
                canvas.drawLine(right, y + height * 0.86f, right + height / 4, y + height * 0.11f, brush);
                continue;
            }
            int[] bounds = NUMBERS[digit - '0'];
            float width = height * (bounds[1] - bounds[0]) / 96f;
            right -= width + height * 0.06f;
            region(canvas, digits, bounds[0], 0, bounds[1], 96, right, y, height);
        }
        return true;
    }

    float digitWidth(String digits, float height) {
        if (this.digits == null) return 0;
        float width = 0;
        for (int i = 0; i < digits.length(); ++i) {
            int[] bounds = NUMBERS[digits.charAt(i) - '0'];
            width += height * ((bounds[1] - bounds[0]) / 96f + 0.06f);
        }
        return width;
    }

    boolean vital(Canvas canvas, int kind, float x, float y, float height) {
        if (gauge == null) return false;
        region(canvas, gauge, VITAL[kind][0], 0, VITAL[kind][1], 72, x, y, height);
        return true;
    }

    boolean targetClass(Canvas canvas, int kind, float x, float y, float height) {
        if (classes == null || kind < 0 || kind >= CLASS_WIDTH.length) return false;
        region(canvas, classes, 32 * 8, kind * 64, (32 + CLASS_WIDTH[kind]) * 8,
            (kind + 1) * 64, x, y, height);
        return true;
    }

    boolean affinity(Canvas canvas, int kind, float x, float y, float height) {
        if (affinities == null || kind == 0) return false;
        region(canvas, affinities, 0, kind * 64, AFFINITY_WIDTH[kind] * 8,
            (kind + 1) * 64, x, y, height);
        return true;
    }

    void limb(Canvas canvas, int index, float x, float y, float scale, int color) {
        int[] limb = BODY[index];
        float left = x + limb[4] * scale, top = y + limb[5] * scale;
        if (body == null) {
            brush.setColor(color);
            canvas.drawRect(left + scale, top + scale, left + (limb[2] - 1) * scale,
                top + (limb[3] - 1) * scale, brush);
            return;
        }
        brush.setColorFilter(new LightingColorFilter(color, 0));
        region(canvas, body, limb[0] * 8, limb[1] * 8, (limb[0] + limb[2]) * 8,
            (limb[1] + limb[3]) * 8, left, top, limb[3] * scale);
        brush.setColorFilter(null);
    }
}
