package org.rooddouble;

import static org.rooddouble.MenuStyle.*;

import android.content.Context;
import android.graphics.Typeface;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.BaseAdapter;
import android.widget.LinearLayout;
import android.widget.ListView;
import android.widget.TextView;

final class ComboView extends LinearLayout {
    static final int ITEM_COUNT = 207;
    private static final int HEADER_SIZE = 2, ROW_SIZE = 9;
    private static final String[] CATEGORIES = {"", "Blade", "Shield", "Armor"};
    private static final String[] MATERIALS = {"", "Wood", "Leather", "Bronze",
        "Iron", "Hagane", "Silver", "Damascus"};
    private static final Typeface FONT = Typeface.create("sans-serif-condensed", Typeface.BOLD);

    private final String[] itemNames;
    private final TextView category;
    private final TextView empty;
    private final ListView list;
    private final RecipeList adapter = new RecipeList();
    private int[] data = new int[HEADER_SIZE];

    ComboView(Context context, String[] itemNames) {
        super(context);
        this.itemNames = itemNames;
        setOrientation(VERTICAL);
        setPadding(dp(11), dp(9), dp(11), dp(9));
        setBackground(surface(dp(1), FRAME_EDGE, FRAME_TOP, FRAME_BOTTOM, false));
        setClickable(true);

        LinearLayout header = new LinearLayout(context);
        header.setGravity(Gravity.CENTER_VERTICAL);
        header.setPadding(dp(11), 0, dp(11), 0);
        header.setBackground(surface(dp(1), ACTIVE_EDGE, ACTIVE_START, ACTIVE_END, true));
        header.addView(label("Combo Helper", 21, INK), new LayoutParams(0, -2, 1));
        category = label("", 16, TEAL);
        header.addView(category);
        addView(header, new LayoutParams(-1, dp(46)));

        empty = label("No upgrades from your current inventory.", 16, MUTED);
        empty.setPadding(dp(11), dp(13), dp(11), 0);
        addView(empty, new LayoutParams(-1, -2));
        list = new ListView(context);
        list.setDivider(null);
        list.setDividerHeight(dp(4));
        list.setPadding(0, dp(4), 0, 0);
        list.setAdapter(adapter);
        addView(list, new LayoutParams(-1, 0, 1));
    }

    void update(int[] rows) {
        boolean changedCategory = data[1] != rows[1];
        data = rows;
        category.setText(CATEGORIES[rows[1]]);
        boolean hasRecipes = adapter.getCount() != 0;
        empty.setVisibility(hasRecipes ? GONE : VISIBLE);
        list.setVisibility(hasRecipes ? VISIBLE : GONE);
        adapter.notifyDataSetChanged();
        if (changedCategory) list.setSelection(0);
    }

    private String item(int offset) {
        int id = data[offset];
        String name = itemNames[id] != null ? itemNames[id] : "Item " + id;
        return MATERIALS[data[offset + 1]] + " " + name;
    }

    private final class RecipeList extends BaseAdapter {
        @Override public int getCount() { return (data.length - HEADER_SIZE) / ROW_SIZE; }
        @Override public Object getItem(int position) { return position; }
        @Override public long getItemId(int position) { return position; }
        @Override public boolean areAllItemsEnabled() { return false; }
        @Override public boolean isEnabled(int position) { return false; }

        @Override public View getView(int position, View convertView, ViewGroup parent) {
            RecipeRow row = convertView instanceof RecipeRow
                    ? (RecipeRow) convertView : new RecipeRow();
            int offset = HEADER_SIZE + position * ROW_SIZE;
            row.result.setText(item(offset + 4));
            row.ingredients.setText(item(offset) + " + " + item(offset + 2));
            String upgrade = data[offset + 7] != 0
                    ? "Tier upgrade · Tier " + data[offset + 6] : "Material upgrade";
            row.notes.setText(data[offset + 8] != 0
                    ? upgrade : upgrade + " · Needs another workshop");
            return row;
        }
    }

    private final class RecipeRow extends LinearLayout {
        final TextView result = label("", 18, GOLD);
        final TextView ingredients = label("", 14, INK);
        final TextView notes = label("", 13, TEAL);

        RecipeRow() {
            super(ComboView.this.getContext());
            setOrientation(VERTICAL);
            setPadding(dp(11), dp(5), dp(11), dp(5));
            setBackground(surface(dp(1), RULE, CARD_TOP, CARD_BOTTOM, false));
            addView(result);
            addView(ingredients);
            addView(notes);
        }
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }

    private TextView label(String text, int size, int color) {
        TextView label = new TextView(getContext());
        label.setText(text);
        label.setTextSize(size);
        label.setTextColor(color);
        label.setTypeface(FONT);
        return label;
    }
}
