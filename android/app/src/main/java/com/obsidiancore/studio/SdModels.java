package com.obsidiancore.studio;

import android.content.Context;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.Locale;
import java.util.concurrent.atomic.AtomicBoolean;

/**
 * Local (on-device) image models: the catalogue, what is already downloaded and the downloader.
 *
 * Unlike {@link ModelCatalog} these files are single-file diffusion checkpoints
 * (.gguf / .safetensors / .ckpt) - they are not GGUF "magic" checked, but their size and
 * progress are reported the same way so the UI can share the pattern.
 */
final class SdModels {

    static final class ImageModel {
        final String id;
        final String title;
        final String subtitle;
        final String filename;
        final String url;
        final long bytes;
        final int steps;
        final float cfg;

        ImageModel(String id, String title, String subtitle, String filename, String url,
                   long bytes, int steps, float cfg) {
            this.id = id;
            this.title = title;
            this.subtitle = subtitle;
            this.filename = filename;
            this.url = url;
            this.bytes = bytes;
            this.steps = steps;
            this.cfg = cfg;
        }
    }

    private SdModels() {
    }

    /** Checkpoints that fit a phone: 512px, single file, no separate CLIP/VAE downloads. */
    static final List<ImageModel> CATALOG = Arrays.asList(
        new ImageModel(
            "sd15_q4",
            "Stable Diffusion 1.5 (Q4_0)",
            "1.6 GB - classic 512px model, 20 steps, CFG 7",
            "stable-diffusion-v1-5-pruned-emaonly-Q4_0.gguf",
            "https://huggingface.co/second-state/stable-diffusion-v1-5-GGUF/resolve/main/"
                + "stable-diffusion-v1-5-pruned-emaonly-Q4_0.gguf",
            1_570_000_000L, 20, 7.0f
        ),
        new ImageModel(
            "sd_turbo_q8",
            "SD-Turbo (Q8_0)",
            "2.0 GB - 4 steps, the fastest option on a phone",
            "sd_turbo-f16-q8_0.gguf",
            "https://huggingface.co/Green-Sky/SD-Turbo-GGUF/resolve/main/sd_turbo-f16-q8_0.gguf",
            2_020_000_000L, 4, 1.0f
        )
    );

    static File modelsDir(Context ctx) {
        File dir = new File(ctx.getFilesDir(), "image_models");
        if (!dir.exists()) dir.mkdirs();
        return dir;
    }

    static boolean isModelFile(String name) {
        if (name == null) return false;
        String lower = name.toLowerCase(Locale.US);
        return lower.endsWith(".gguf") || lower.endsWith(".safetensors") || lower.endsWith(".ckpt");
    }

    static List<File> installed(Context ctx) {
        List<File> out = new ArrayList<>();
        File[] files = modelsDir(ctx).listFiles();
        if (files == null) return out;
        Arrays.sort(files, (a, b) -> a.getName().compareToIgnoreCase(b.getName()));
        for (File f : files) {
            if (f.isFile() && isModelFile(f.getName()) && !f.getName().endsWith(".part")) {
                out.add(f);
            }
        }
        return out;
    }

    static boolean isInstalled(Context ctx, ImageModel model) {
        File file = new File(modelsDir(ctx), model.filename);
        return file.isFile() && file.length() > 1024L * 1024L;
    }

    static String humanSize(long bytes) {
        if (bytes <= 0) return "?";
        double mb = bytes / (1024.0 * 1024.0);
        if (mb >= 1024) {
            return String.format(Locale.US, "%.1f GB", mb / 1024.0);
        }
        return String.format(Locale.US, "%.0f MB", mb);
    }

    /**
     * Downloads one checkpoint into the image model folder, following redirects (HuggingFace
     * answers with a 302 to its CDN) and reporting progress at most four times a second.
     */
    static File download(Context ctx, ImageModel model, AtomicBoolean cancel,
                         ModelCatalog.DownloadListener listener) throws IOException {
        File dir = modelsDir(ctx);
        File target = new File(dir, model.filename);
        File part = new File(dir, model.filename + ".part");
        if (part.exists() && !part.delete()) {
            throw new IOException("Cannot clear the previous partial download");
        }

        String currentUrl = model.url;
        HttpURLConnection conn = null;
        for (int hop = 0; hop < 6; hop++) {
            conn = (HttpURLConnection) new URL(currentUrl).openConnection();
            conn.setInstanceFollowRedirects(false);
            conn.setConnectTimeout(20000);
            conn.setReadTimeout(120000);
            conn.setRequestProperty("User-Agent", "ObsidianAI-Android/3.3");
            int code = conn.getResponseCode();
            if (code == 301 || code == 302 || code == 303 || code == 307 || code == 308) {
                String location = conn.getHeaderField("Location");
                conn.disconnect();
                if (location == null || location.isEmpty()) {
                    throw new IOException("Redirect without Location");
                }
                currentUrl = location;
                continue;
            }
            if (code >= 400) {
                conn.disconnect();
                throw new IOException("HTTP " + code + " downloading " + model.filename);
            }
            break;
        }
        if (conn == null) throw new IOException("Failed to connect");

        long total = conn.getContentLengthLong();
        if (total <= 0) total = model.bytes;
        long downloaded = 0;
        long lastReport = 0;
        byte[] buf = new byte[262144];
        try (InputStream in = conn.getInputStream(); FileOutputStream out = new FileOutputStream(part)) {
            int n;
            while ((n = in.read(buf)) >= 0) {
                if (cancel != null && cancel.get()) {
                    throw new IOException("Download cancelled");
                }
                out.write(buf, 0, n);
                downloaded += n;
                long now = System.currentTimeMillis();
                if (listener != null && (now - lastReport >= 250 || downloaded == total)) {
                    lastReport = now;
                    listener.onProgress(downloaded, total,
                        ModelCatalog.formatProgress(downloaded, total));
                }
            }
        } catch (IOException e) {
            part.delete();
            throw e;
        } finally {
            conn.disconnect();
        }

        if (target.exists() && !target.delete()) {
            part.delete();
            throw new IOException("Cannot replace the old model file");
        }
        if (!part.renameTo(target)) {
            part.delete();
            throw new IOException("Cannot finalize the model file");
        }
        return target;
    }
}
