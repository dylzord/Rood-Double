package org.rooddouble;

import static org.rooddouble.MenuStyle.*;

import android.content.Context;
import android.graphics.Typeface;
import android.text.TextUtils;
import android.util.TypedValue;
import android.view.Gravity;
import android.widget.LinearLayout;
import android.widget.TextView;

final class LootGearView extends LinearLayout {
    static final int SLOT_COUNT = GearView.SLOTS.length;
    static final int FIELDS_PER_SLOT = 4;
    private static final int COLUMNS = 2;
    private static final String[] WEAPON_TYPES = {"Weapon", "Dagger", "Sword", "Greatsword",
        "Axe / Mace", "Greataxe", "Staff", "Heavy Mace", "Polearm", "Crossbow"};
    private static final String[] SLOT_TYPES = {"Weapon", "Shield", "Gloves", "Gloves",
        "Headgear", "Body armor", "Leg armor", "Accessory"};
    private static final Typeface FONT = Typeface.create("sans-serif-condensed", Typeface.BOLD);

    private final TextView[] names = new TextView[SLOT_COUNT];
    private final TextView[] details = new TextView[SLOT_COUNT];

    LootGearView(Context context) {
        super(context);
        setOrientation(VERTICAL);
        setPadding(dp(11), dp(9), dp(11), dp(9));
        setBackground(surface(dp(1), FRAME_EDGE, FRAME_TOP, FRAME_BOTTOM, false));
        setClickable(true);

        TextView title = label("Ashley's Equipped Gear", 16, 21, INK);
        title.setPadding(dp(11), 0, dp(11), 0);
        title.setGravity(Gravity.CENTER_VERTICAL);
        title.setBackground(surface(dp(1), ACTIVE_EDGE, ACTIVE_START, ACTIVE_END, true));
        addView(title, new LayoutParams(-1, dp(40)));

        for (int slot = 0; slot < SLOT_COUNT; slot += COLUMNS) {
            LinearLayout row = new LinearLayout(context);
            LayoutParams rowSize = new LayoutParams(-1, 0, 1);
            rowSize.topMargin = dp(5);
            addView(row, rowSize);
            for (int column = 0; column < COLUMNS; ++column) {
                int index = slot + column;
                LinearLayout card = new LinearLayout(context);
                card.setOrientation(VERTICAL);
                card.setGravity(Gravity.CENTER_VERTICAL);
                card.setPadding(dp(9), dp(3), dp(9), dp(3));
                card.setBackground(surface(dp(1), RULE, CARD_TOP, CARD_BOTTOM, false));
                card.addView(label(GearView.SLOTS[index], 10, 13, TEAL), new LayoutParams(-1, 0, 1));
                names[index] = label("", 11, 19, INK);
                card.addView(names[index], new LayoutParams(-1, 0, 1.4f));
                details[index] = label("", 10, 14, MUTED);
                card.addView(details[index], new LayoutParams(-1, 0, 1));
                LayoutParams cardSize = new LayoutParams(0, -1, 1);
                if (column > 0) cardSize.leftMargin = dp(5);
                row.addView(card, cardSize);
            }
        }
    }

    void update(String[] itemNames, int[] fields) {
        for (int slot = 0; slot < SLOT_COUNT; ++slot) {
            int start = slot * FIELDS_PER_SLOT;
            int id = fields[start];
            if (id == 0) {
                names[slot].setText(slot == 0 ? "Unarmed" : "Empty");
                details[slot].setText("");
                continue;
            }
            names[slot].setText(itemNames[slot] == null ? "Item " + id : itemNames[slot]);
            int category = fields[start + 1], tier = fields[start + 2];
            String type = slot == 0 && category > 0 && category < WEAPON_TYPES.length
                    ? WEAPON_TYPES[category] : SLOT_TYPES[slot];
            String material = materialName(fields[start + 3]);
            details[slot].setText(type + " \u00b7 Tier " + (tier > 0 ? tier : "\u2014")
                    + " \u00b7 " + (material.isEmpty() ? "\u2014" : material));
        }
    }

    private TextView label(String text, int minSize, int maxSize, int color) {
        TextView label = new TextView(getContext());
        label.setText(text);
        label.setTextColor(color);
        label.setTypeface(FONT);
        label.setGravity(Gravity.CENTER_VERTICAL);
        label.setIncludeFontPadding(false);
        label.setMaxLines(1);
        label.setEllipsize(TextUtils.TruncateAt.END);
        label.setAutoSizeTextTypeUniformWithConfiguration(minSize, maxSize, 1,
                TypedValue.COMPLEX_UNIT_SP);
        return label;
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }
}
