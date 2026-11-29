package org.rooddouble;

import static org.rooddouble.MenuStyle.*;

import android.app.Activity;
import android.app.ActivityOptions;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.res.ColorStateList;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Typeface;
import android.graphics.drawable.BitmapDrawable;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.RippleDrawable;
import android.graphics.drawable.StateListDrawable;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.provider.DocumentsContract;
import android.view.Display;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.*;
import java.io.File;

public final class LauncherActivity extends Activity {
    static final String[] OPTIONS = {"Widescreen 3D", "Always drop loot", "Save anywhere",
        "Workshop anywhere", "Guaranteed weapon class growth", "Lucky drops", "Easier Chains",
        "Combo Helper", "Snowfly Guide"};
    private static final int COMBO_HELPER = 7;
    private static final int SNOWFLY_GUIDE = 8;
    static final int[] DROP_VALUES = {100, 150, 200, 300, 500, 1000};
    private static final int IMPORT_ZIP = 10, PLAY = 11, PICK_CUE = 12, PICK_BIN = 13;
    private static final Typeface LABEL = Typeface.create("sans-serif-condensed", Typeface.BOLD);
    private SharedPreferences settings;
    private PanelArt art;
    private Button play;
    private Button select;
    private Button selectDisc;
    private TextView state;
    private Uri selectedCue;
    private final Handler handler = new Handler(Looper.getMainLooper());
    private final Runnable refreshImport = this::updateState;

    @Override public void onCreate(Bundle saved) {
        super.onCreate(saved);
        if (saved != null) selectedCue = saved.getParcelable("import-cue");
        settings = getSharedPreferences("rood", MODE_PRIVATE);
        art = new PanelArt(this);
        getWindow().setStatusBarColor(Color.BLACK);
        getWindow().setNavigationBarColor(Color.BLACK);
        ScrollView scroll = new ScrollView(this);
        scroll.setBackgroundColor(Color.BLACK);
        scroll.setClipToPadding(false);
        scroll.setPadding(dp(16), dp(14), dp(16), dp(14));
        int width = Math.min(dp(800), getResources().getDisplayMetrics().widthPixels - dp(32));
        boolean columns = width >= dp(640);
        LinearLayout layout = stack();
        layout.setBackground(surface(dp(1), FRAME_EDGE, FRAME_TOP, FRAME_BOTTOM, false));
        layout.setPadding(dp(12), dp(12), dp(12), dp(12));
        scroll.addView(layout, new FrameLayout.LayoutParams(width, ViewGroup.LayoutParams.WRAP_CONTENT,
            Gravity.CENTER_HORIZONTAL));
        setContentView(scroll);

        Heading title = new Heading("ROOD DOUBLE", art.weapons, 23);
        title.setBackground(surface(dp(1), ACTIVE_EDGE, ACTIVE_START, ACTIVE_END, true));
        layout.addView(title, new LinearLayout.LayoutParams(-1, dp(56)));

        LinearLayout actions = new LinearLayout(this);
        actions.setOrientation(columns ? LinearLayout.HORIZONTAL : LinearLayout.VERTICAL);
        actions.setGravity(Gravity.CENTER_VERTICAL);
        actions.setBackground(surface(dp(1), RULE, CARD_TOP, CARD_BOTTOM, false));
        actions.setPadding(dp(12), dp(8), dp(12), dp(8));
        addBelow(layout, actions, 10);
        state = label("", 15, MUTED);
        actions.addView(state, columns ? new LinearLayout.LayoutParams(0, -2, 1)
            : new LinearLayout.LayoutParams(-1, -2));
        LinearLayout buttons = new LinearLayout(this);
        buttons.setGravity(Gravity.END | Gravity.CENTER_VERTICAL);
        actions.addView(buttons, new LinearLayout.LayoutParams(columns ? -2 : -1, -2));
        select = action("Import ZIP", false);
        buttons.addView(select, columns ? new LinearLayout.LayoutParams(-2, -2)
            : new LinearLayout.LayoutParams(0, -2, 1));
        select.setOnClickListener(v -> pick("application/zip", IMPORT_ZIP));
        selectDisc = action("Import BIN/CUE", false);
        LinearLayout.LayoutParams discSize = columns ? new LinearLayout.LayoutParams(-2, -2)
                : new LinearLayout.LayoutParams(0, -2, 1);
        discSize.leftMargin = dp(8);
        buttons.addView(selectDisc, discSize);
        selectDisc.setOnClickListener(v -> {
            selectedCue = null;
            Toast.makeText(this, "Select the SLUS-01040 CUE first.", Toast.LENGTH_SHORT).show();
            pick("*/*", PICK_CUE);
        });
        play = action("Play", true);
        LinearLayout.LayoutParams playSize = new LinearLayout.LayoutParams(dp(108), -2);
        playSize.leftMargin = dp(8);
        buttons.addView(play, playSize);
        play.setOnClickListener(v -> {
            String[] args = new String[3 + OPTIONS.length];
            args[0] = new File(getFilesDir(), "assets").getAbsolutePath();
            args[1] = new File(getFilesDir(), "saves").getAbsolutePath();
            args[2] = optionEnabled(0) ? "1" : "0";
            args[3] = Integer.toString(DROP_VALUES[dropIndex()]);
            for (int i = 1; i < OPTIONS.length; ++i)
                args[3 + i] = optionEnabled(i) ? "1" : "0";
            Intent game = new Intent(this, GameActivity.class).putExtra("settings", args);
            startActivityForResult(game, PLAY,
                ActivityOptions.makeBasic().setLaunchDisplayId(Display.DEFAULT_DISPLAY).toBundle());
        });

        LinearLayout options = new LinearLayout(this);
        options.setOrientation(columns ? LinearLayout.HORIZONTAL : LinearLayout.VERTICAL);
        options.setBaselineAligned(false);
        addBelow(layout, options, 10);
        LinearLayout graphics = settingsCard("GRAPHICS");
        LinearLayout gameplay = settingsCard("CONVENIENCE");
        if (columns) {
            options.addView(graphics, new LinearLayout.LayoutParams(0, -1, 1));
            LinearLayout.LayoutParams right = new LinearLayout.LayoutParams(0, -1, 1);
            right.leftMargin = dp(10);
            options.addView(gameplay, right);
        } else {
            options.addView(graphics);
            addBelow(options, gameplay, 10);
        }
        addCheck(graphics, 0);
        Heading loot = new Heading("LOOT", null, 13);
        LinearLayout.LayoutParams lootHeading = new LinearLayout.LayoutParams(-1, dp(24));
        lootHeading.topMargin = dp(8);
        graphics.addView(loot, lootHeading);
        Spinner drops = addDropChoice(graphics);
        CheckBox always = addCheck(graphics, 1);
        drops.setEnabled(!always.isChecked());
        always.setOnCheckedChangeListener((button, checked) -> {
            settings.edit().putBoolean("option1", checked).apply();
            drops.setEnabled(!checked);
        });
        addCheck(graphics, 5);
        for (int i = 2; i <= 4; ++i) addCheck(gameplay, i);
        addCheck(gameplay, 6);
        addCheck(gameplay, COMBO_HELPER);
        addCheck(gameplay, SNOWFLY_GUIDE);
    }

    @Override protected void onStart() {
        super.onStart();
        AssetImport.recover(this);
        updateState();
    }

    @Override protected void onStop() {
        handler.removeCallbacks(refreshImport);
        super.onStop();
    }

    @Override protected void onSaveInstanceState(Bundle state) {
        state.putParcelable("import-cue", selectedCue);
        super.onSaveInstanceState(state);
    }

    private int dp(float value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }

    private LinearLayout stack() {
        LinearLayout stack = new LinearLayout(this);
        stack.setOrientation(LinearLayout.VERTICAL);
        return stack;
    }

    private void addBelow(LinearLayout parent, View child, int gap) {
        LinearLayout.LayoutParams size = new LinearLayout.LayoutParams(-1, -2);
        size.topMargin = dp(gap);
        parent.addView(child, size);
    }

    private LinearLayout settingsCard(String title) {
        LinearLayout card = stack();
        card.setBackground(surface(dp(1), RULE, CARD_TOP, CARD_BOTTOM, false));
        card.setPadding(dp(12), dp(8), dp(12), dp(8));
        card.addView(new Heading(title, null, 13), new LinearLayout.LayoutParams(-1, dp(24)));
        return card;
    }

    private TextView label(String text, int size, int color) {
        TextView label = new TextView(this);
        label.setText(text);
        label.setTextSize(size);
        label.setTypeface(LABEL);
        label.setTextColor(color);
        return label;
    }

    private Button action(String text, boolean primary) {
        Button button = new Button(this);
        button.setText(text);
        button.setAllCaps(false);
        button.setTypeface(LABEL);
        button.setTextSize(16);
        button.setMinWidth(0);
        button.setMinimumHeight(dp(46));
        button.setPadding(dp(12), dp(6), dp(12), dp(6));
        button.setTextColor(new ColorStateList(new int[][]{{-android.R.attr.state_enabled}, {}},
            new int[]{MUTED, primary ? GOLD : INK}));
        int start = primary ? ACTIVE_START : IDLE_START, end = primary ? ACTIVE_END : IDLE_END;
        StateListDrawable colors = new StateListDrawable();
        colors.addState(new int[]{-android.R.attr.state_enabled}, surface(dp(1), RULE, CARD_TOP, DEEP, false));
        colors.addState(new int[]{android.R.attr.state_focused}, surface(dp(1), GOLD, start, end, true));
        colors.addState(new int[]{}, surface(dp(1), primary ? ACTIVE_EDGE : EDGE, start, end, true));
        button.setBackground(new RippleDrawable(ColorStateList.valueOf(0x4064d6cb), colors, null));
        if (primary && art.marker != null) {
            Drawable marker = new BitmapDrawable(getResources(), art.marker);
            marker.setBounds(0, 0, dp(20), dp(20));
            button.setCompoundDrawablesRelative(null, null, marker, null);
        }
        return button;
    }

    private final class Heading extends View {
        private final String text;
        private final Bitmap emblem;
        private final int size;
        private final Paint fallback = new Paint(Paint.ANTI_ALIAS_FLAG);

        Heading(String text, Bitmap emblem, int size) {
            super(LauncherActivity.this);
            this.text = text;
            this.emblem = emblem;
            this.size = size;
            setContentDescription(text);
            if (Build.VERSION.SDK_INT >= 28) setAccessibilityHeading(true);
            fallback.setTypeface(LABEL);
            fallback.setColor(TEAL);
        }

        @Override protected void onDraw(Canvas canvas) {
            int x = emblem == null ? 0 : dp(56);
            if (emblem != null) art.badge(canvas, emblem, dp(12), (getHeight() - dp(32)) / 2f, dp(32));
            float y = (getHeight() - dp(size)) / 2f;
            if (!art.heading(canvas, text, x, y, dp(size), false)) {
                fallback.setTextSize(dp(size));
                canvas.drawText(text, x, y + dp(size), fallback);
            }
        }
    }

    private boolean optionEnabled(int index) {
        return settings.getBoolean("option" + index, index == 0 || index == COMBO_HELPER);
    }

    private CheckBox addCheck(LinearLayout layout, int index) {
        final String key = "option" + index;
        CheckBox option = new CheckBox(this);
        option.setText(OPTIONS[index]);
        option.setTextColor(INK);
        option.setTextSize(16);
        option.setTypeface(LABEL);
        option.setMinHeight(dp(44));
        option.setButtonTintList(new ColorStateList(new int[][]{{android.R.attr.state_checked}, {}},
            new int[]{TEAL, MUTED}));
        StateListDrawable focus = new StateListDrawable();
        focus.addState(new int[]{android.R.attr.state_focused}, surface(dp(1), GOLD, IDLE_START, IDLE_END, true));
        focus.addState(new int[]{}, surface(0, Color.TRANSPARENT, Color.TRANSPARENT, Color.TRANSPARENT, false));
        option.setBackground(new RippleDrawable(ColorStateList.valueOf(0x3064d6cb), focus, null));
        option.setChecked(optionEnabled(index));
        option.setOnCheckedChangeListener((v, checked) -> settings.edit().putBoolean(key, checked).apply());
        layout.addView(option, new LinearLayout.LayoutParams(-1, -2));
        return option;
    }

    private int dropIndex() {
        return Math.max(0, Math.min(settings.getInt("drops", 0), DROP_VALUES.length - 1));
    }

    private Spinner addDropChoice(LinearLayout layout) {
        LinearLayout row = new LinearLayout(this);
        row.setGravity(Gravity.CENTER_VERTICAL);
        layout.addView(row, new LinearLayout.LayoutParams(-1, dp(44)));
        TextView hint = label("Enemy loot chance", 16, INK);
        row.addView(hint, new LinearLayout.LayoutParams(0, -2, 1));
        Spinner choice = new Spinner(this, Spinner.MODE_DROPDOWN);
        choice.setContentDescription(hint.getText());
        choice.setBackgroundTintList(ColorStateList.valueOf(TEAL));
        choice.setPopupBackgroundDrawable(surface(dp(1), EDGE, CARD_TOP, CARD_BOTTOM, false));
        ArrayAdapter<String> adapter = new ArrayAdapter<String>(this, android.R.layout.simple_spinner_item,
            new String[]{"1×", "1.5×", "2×", "3×", "5×", "10×"}) {
            @Override public View getView(int position, View reused, ViewGroup parent) {
                TextView item = (TextView) super.getView(position, reused, parent);
                item.setTextColor(new ColorStateList(new int[][]{{-android.R.attr.state_enabled}, {}},
                    new int[]{MUTED, TEAL}));
                item.setTypeface(LABEL);
                return item;
            }
            @Override public View getDropDownView(int position, View reused, ViewGroup parent) {
                TextView item = (TextView) super.getDropDownView(position, reused, parent);
                item.setTextColor(INK);
                item.setTypeface(LABEL);
                return item;
            }
        };
        adapter.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item);
        choice.setAdapter(adapter);
        choice.setSelection(dropIndex());
        choice.setOnItemSelectedListener(new android.widget.AdapterView.OnItemSelectedListener() {
            @Override public void onNothingSelected(AdapterView<?> parent) {}
            @Override public void onItemSelected(AdapterView<?> parent, android.view.View view, int position, long id) {
                settings.edit().putInt("drops", position).apply();
            }
        });
        row.addView(choice, new LinearLayout.LayoutParams(dp(112), -1));
        return choice;
    }

    private void updateState() {
        handler.removeCallbacks(refreshImport);
        AssetImport.Status progress = AssetImport.status();
        boolean ready = AssetImport.hasAssets(getFilesDir().toPath().resolve("assets"));
        play.setEnabled(ready && !progress.running);
        select.setEnabled(!progress.running);
        selectDisc.setEnabled(!progress.running);
        state.setText(progress.message != null ? progress.message : ready
                ? "Extracted assets ready" : "Import a USA SLUS-01040 BIN/CUE pair or a prepared ZIP.");
        state.setTextColor(progress.failed ? GOLD : ready && !progress.running ? TEAL : MUTED);
        if (progress.running) handler.postDelayed(refreshImport, 200);
    }

    private void pick(String type, int request) {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE);
        if (request == PICK_BIN && selectedCue != null)
            intent.putExtra(DocumentsContract.EXTRA_INITIAL_URI, selectedCue);
        startActivityForResult(intent.setType(type), request);
    }

    @Override protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request == PLAY) {
            if (result == GameActivity.RESULT_QUIT_GAME) finishAndRemoveTask();
            return;
        }
        Uri uri = result == RESULT_OK && data != null ? data.getData() : null;
        if (request == PICK_CUE && uri != null) {
            selectedCue = uri;
            Toast.makeText(this, "Select the BIN named in your CUE.", Toast.LENGTH_SHORT).show();
            pick("*/*", PICK_BIN);
            return;
        }
        if (uri != null && request == IMPORT_ZIP) AssetImport.start(this, uri, null);
        if (request == PICK_BIN) {
            if (uri != null && selectedCue != null) AssetImport.start(this, uri, selectedCue);
            selectedCue = null;
        }
        updateState();
    }
}
