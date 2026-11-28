package org.rooddouble;

import static org.rooddouble.MenuStyle.*;

import android.content.Context;
import android.content.res.ColorStateList;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Rect;
import android.graphics.Typeface;
import android.graphics.drawable.RippleDrawable;
import android.graphics.drawable.StateListDrawable;
import android.text.SpannableString;
import android.text.Spanned;
import android.text.style.ReplacementSpan;
import android.view.Gravity;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.util.StringJoiner;

final class GearView extends LinearLayout {
    static final int OPEN = 1, LIST = 2, EQUIP = 3, CLOSE = 4;
    static final int CLOSED = -2;
    private static final int CHANGING = -3;
    private static final int CLASS_OFFSET = 7;
    static final int ROW_VALUES = CLASS_OFFSET + PanelView.CLASSES.length;
    private static final int EQUIPPED = 1, UPGRADE = 2, OUT_OF_RANGE = 4,
            OTHER_SLOT = 8, CLEARS_OTHER_HAND = 16;
    private static final int WEAPON = 0, SHIELD = 1, ACCESSORY = 7;
    static final String[] SLOTS = {
        "Weapon", "Shield", "Right arm", "Left arm", "Head", "Body", "Legs", "Accessory"
    };
    private static final Typeface FONT = Typeface.create("sans-serif-condensed", Typeface.BOLD);
    private final PanelArt art;
    private final LinearLayout rows;
    private int selectedRow = -1;

    interface Commands {
        void send(int type, int slot, int index);
    }

    GearView(Context context, PanelArt art, int slot, boolean failed, String[] names, int[] data,
             Commands commands) {
        super(context);
        this.art = art;
        setOrientation(VERTICAL);
        setPadding(dp(11), dp(9), dp(11), dp(9));
        setBackground(surface(dp(1), FRAME_EDGE, FRAME_TOP, FRAME_BOTTOM, false));
        setClickable(true);

        LinearLayout header = new LinearLayout(context);
        header.setGravity(Gravity.CENTER_VERTICAL);
        if (slot >= 0)
            header.addView(button("Back", () -> commands.send(OPEN, 0, 0)), new LayoutParams(dp(72), dp(42)));
        TextView title = label(slot == CHANGING ? "Changing gear…" :
                slot < 0 ? "Change Gear" : SLOTS[slot], 21, TEAL);
        if (slot >= 0) title.setPadding(dp(12), 0, 0, 0);
        header.addView(title, new LayoutParams(0, -2, 1));
        if (slot != CHANGING)
            header.addView(button("Done", () -> commands.send(CLOSE, 0, 0)), new LayoutParams(dp(72), dp(42)));
        addView(header, new LayoutParams(-1, dp(46)));

        if (failed) addView(label("Could not equip this item.", 14, GOLD));
        if (slot >= 0 && names.length == 0) addView(label("No items for this slot.", 16, MUTED));
        if (slot >= 0 && names.length > 0 && data[2] >= 0) {
            String caption = slot == WEAPON ? "Estimated damage to the highlighted limb"
                    : slot == SHIELD || slot == ACCESSORY ? "Highest incoming damage from a basic hit"
                    : "Incoming damage to this limb from a basic hit";
            addView(label(caption, 13, MUTED));
        }

        ScrollView scroll = new ScrollView(context);
        scroll.setFillViewport(true);
        rows = new LinearLayout(context);
        rows.setOrientation(VERTICAL);
        for (int i = 0; i < names.length; ++i) {
            int offset = i * ROW_VALUES;
            int index = data[offset];
            String name = names[i] != null ? names[i] : index == 0
                    ? (slot < 0 && i == WEAPON ? "Unarmed" : "Empty") : "Item " + index;
            if (slot < 0) {
                final int overviewSlot = i;
                addOverviewRow(rows, i, name, data, offset,
                        () -> commands.send(LIST, overviewSlot, 0));
            } else {
                int flags = data[offset + 1];
                int damage = data[offset + 2];
                String detail = describe(slot, flags, damage);
                Runnable equip = (flags & (EQUIPPED | OTHER_SLOT)) == 0
                        ? () -> commands.send(EQUIP, slot, index) : null;
                boolean strong = (flags & UPGRADE) != 0;
                LinearLayout row = new LinearLayout(context);
                row.setOrientation(VERTICAL);
                row.setGravity(Gravity.CENTER_VERTICAL);
                row.addView(label(name, 16, strong ? GOLD : INK));
                if (!detail.isEmpty()) row.addView(label(withDamageDigits(detail, damage), 14, strong ? GOLD : MUTED));
                if (slot == WEAPON) addStats(row, slot, data, offset);
                addRow(rows, row, strong, equip);
            }
        }
        scroll.addView(rows, new ScrollView.LayoutParams(-1, -2));
        addView(scroll, new LayoutParams(-1, 0, 1));
    }

    void selectRow(int position) {
        if (position == selectedRow || position < 0 || position >= rows.getChildCount()) return;
        if (selectedRow >= 0) rows.getChildAt(selectedRow).setSelected(false);
        selectedRow = position;
        View row = rows.getChildAt(position);
        row.setSelected(true);
        Runnable revealRow = () -> {
            if (selectedRow == position)
                row.requestRectangleOnScreen(new Rect(0, 0, row.getWidth(), row.getHeight()), true);
        };
        if (row.isLaidOut()) {
            revealRow.run();
        } else {
            row.addOnLayoutChangeListener(new View.OnLayoutChangeListener() {
                @Override public void onLayoutChange(View view, int left, int top, int right, int bottom,
                                                     int oldLeft, int oldTop, int oldRight, int oldBottom) {
                    view.removeOnLayoutChangeListener(this);
                    view.post(revealRow);
                }
            });
        }
    }

    private static String describeRatings(int slot, int[] fields, int start) {
        if (slot == WEAPON) {
            int type = fields[start];
            String physical = type >= 1 && type <= PanelView.TYPES.length
                    ? PanelView.TYPES[type - 1] + " " + rating(fields[start + 1]) : "";
            String affinity = PanelView.AFFINITIES[fields[start + 2]];
            int bonus = fields[start + 3];
            return join(physical, bonus > 0 ? affinity + " " + rating(bonus) : affinity);
        }
        return join("Blunt " + rating(fields[start]),
                join("Slash " + rating(fields[start + 1]), "Pierce " + rating(fields[start + 2])));
    }

    private static String rating(int value) {
        return value > 0 ? "+" + value : Integer.toString(value);
    }

    private static String describeClasses(int[] fields, int start) {
        StringJoiner classes = new StringJoiner("  ");
        for (int i = 0; i < PanelView.CLASSES.length; ++i) {
            classes.add(PanelView.CLASSES[i] + "\u00A0" + rating(fields[start + i]));
        }
        return classes.toString();
    }

    private void addStats(LinearLayout row, int slot, int[] fields, int offset) {
        if (fields[offset] == 0) return;
        row.addView(label(describeRatings(slot, fields, offset + 3), 11, MUTED));
        row.addView(label(describeClasses(fields, offset + CLASS_OFFSET), 12, TEAL));
    }

    private void addOverviewRow(LinearLayout list, int slot, String name, int[] fields,
                                int offset, Runnable action) {
        LinearLayout row = new LinearLayout(getContext());
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.addView(label(SLOTS[slot], 16, INK), new LayoutParams(dp(88), -2));
        LinearLayout equipment = new LinearLayout(getContext());
        equipment.setOrientation(VERTICAL);
        equipment.addView(label(name, 14, INK));
        addStats(equipment, slot, fields, offset);
        row.addView(equipment, new LayoutParams(0, -2, 1));
        addRow(list, row, false, action);
    }

    private CharSequence withDamageDigits(String value, int amount) {
        if (amount < 0) return value;
        String digits = Integer.toString(amount);
        int start = value.indexOf(digits + " HP");
        if (start < 0 || art.digitWidth(digits, 1) == 0) return value;
        SpannableString styled = new SpannableString(value);
        styled.setSpan(new ReplacementSpan() {
            private static final float DIGIT_SCALE = 1.45f;
            private static final float DIGIT_BASELINE = 0.62f;

            @Override public int getSize(Paint paint, CharSequence text, int start, int end,
                                         Paint.FontMetricsInt metrics) {
                float height = paint.getTextSize() * DIGIT_SCALE;
                if (metrics != null) {
                    paint.getFontMetricsInt(metrics);
                    metrics.descent = Math.max(metrics.descent, (int) Math.ceil(height * (1 - DIGIT_BASELINE)));
                    metrics.bottom = Math.max(metrics.bottom, metrics.descent);
                }
                return (int) Math.ceil(art.digitWidth(digits, height));
            }

            @Override public void draw(Canvas canvas, CharSequence text, int start, int end,
                                       float x, int top, int baseline, int bottom, Paint paint) {
                float height = paint.getTextSize() * DIGIT_SCALE;
                art.number(canvas, digits, x + art.digitWidth(digits, height),
                        baseline - height * DIGIT_BASELINE, height);
            }
        }, start, start + digits.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        return styled;
    }

    private static String describe(int slot, int flags, int damage) {
        if ((flags & OTHER_SLOT) != 0) return "Equipped in another slot";
        String detail = damage >= 0 ? damage + " HP per hit" : "";
        if ((flags & OUT_OF_RANGE) != 0) detail = "Out of range";
        if ((flags & EQUIPPED) != 0) detail = join("Equipped", detail);
        if ((flags & UPGRADE) != 0) detail = join("Better match", detail);
        if ((flags & CLEARS_OTHER_HAND) != 0)
            detail = join(detail, slot == WEAPON ? "Removes shield" : "Removes two-handed weapon");
        return detail;
    }

    private static String join(String first, String second) {
        if (first.isEmpty()) return second;
        if (second.isEmpty()) return first;
        return first + " · " + second;
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }

    private TextView label(CharSequence text, int size, int color) {
        TextView label = new TextView(getContext());
        label.setText(text);
        label.setTextSize(size);
        label.setTextColor(color);
        label.setTypeface(FONT);
        return label;
    }

    private TextView button(String title, Runnable action) {
        TextView button = label(title, 16, INK);
        button.setGravity(Gravity.CENTER);
        button.setBackground(new RippleDrawable(ColorStateList.valueOf(0x4064d6cb),
                surface(dp(1), ACTIVE_EDGE, ACTIVE_START, ACTIVE_END, true), null));
        button.setOnClickListener(v -> action.run());
        return button;
    }

    private void addRow(LinearLayout list, LinearLayout row, boolean strong, Runnable action) {
        row.setMinimumHeight(dp(47));
        row.setPadding(dp(11), dp(4), dp(11), dp(4));
        StateListDrawable backgrounds = new StateListDrawable();
        backgrounds.addState(new int[]{android.R.attr.state_selected},
                surface(dp(2), TEAL, ACTIVE_START, ACTIVE_END, true));
        backgrounds.addState(new int[]{},
                surface(dp(1), strong ? GOLD : RULE, strong ? ACTIVE_START : CARD_TOP,
                    strong ? ACTIVE_END : CARD_BOTTOM, true));
        row.setBackground(new RippleDrawable(ColorStateList.valueOf(0x4064d6cb), backgrounds, null));
        if (action != null) row.setOnClickListener(v -> action.run());
        LayoutParams dimensions = new LayoutParams(-1, -2);
        dimensions.topMargin = dp(4);
        list.addView(row, dimensions);
    }
}
