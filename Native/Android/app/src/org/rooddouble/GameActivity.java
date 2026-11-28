package org.rooddouble;

import android.app.Presentation;
import android.content.Context;
import android.hardware.display.DisplayManager;
import android.os.Bundle;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.view.Display;
import android.view.View;
import android.view.WindowManager;
import android.widget.FrameLayout;
import org.libsdl.app.SDLActivity;

public final class GameActivity extends SDLActivity implements DisplayManager.DisplayListener {
    static final int RESULT_QUIT_GAME = RESULT_FIRST_USER;
    private static final int NATIVE_QUIT_GAME = 2;
    private final Handler handler = new Handler(Looper.getMainLooper());
    private DisplayManager displays;
    private Presentation lower;
    private PanelView panel;
    private FrameLayout lowerLayout;
    private GearView gear;
    private int gearRevision = -1;
    private ComboView combo;
    private int comboRevision = -1;
    private LootGearView lootGear;
    private int lootGearRevision;
    private int displayId = -1;
    private boolean active;
    private volatile boolean quitGame;
    private final String[] targetLabels = new String[2];
    private final int[] gearMeta = new int[4];
    private final int[] gearRows = new int[100 * GearView.ROW_VALUES];
    private final String[] comboItemNames = new String[ComboView.ITEM_COUNT];
    private final String[] lootGearNames = new String[LootGearView.SLOT_COUNT];
    private final int[] lootGearFields = new int[LootGearView.SLOT_COUNT * LootGearView.FIELDS_PER_SLOT];
    private static native void setLowerAttached(boolean shown);
    private static native int[] readPanel(String[] targetLabels);
    private static native void gearCommand(int type, int slot, int index);
    private static native String[] readGear(int revision, int[] meta, int[] rows);
    private static native int[] readCombo(int revision, String[] itemNames);
    private static native int readLootGear(int revision, String[] names, int[] fields);
    @Override protected String[] getLibraries() { return new String[]{"rood"}; }
    @Override protected String[] getArguments() { return getIntent().getStringArrayExtra("settings"); }

    @Override protected void main() {
        int result = nativeRunMain(getMainSharedObject(), getMainFunction(), getArguments());
        if (result == NATIVE_QUIT_GAME) {
            quitGame = true;
            // SDL finishes this activity after native cleanup. Deliver the reason to the launcher.
            setResult(RESULT_QUIT_GAME);
        }
    }

    // Called by the SDL render thread to discover and decode matched PS1 textures.
    public String[] listHdUiTextures() { return HdUiArt.list(this); }
    public int[] decodeHdUiTexture(String name, int width, int height) {
        return HdUiArt.pixels(this, name, width, height);
    }

    private final Runnable redraw = new Runnable() {
        @Override public void run() {
            if (panel == null || !active) return;
            boolean wasLootOpen = lootGear != null;
            updateLootGear();
            int[] values = readPanel(targetLabels);
            panel.update(values, targetLabels[0], targetLabels[1]);
            if (wasLootOpen && lootGear == null) panel.resumeAfterLoot();
            updateGearMenu();
            updateComboHelper();
            handler.postDelayed(this, gear == null ? 100 : 33);
        }
    };

    private void updateLootGear() {
        int revision = readLootGear(lootGearRevision, lootGearNames, lootGearFields);
        if (revision == lootGearRevision) return;
        lootGearRevision = revision;
        if (revision == 0) {
            lowerLayout.removeView(lootGear);
            lootGear = null;
            return;
        }
        if (lootGear == null) {
            panel.suspendForLoot();
            lootGear = new LootGearView(lowerLayout.getContext());
            lootGear.setElevation(1);
            lowerLayout.addView(lootGear, new FrameLayout.LayoutParams(-1, -1));
        }
        lootGear.update(lootGearNames, lootGearFields);
    }

    private void updateGearMenu() {
        String[] names = readGear(gearRevision, gearMeta, gearRows);
        if (names == null) {
            if (gear != null) gear.selectRow(gearMeta[3]);
            return;
        }
        gearRevision = gearMeta[0];
        if (gear != null) lowerLayout.removeView(gear);
        if (gearMeta[1] == GearView.CLOSED) {
            if (gear != null) panel.showTarget();
            gear = null;
            return;
        }
        gear = new GearView(lowerLayout.getContext(), panel.art(), gearMeta[1], gearMeta[2] != 0,
                names, gearRows, GameActivity::gearCommand);
        lowerLayout.addView(gear);
        gear.selectRow(gearMeta[3]);
    }

    private void updateComboHelper() {
        int[] rows = readCombo(comboRevision, comboItemNames);
        if (rows == null) return;
        comboRevision = rows[0];
        if (rows[1] == 0) {
            if (combo != null) {
                lowerLayout.removeView(combo);
                combo = null;
                panel.showAshleyAfterCombo();
                panel.setVisibility(View.VISIBLE);
            }
            return;
        }
        if (combo == null) {
            combo = new ComboView(lowerLayout.getContext(), comboItemNames);
            panel.setVisibility(View.INVISIBLE);
            lowerLayout.addView(combo);
        }
        combo.update(rows);
    }

    @Override public void onCreate(Bundle saved) {
        super.onCreate(saved);
        displays = (DisplayManager) getSystemService(Context.DISPLAY_SERVICE);
        displays.registerDisplayListener(this, handler);
        getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
    }

    @Override protected void onResume() {
        super.onResume();
        active = true;
        attachLower();
    }

    @Override protected void onPause() {
        active = false;
        closeLower();
        super.onPause();
    }

    @Override protected void onDestroy() {
        displays.unregisterDisplayListener(this);
        closeLower();
        super.onDestroy();
        // A fresh game process resets native state before the next launch.
        if (quitGame) android.os.Process.killProcess(android.os.Process.myPid());
    }

    private void closeLower() {
        handler.removeCallbacks(redraw);
        if (lower != null) {
            gearCommand(GearView.CLOSE, 0, 0);
            setLowerAttached(false);
            lower.dismiss();
        }
        panel = null;
        lowerLayout = null;
        gear = null;
        gearRevision = -1;
        combo = null;
        comboRevision = -1;
        lootGear = null;
        lootGearRevision = 0;
        lower = null;
        displayId = -1;
    }

    private void attachLower() {
        if (!active || lower != null) return;
        final int upperId = getWindowManager().getDefaultDisplay().getDisplayId();
        Display[] candidates = displays.getDisplays(DisplayManager.DISPLAY_CATEGORY_PRESENTATION);
        for (Display display : candidates) {
            if (display.getDisplayId() == upperId || display.getState() == Display.STATE_OFF) continue;
            if ("AYN Thor".equals(Build.MODEL)) {
                Display.Mode mode = display.getMode();
                int w = mode.getPhysicalWidth(), h = mode.getPhysicalHeight();
                if (Math.min(w, h) != 1080 || Math.max(w, h) != 1240) continue;
            }
            Presentation candidate = new Presentation(this, display);
            FrameLayout layout = new FrameLayout(candidate.getContext());
            PanelView view = new PanelView(candidate.getContext(),
                    () -> gearCommand(GearView.OPEN, 0, 0));
            layout.addView(view);
            candidate.setContentView(layout);
            candidate.getWindow().addFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE);
            candidate.getWindow().getDecorView().setSystemUiVisibility(
                View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION |
                View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY);
            try {
                candidate.show();
            } catch (WindowManager.InvalidDisplayException rejected) {
                continue;
            }
            lower = candidate;
            panel = view;
            lowerLayout = layout;
            displayId = display.getDisplayId();
            android.util.Log.i("RoodDouble", "Lower panel on display " + displayId);
            setLowerAttached(true);
            handler.post(redraw);
            return;
        }
    }

    @Override public void onDisplayAdded(int id) { attachLower(); }
    @Override public void onDisplayRemoved(int id) {
        if (id == displayId) { closeLower(); attachLower(); }
    }
    @Override public void onDisplayChanged(int id) {
        Display current = displays.getDisplay(id);
        if (id == displayId && (current == null || current.getState() == Display.STATE_OFF)) closeLower();
        attachLower();
    }
}
