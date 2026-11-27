package org.rooddouble;

import android.content.Context;
import android.database.Cursor;
import android.net.Uri;
import android.provider.OpenableColumns;
import android.util.Log;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.security.MessageDigest;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Comparator;
import java.util.Locale;
import java.util.regex.Matcher;
import java.util.regex.Pattern;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

final class AssetImport {
    private static final long DISC_BYTES = 750643152L;
    private static final String DISC_SHA256 =
            "25221D7F8FDB2C4490AF12D9E82F0E58BDD6ACB43387F9082B3C5E79DFE090C0";
    private static final Pattern CUE_FILE = Pattern.compile(
            "FILE\\s+(?:\"([^\"]+)\"|(\\S+))\\s+BINARY", Pattern.CASE_INSENSITIVE);
    private static final int BUFFER_SIZE = 128 * 1024;

    static final class Status {
        final boolean running, failed;
        final String message;

        Status(boolean running, boolean failed, String message) {
            this.running = running;
            this.failed = failed;
            this.message = message;
        }
    }

    private static volatile Status status = new Status(false, false, null);

    static Status status() { return status; }

    static boolean hasAssets(Path path) {
        return Files.isRegularFile(path.resolve("files.tsv")) &&
                Files.isRegularFile(path.resolve("disc/BATTLE/BATTLE.PRG"));
    }

    static synchronized void recover(Context context) {
        if (status.running) return;
        try {
            restorePrevious(context.getFilesDir().toPath());
        } catch (IOException error) {
            status = new Status(false, true, "Could not restore assets. " + error.getMessage());
        }
    }

    static synchronized void start(Context context, Uri source, Uri cue) {
        if (status.running) return;
        Context app = context.getApplicationContext();
        publish(cue == null ? "Importing assets ZIP…" : "Reading CUE…");
        new Thread(() -> {
            try {
                install(app, source, cue);
                status = new Status(false, false, null);
            } catch (Exception | LinkageError error) {
                Log.e("RoodDouble", "Asset import failed", error);
                status = new Status(false, true, "Import failed. " + error.getMessage());
            }
        }, "Rood Double asset import").start();
    }

    private static void publish(String message) {
        status = new Status(true, false, message);
    }

    private static void restorePrevious(Path root) throws IOException {
        Path installed = root.resolve("assets");
        Path previous = root.resolve("asset-previous");
        if (!Files.exists(installed) && Files.exists(previous)) Files.move(previous, installed);
    }

    private static void install(Context context, Uri source, Uri cue) throws Exception {
        Path root = context.getFilesDir().toPath();
        Path temporary = root.resolve("asset-import");
        Path installed = root.resolve("assets");
        Path backup = root.resolve("asset-previous");
        restorePrevious(root);
        deleteTree(temporary);
        Files.createDirectory(temporary);
        try {
            Path prepared = temporary.resolve("prepared");
            Files.createDirectory(prepared);
            if (cue == null) {
                unpackZip(context, source, prepared);
                if (!hasAssets(prepared)) prepared = prepared.resolve("assets");
            } else {
                String expectedName = cueImageName(context, cue);
                verifyBin(context, source, expectedName, temporary.resolve("input.bin"));
                String tool = new File(context.getApplicationInfo().nativeLibraryDir,
                        "libffmpeg.so").getAbsolutePath();
                if (!new File(tool).canExecute()) throw new IOException("The disc media converter is missing.");
                System.loadLibrary("rood");
                String error = extractDisc(temporary.resolve("input.bin").toString(),
                        prepared.toString(), tool);
                if (error != null) throw new IOException(error);
            }
            if (!hasAssets(prepared)) throw new IOException("Expected files.tsv and disc/BATTLE/BATTLE.PRG.");
            publish("Installing prepared assets…");
            deleteTree(backup);
            if (Files.exists(installed)) Files.move(installed, backup);
            try {
                Files.move(prepared, installed);
            } catch (IOException error) {
                try {
                    restorePrevious(root);
                } catch (IOException restoreError) {
                    error.addSuppressed(restoreError);
                }
                throw error;
            }
            clean(backup);
        } finally {
            clean(temporary);
        }
    }

    private static InputStream open(Context context, Uri uri) throws IOException {
        InputStream source = context.getContentResolver().openInputStream(uri);
        if (source == null) throw new IOException("The selected file could not be opened.");
        return source;
    }

    private static void unpackZip(Context context, Uri uri, Path stage) throws IOException {
        long total = 0;
        int files = 0;
        try (ZipInputStream zip = new ZipInputStream(new BufferedInputStream(open(context, uri)))) {
            byte[] buffer = new byte[BUFFER_SIZE];
            for (ZipEntry entry; (entry = zip.getNextEntry()) != null; ) {
                if (++files > 100_000) throw new IOException("The ZIP contains too many entries.");
                Path dest = stage.resolve(entry.getName()).normalize();
                if (!dest.startsWith(stage) || dest.equals(stage)) throw new IOException("Invalid ZIP path.");
                if (entry.isDirectory()) { Files.createDirectories(dest); continue; }
                Files.createDirectories(dest.getParent());
                try (OutputStream output = Files.newOutputStream(dest, StandardOpenOption.CREATE_NEW)) {
                    for (int n; (n = zip.read(buffer)) != -1; ) {
                        total += n;
                        if (total > 8L * 1024 * 1024 * 1024)
                            throw new IOException("The asset ZIP exceeds 8 GB after extraction.");
                        output.write(buffer, 0, n);
                    }
                }
            }
        }
    }

    private static String cueImageName(Context context, Uri cue) throws IOException {
        final int limit = 64 * 1024;
        ByteArrayOutputStream bytes = new ByteArrayOutputStream();
        byte[] buffer = new byte[4096];
        try (InputStream input = open(context, cue)) {
            for (int n; (n = input.read(buffer)) != -1; ) {
                if (n > limit - bytes.size()) throw new IOException("The CUE file exceeds 64 KB.");
                bytes.write(buffer, 0, n);
            }
        }
        String text = new String(bytes.toByteArray(), StandardCharsets.UTF_8);
        if (text.startsWith("\uFEFF")) text = text.substring(1);
        if (text.indexOf('\0') >= 0) throw new IOException("Save the CUE as UTF-8 text.");
        String file = null;
        boolean track = false, index = false;
        for (String line : text.split("\\r?\\n")) {
            line = line.trim();
            if (line.isEmpty()) continue;
            String[] words = line.split("\\s+");
            String command = words[0].toUpperCase(Locale.ROOT);
            switch (command) {
                case "FILE":
                    Matcher match = CUE_FILE.matcher(line);
                    if (file != null || !match.matches())
                        throw new IOException("Use a CUE with one FILE entry for a BIN.");
                    file = match.group(1) != null ? match.group(1) : match.group(2);
                    if (!file.toLowerCase(Locale.ROOT).endsWith(".bin") ||
                            file.indexOf('/') >= 0 || file.indexOf('\\') >= 0)
                        throw new IOException("The CUE should reference a BIN filename beside it.");
                    break;
                case "TRACK":
                    if (file == null || track || words.length != 3 ||
                            !words[1].matches("0?1") || !words[2].equalsIgnoreCase("MODE2/2352"))
                        throw new IOException("Use a single-track MODE2/2352 disc image.");
                    track = true;
                    break;
                case "INDEX":
                    if (!track || index || words.length != 3 ||
                            !words[1].matches("0?1") || !words[2].equals("00:00:00"))
                        throw new IOException("The CUE must contain INDEX 01 00:00:00.");
                    index = true;
                    break;
                case "REM":
                case "TITLE":
                case "PERFORMER":
                case "SONGWRITER":
                case "CATALOG":
                    break;
                default:
                    throw new IOException("Unsupported CUE directive " + command + ".");
            }
        }
        if (!index) throw new IOException("Choose the CUE from your USA SLUS-01040 BIN/CUE pair.");
        return file;
    }

    private static void verifyBin(Context context, Uri bin, String expectedName, Path copy) throws Exception {
        try (Cursor info = context.getContentResolver().query(bin,
                new String[]{OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE}, null, null, null)) {
            if (info != null && info.moveToFirst()) {
                int name = info.getColumnIndex(OpenableColumns.DISPLAY_NAME);
                if (name >= 0 && !info.isNull(name) && !expectedName.equalsIgnoreCase(info.getString(name)))
                    throw new IOException("Select " + expectedName + ", the BIN named in the CUE.");
                int size = info.getColumnIndex(OpenableColumns.SIZE);
                long reportedSize = size >= 0 && !info.isNull(size) ? info.getLong(size) : -1;
                if (reportedSize > 0 && reportedSize != DISC_BYTES)
                    throw new IOException("The BIN size does not match the USA SLUS-01040 disc.");
            }
        }
        MessageDigest checksum = MessageDigest.getInstance("SHA-256");
        long total = 0;
        int progress = -1;
        try (InputStream input = open(context, bin); OutputStream output = Files.newOutputStream(copy)) {
            byte[] buffer = new byte[BUFFER_SIZE];
            for (int n; (n = input.read(buffer)) != -1; ) {
                total += n;
                if (total > DISC_BYTES) throw new IOException("The BIN is larger than the supported disc.");
                checksum.update(buffer, 0, n);
                output.write(buffer, 0, n);
                int percent = (int) (total * 100 / DISC_BYTES);
                if (percent != progress) {
                    publish("Verifying BIN… " + percent + "%");
                    progress = percent;
                }
            }
        }
        StringBuilder hash = new StringBuilder(64);
        for (byte digit : checksum.digest())
            hash.append(Character.forDigit((digit >>> 4) & 15, 16))
                    .append(Character.forDigit(digit & 15, 16));
        if (total != DISC_BYTES || !DISC_SHA256.equalsIgnoreCase(hash.toString()))
            throw new IOException("BIN checksum mismatch. Use an unmodified USA SLUS-01040 dump.");
    }

    private static native String extractDisc(String bin, String prepared, String tool);

    // Called from the import worker through JNI.
    private static void extractProgress(int percent) {
        publish("Extracting disc assets… " + percent + "%");
    }

    private static String convertMedia(String tool, String source, String destination, boolean movie) {
        String stage = movie ? "Converting the intro movie…" : "Converting streamed audio…";
        publish(stage);
        ArrayList<String> args = new ArrayList<>(Arrays.asList(tool, "-nostdin", "-hide_banner",
                "-loglevel", "error", "-progress", "pipe:1", "-nostats",
                "-y", "-f", "psxstr", "-i", source));
        if (movie) {
            args.addAll(Arrays.asList("-map", "0:v:0", "-map", "0:a:0", "-c:v", "libaom-av1",
                    "-usage", "realtime", "-cpu-used", "8", "-row-mt", "1", "-threads:v", "4", "-crf", "18",
                    "-b:v", "0", "-pix_fmt", "yuv420p", "-color_range", "pc", "-colorspace", "bt470bg"));
        } else {
            args.addAll(Arrays.asList("-map", "0:a:0"));
        }
        args.addAll(Arrays.asList("-c:a", "flac", destination));
        try {
            Process converter = new ProcessBuilder(args).redirectErrorStream(true).start();
            StringBuilder log = new StringBuilder();
            try (BufferedReader input = new BufferedReader(new InputStreamReader(
                    converter.getInputStream(), StandardCharsets.UTF_8))) {
                for (String line; (line = input.readLine()) != null; ) {
                    if (line.startsWith("out_time=") && line.length() >= 17)
                        publish(stage + " " + line.substring(9, 17) + " processed");
                    if (log.length() > 8192) log.delete(0, log.length() - 8192);
                    log.append(line).append('\n');
                }
                if (converter.waitFor() == 0) return null;
                Log.e("RoodDouble", "Disc media conversion: " + log.toString().trim());
                return movie ? "Could not convert the intro movie." : "Could not convert streamed audio.";
            } finally {
                converter.destroy();
            }
        } catch (IOException error) {
            return "Could not run the disc media converter. " + error.getMessage();
        } catch (InterruptedException interrupted) {
            Thread.currentThread().interrupt();
            return "Disc import was interrupted.";
        }
    }

    private static void deleteTree(Path root) throws IOException {
        if (!Files.exists(root)) return;
        try (java.util.stream.Stream<Path> files = Files.walk(root)) {
            for (Path file : (Iterable<Path>) files.sorted(Comparator.reverseOrder())::iterator)
                Files.delete(file);
        }
    }

    private static void clean(Path path) {
        try {
            deleteTree(path);
        } catch (IOException error) {
            Log.w("RoodDouble", "Could not remove temporary import files", error);
        }
    }
}
