package com.obsidiancore.studio;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.net.URLEncoder;
import java.util.ArrayList;
import java.util.Base64;
import java.util.List;
import java.util.Locale;
import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

/**
 * Image generation for the app.
 *
 * Two backends:
 *  - "free"      - Pollinations, keyless: GET /prompt/&lt;text&gt;?width=&amp;height=&amp;model= returns the
 *                  image bytes directly, so the phone needs nothing but the network;
 *  - "openrouter"- the dedicated OpenRouter image API (POST /api/v1/images, models from
 *                  GET /api/v1/images/models) with the user's own key.
 *
 * The class holds no Android types, so every sizing/parsing rule is covered by JVM unit tests.
 */
final class ImageGen {

    static final String POLLINATIONS_BASE = "https://image.pollinations.ai/prompt/";
    static final String POLLINATIONS_MODELS_URL = "https://image.pollinations.ai/models";
    static final String OPENROUTER_IMAGES_URL = "https://openrouter.ai/api/v1/images";
    static final String OPENROUTER_IMAGE_MODELS_URL = "https://openrouter.ai/api/v1/images/models";

    static final int MIN_DIM = 128;
    static final int MAX_DIM = 2048;
    static final int DIM_STEP = 8;

    private ImageGen() {
    }

    static final class ModelOption {
        final String id;
        final String note;

        ModelOption(String id, String note) {
            this.id = id == null ? "" : id;
            this.note = note == null ? "" : note;
        }

        String label() {
            return note.isEmpty() || note.equals(id) ? id : note + "  (" + id + ")";
        }

        @Override
        public String toString() {
            return id;
        }
    }

    /** Size chips shown on the Images tab (width, height). */
    static final int[][] PRESETS = {
        {512, 512}, {768, 768}, {1024, 1024},
        {768, 1024}, {1024, 768},
        {720, 1280}, {1280, 720},
        {512, 768}, {768, 512},
        {1024, 1536}, {1536, 1024}
    };

    /** Ratios the OpenRouter image providers normalise to; anything else is clamped by them. */
    static final String[] RATIOS = {
        "1:1", "16:9", "9:16", "4:3", "3:4", "3:2", "2:3", "4:5", "5:4", "21:9", "9:21"
    };

    // ------------------------------------------------------------------
    // Sizing rules (pure)
    // ------------------------------------------------------------------

    static int clampDimension(int value) {
        int v = Math.max(MIN_DIM, Math.min(MAX_DIM, value));
        int snapped = Math.round(v / (float) DIM_STEP) * DIM_STEP;
        if (snapped < MIN_DIM) snapped = MIN_DIM;
        if (snapped > MAX_DIM) snapped = MAX_DIM;
        return snapped;
    }

    static int gcd(int a, int b) {
        int x = Math.abs(a);
        int y = Math.abs(b);
        while (y != 0) {
            int t = x % y;
            x = y;
            y = t;
        }
        return x == 0 ? 1 : x;
    }

    /** Exact reduced ratio, e.g. 1024x1536 -> "2:3". */
    static String aspectRatioFor(int w, int h) {
        if (w <= 0 || h <= 0) return "1:1";
        int g = gcd(w, h);
        return (w / g) + ":" + (h / g);
    }

    /** Nearest ratio from the provider-supported list. */
    static String nearestAspectRatio(int w, int h) {
        if (w <= 0 || h <= 0) return "1:1";
        double target = w / (double) h;
        String best = "1:1";
        double bestDiff = Double.MAX_VALUE;
        for (String ratio : RATIOS) {
            String[] parts = ratio.split(":");
            double value = Double.parseDouble(parts[0]) / Double.parseDouble(parts[1]);
            double diff = Math.abs(value - target);
            if (diff < bestDiff) {
                bestDiff = diff;
                best = ratio;
            }
        }
        return best;
    }

    /** OpenRouter resolution tier for the requested pixels (long edge decides). */
    static String resolutionTierFor(int w, int h) {
        int longEdge = Math.max(w, h);
        if (longEdge <= 640) return "512";
        if (longEdge <= 896) return "768";
        if (longEdge <= 1280) return "1K";
        if (longEdge <= 1792) return "1.5K";
        if (longEdge <= 2560) return "2K";
        return "4K";
    }

    static final int LOCAL_MIN_DIM = 256;
    static final int LOCAL_MAX_DIM = 1024;
    static final int LOCAL_DIM_STEP = 64;

    /**
     * Local diffusion models decode the latent back to pixels three times, so both edges must be
     * a multiple of 64 and inside 256..1024 - anything else comes back cropped or fails to load.
     */
    static int clampLocalDimension(int value) {
        int v = Math.max(LOCAL_MIN_DIM, Math.min(LOCAL_MAX_DIM, value));
        int snapped = Math.round(v / (float) LOCAL_DIM_STEP) * LOCAL_DIM_STEP;
        if (snapped < LOCAL_MIN_DIM) snapped = LOCAL_MIN_DIM;
        if (snapped > LOCAL_MAX_DIM) snapped = LOCAL_MAX_DIM;
        return snapped;
    }

    static boolean isLocalSizeValid(int w, int h) {
        return w >= LOCAL_MIN_DIM && w <= LOCAL_MAX_DIM && h >= LOCAL_MIN_DIM && h <= LOCAL_MAX_DIM
                && w % LOCAL_DIM_STEP == 0 && h % LOCAL_DIM_STEP == 0;
    }

    static String sizeString(int w, int h) {
        return w + "x" + h;
    }

    static double megapixels(int w, int h) {
        return (w * (double) h) / 1_000_000.0;
    }

    static String pixelsLabel(int w, int h) {
        return String.format(Locale.US, "%d x %d  %s  %.2f MP", w, h,
                nearestAspectRatio(w, h), megapixels(w, h));
    }

    /** Parses "1024x1536", "1024×1536", "1024 1536" or "1024,1536". Null when unreadable. */
    static int[] parseSize(String text) {
        if (text == null) return null;
        String cleaned = text.toLowerCase(Locale.US).trim()
                .replace('×', 'x').replace('*', 'x').replace(',', 'x')
                .replace(' ', 'x');
        String[] parts = cleaned.split("x+");
        if (parts.length < 2) return null;
        try {
            int w = Integer.parseInt(parts[0].trim());
            int h = Integer.parseInt(parts[1].trim());
            if (w <= 0 || h <= 0) return null;
            return new int[]{clampDimension(w), clampDimension(h)};
        } catch (NumberFormatException e) {
            return null;
        }
    }

    // ------------------------------------------------------------------
    // Pollinations (keyless)
    // ------------------------------------------------------------------

    static String encodePathSegment(String text) {
        try {
            // "+" is only correct for query strings; inside a path it must be %20.
            return URLEncoder.encode(text == null ? "" : text, "UTF-8").replace("+", "%20");
        } catch (Exception e) {
            return "";
        }
    }

    static String pollinationsUrl(String prompt, String model, int w, int h, long seed) {
        StringBuilder sb = new StringBuilder(POLLINATIONS_BASE);
        sb.append(encodePathSegment(prompt == null ? "" : prompt.trim()));
        sb.append("?width=").append(w).append("&height=").append(h);
        sb.append("&model=").append(encodePathSegment(model == null ? "" : model));
        if (seed > 0) sb.append("&seed=").append(seed);
        sb.append("&nologo=true");
        return sb.toString();
    }

    static List<ModelOption> parsePollinationsModels(String json) {
        List<ModelOption> out = new ArrayList<>();
        if (json == null) return out;
        try {
            JSONArray arr = new JSONArray(json.trim());
            for (int i = 0; i < arr.length(); i++) {
                Object entry = arr.get(i);
                String id;
                String note = "free";
                if (entry instanceof JSONObject) {
                    JSONObject obj = (JSONObject) entry;
                    id = obj.optString("name", obj.optString("id", ""));
                    note = obj.optString("description", "free");
                } else {
                    id = String.valueOf(entry);
                }
                if (!id.isEmpty()) out.add(new ModelOption(id, note));
            }
        } catch (Exception ignored) {
        }
        return out;
    }

    /** Used when the live list cannot be fetched (ids there rotate, so this is a fallback only). */
    static List<ModelOption> fallbackPollinationsModels() {
        List<ModelOption> out = new ArrayList<>();
        out.add(new ModelOption("sana", "free"));
        out.add(new ModelOption("flux", "free"));
        out.add(new ModelOption("turbo", "free"));
        return out;
    }

    // ------------------------------------------------------------------
    // OpenRouter image API
    // ------------------------------------------------------------------

    static List<ModelOption> parseOpenRouterImageModels(String json) {
        List<ModelOption> out = new ArrayList<>();
        if (json == null) return out;
        try {
            JSONObject root = new JSONObject(json);
            JSONArray arr = root.optJSONArray("data");
            if (arr == null) arr = new JSONArray(json);
            for (int i = 0; i < arr.length(); i++) {
                JSONObject m = arr.optJSONObject(i);
                if (m == null) continue;
                String id = m.optString("id", "");
                if (id.isEmpty()) continue;
                JSONObject arch = m.optJSONObject("architecture");
                if (arch != null) {
                    JSONArray outs = arch.optJSONArray("output_modalities");
                    if (outs != null && outs.toString().indexOf("image") < 0) continue;
                }
                String name = m.optString("name", id);
                if (id.endsWith(":free")) name = "free · " + name;
                out.add(new ModelOption(id, name));
            }
        } catch (Exception ignored) {
        }
        return out;
    }

    /**
     * Request body for POST /api/v1/images. Explicit pixels and aspect_ratio/resolution must not be
     * mixed (several providers answer 400), so exactly one sizing style is sent.
     */
    static JSONObject openRouterImageBody(String model, String prompt, int w, int h,
                                          boolean exactPixels, long seed) {
        JSONObject body = new JSONObject();
        try {
            body.put("model", model == null ? "" : model);
            body.put("prompt", prompt == null ? "" : prompt.trim());
            body.put("n", 1);
            if (exactPixels) {
                body.put("size", sizeString(w, h));
            } else {
                body.put("aspect_ratio", nearestAspectRatio(w, h));
                body.put("resolution", resolutionTierFor(w, h));
            }
            if (seed > 0) body.put("seed", seed);
        } catch (JSONException ignored) {
        }
        return body;
    }

    static byte[] imageBytesFromOpenRouterResponse(String json) throws IOException {
        if (json == null || json.trim().isEmpty()) throw new IOException("Empty image response");
        JSONObject root;
        try {
            root = new JSONObject(json);
        } catch (JSONException e) {
            throw new IOException("Image API returned an unreadable body");
        }
        JSONArray data = root.optJSONArray("data");
        if (data == null || data.length() == 0) {
            String message = root.optString("error", "");
            throw new IOException(message.isEmpty() ? "Image API returned no image" : message);
        }
        JSONObject first = data.optJSONObject(0);
        if (first == null) throw new IOException("Image API returned no image");
        String b64 = first.optString("b64_json", "");
        if (!b64.isEmpty()) {
            try {
                return Base64.getDecoder().decode(b64);
            } catch (IllegalArgumentException e) {
                throw new IOException("Broken base64 image payload");
            }
        }
        String url = first.optString("url", "");
        if (!url.isEmpty()) return httpGetBytes(url, null);
        throw new IOException("Image API returned neither url nor b64_json");
    }

    // ------------------------------------------------------------------
    // Network
    // ------------------------------------------------------------------

    private static HttpURLConnection open(String urlStr, String bearer) throws IOException {
        HttpURLConnection conn = (HttpURLConnection) new URL(urlStr).openConnection();
        conn.setConnectTimeout(20000);
        conn.setReadTimeout(180000);
        conn.setRequestProperty("User-Agent", "ObsidianAI-Android/3.2");
        conn.setRequestProperty("Accept", "*/*");
        if (bearer != null && !bearer.isEmpty()) {
            conn.setRequestProperty("Authorization", "Bearer " + bearer.trim());
        }
        return conn;
    }

    static String readErrorBody(InputStream in) {
        if (in == null) return "";
        try {
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] buf = new byte[4096];
            int n;
            int total = 0;
            while ((n = in.read(buf)) > 0 && total < 65536) {
                out.write(buf, 0, n);
                total += n;
            }
            String body = out.toString("UTF-8");
            try {
                JSONObject obj = new JSONObject(body);
                JSONObject error = obj.optJSONObject("error");
                if (error != null && !error.optString("message").isEmpty()) {
                    return error.optString("message");
                }
                if (!obj.optString("message").isEmpty()) return obj.optString("message");
            } catch (Exception ignored) {
            }
            return body.length() > 300 ? body.substring(0, 300) : body;
        } catch (Exception e) {
            return "";
        }
    }

    static byte[] httpGetBytes(String urlStr, String bearer) throws IOException {
        HttpURLConnection conn = open(urlStr, bearer);
        try {
            int code = conn.getResponseCode();
            if (code < 200 || code >= 300) {
                throw new IOException("HTTP " + code + " " + readErrorBody(conn.getErrorStream()));
            }
            try (InputStream in = conn.getInputStream()) {
                return readAll(in);
            }
        } finally {
            conn.disconnect();
        }
    }

    static String httpGetText(String urlStr, String bearer) throws IOException {
        byte[] bytes = httpGetBytes(urlStr, bearer);
        return new String(bytes, "UTF-8");
    }

    static String httpPostJson(String urlStr, String body, String bearer) throws IOException {
        HttpURLConnection conn = open(urlStr, bearer);
        conn.setRequestMethod("POST");
        conn.setDoOutput(true);
        conn.setRequestProperty("Content-Type", "application/json");
        try {
            byte[] payload = body.getBytes("UTF-8");
            conn.setFixedLengthStreamingMode(payload.length);
            try (java.io.OutputStream out = conn.getOutputStream()) {
                out.write(payload);
            }
            int code = conn.getResponseCode();
            String text;
            try (InputStream in = code >= 200 && code < 300 ? conn.getInputStream() : conn.getErrorStream()) {
                text = in == null ? "" : new String(readAll(in), "UTF-8");
            }
            if (code < 200 || code >= 300) {
                String message = readErrorBody(new java.io.ByteArrayInputStream(text.getBytes("UTF-8")));
                throw new IOException("HTTP " + code + (message.isEmpty() ? "" : ": " + message));
            }
            return text;
        } finally {
            conn.disconnect();
        }
    }

    static byte[] readAll(InputStream in) throws IOException {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        byte[] buf = new byte[16384];
        int n;
        while ((n = in.read(buf)) >= 0) {
            out.write(buf, 0, n);
        }
        return out.toByteArray();
    }

    // ------------------------------------------------------------------
    // Generation entry points
    // ------------------------------------------------------------------

    static byte[] generatePollinations(String prompt, String model, int w, int h, long seed)
            throws IOException {
        return httpGetBytes(pollinationsUrl(prompt, model, w, h, seed), null);
    }

    static byte[] generateOpenRouter(String apiKey, String model, String prompt,
                                     int w, int h, boolean exactPixels, long seed) throws IOException {
        if (apiKey == null || apiKey.trim().isEmpty()) {
            throw new IOException("Add your OpenRouter key first");
        }
        if (model == null || model.trim().isEmpty()) {
            throw new IOException("Pick an image model first");
        }
        String body = openRouterImageBody(model, prompt, w, h, exactPixels, seed).toString();
        try {
            return imageBytesFromOpenRouterResponse(httpPostJson(OPENROUTER_IMAGES_URL, body, apiKey));
        } catch (IOException first) {
            if (!exactPixels) throw first;
            // Some providers reject explicit pixel sizes - retry with aspect ratio + tier.
            String retry = openRouterImageBody(model, prompt, w, h, false, seed).toString();
            try {
                return imageBytesFromOpenRouterResponse(httpPostJson(OPENROUTER_IMAGES_URL, retry, apiKey));
            } catch (IOException second) {
                throw new IOException(first.getMessage() + " | retry: " + second.getMessage());
            }
        }
    }

    static List<ModelOption> fetchPollinationsModels() throws IOException {
        return parsePollinationsModels(httpGetText(POLLINATIONS_MODELS_URL, null));
    }

    static List<ModelOption> fetchOpenRouterImageModels(String apiKey) throws IOException {
        return parseOpenRouterImageModels(httpGetText(OPENROUTER_IMAGE_MODELS_URL, apiKey));
    }

    /** Serialises a model list for the on-device cache ([{id,note}, ...]). */
    static String modelsToJson(List<ModelOption> models) {
        JSONArray arr = new JSONArray();
        if (models != null) {
            for (ModelOption m : models) {
                JSONObject o = new JSONObject();
                try {
                    o.put("id", m.id);
                    o.put("note", m.note);
                } catch (JSONException ignored) {
                }
                arr.put(o);
            }
        }
        return arr.toString();
    }

    static List<ModelOption> modelsFromJson(String json) {
        List<ModelOption> out = new ArrayList<>();
        if (json == null || json.trim().isEmpty()) return out;
        try {
            JSONArray arr = new JSONArray(json);
            for (int i = 0; i < arr.length(); i++) {
                JSONObject o = arr.optJSONObject(i);
                if (o == null) continue;
                String id = o.optString("id", "");
                if (!id.isEmpty()) out.add(new ModelOption(id, o.optString("note", "")));
            }
        } catch (Exception ignored) {
        }
        return out;
    }

    static String validatePrompt(String prompt) {
        if (prompt == null || prompt.trim().isEmpty()) return "Write a prompt first";
        if (prompt.trim().length() < 3) return "Prompt is too short";
        return null;
    }
}
