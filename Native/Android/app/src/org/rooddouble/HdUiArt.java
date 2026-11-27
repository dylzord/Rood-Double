package org.rooddouble;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.util.Log;
import java.io.BufferedReader;
import java.io.IOException;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;

final class HdUiArt {
    private static final String DIRECTORY = "hd-ui/";

    private HdUiArt() {}

    static String[] list(Context context) {
        try (InputStream index = context.getAssets().open(DIRECTORY + "index.txt");
             BufferedReader reader = new BufferedReader(new InputStreamReader(index, StandardCharsets.US_ASCII))) {
            ArrayList<String> files = new ArrayList<>();
            for (String file; (file = reader.readLine()) != null; ) files.add(file);
            return files.toArray(new String[0]);
        } catch (IOException error) {
            Log.w("RoodDouble", "Could not list HD UI textures", error);
            return new String[0];
        }
    }

    static int[] pixels(Context context, String name, int width, int height) {
        Bitmap image = open(context, name);
        if (image == null) return null;
        try {
            return image.getWidth() == width && image.getHeight() == height ? copyPixels(image) : null;
        } finally {
            image.recycle();
        }
    }

    static Bitmap panelImage(Context context, String[] files, String hash, String palette) {
        String prefix = "texpage-STP4-" + hash + "-" + palette + "-";
        for (String file : files) {
            if (!file.startsWith(prefix)) continue;
            Bitmap source = open(context, file);
            if (source == null) return null;
            try {
                int[] pixels = copyPixels(source);
                // This pack stores the PS1 semitransparent flag as alpha 128.
                // On the independent lower panel, draw that artwork at full opacity.
                for (int i = 0; i < pixels.length; ++i) {
                    int coverage = Math.min(255, 2 * (pixels[i] >>> 24));
                    pixels[i] = (pixels[i] & 0xffffff) | (coverage << 24);
                }
                return Bitmap.createBitmap(pixels, source.getWidth(), source.getHeight(), Bitmap.Config.ARGB_8888);
            } finally {
                source.recycle();
            }
        }
        return null;
    }

    private static int[] copyPixels(Bitmap image) {
        int width = image.getWidth(), height = image.getHeight();
        int[] pixels = new int[width * height];
        image.getPixels(pixels, 0, width, 0, 0, width, height);
        return pixels;
    }

    private static Bitmap open(Context context, String name) {
        try (InputStream stream = context.getAssets().open(DIRECTORY + name)) {
            BitmapFactory.Options options = new BitmapFactory.Options();
            options.inPremultiplied = false;
            options.inPreferredConfig = Bitmap.Config.ARGB_8888;
            return BitmapFactory.decodeStream(stream, null, options);
        } catch (IOException error) {
            Log.w("RoodDouble", "Could not read " + name, error);
            return null;
        }
    }

}
