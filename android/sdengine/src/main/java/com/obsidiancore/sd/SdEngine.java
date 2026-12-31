package com.obsidiancore.sd;

/**
 * On-device image generation (stable-diffusion.cpp, CPU only) for the Obsidian AI app.
 *
 * A single model stays loaded between pictures: {@link #loadModel} once, then {@link #generate}
 * per prompt. Everything here is blocking and must be called from a worker thread; progress
 * arrives on the calling thread through {@link Progress}.
 */
public final class SdEngine {

    /** Progress of one sampling pass, values are 1-based steps. */
    public interface Progress {
        void onStep(int step, int steps, float secondsPerStep);
    }

    private static final boolean LOADED;

    static {
        boolean loaded;
        try {
            System.loadLibrary("obsidian_sd");
            loaded = true;
        } catch (Throwable t) {
            loaded = false;
        }
        LOADED = loaded;
    }

    private static volatile Progress progressListener;

    private SdEngine() {
    }

    /**
     * Loads a .gguf/.safetensors diffusion checkpoint (SD 1.5, SD-Turbo, SDXL and friends).
     *
     * @return "OK:..." on success, "ERROR: ..." otherwise.
     */
    /** False when the native engine is missing on this ABI; callers should fall back to a cloud backend. */
    public static boolean isAvailable() {
        return LOADED;
    }

    public static String loadModel(String path, int threads, Progress listener) {
        if (!LOADED) {
            return "ERROR: local engine is not available on this device";
        }
        progressListener = listener;
        try {
            return nativeLoadModel(path, threads, listener);
        } catch (Throwable t) {
            return "ERROR: " + t;
        }
    }

    /**
     * Renders one picture.
     *
     * @return ARGB pixels prefixed with two header ints: {@code [0] = width, [1] = height},
     *         followed by {@code width * height} colours. {@code null} when nothing came back.
     */
    public static int[] generate(String prompt, String negativePrompt, int width, int height,
                                 int steps, float cfg, long seed, String sampler) {
        if (!LOADED) {
            return null;
        }
        try {
            return nativeGenerate(prompt, negativePrompt, width, height, steps, cfg, seed, sampler);
        } catch (Throwable t) {
            return null;
        }
    }

    public static void unload() {
        progressListener = null;
        if (!LOADED) {
            return;
        }
        try {
            nativeFree();
        } catch (Throwable ignored) {
        }
    }

    public static boolean hasModel() {
        if (!LOADED) {
            return false;
        }
        try {
            return nativeIsLoaded();
        } catch (Throwable t) {
            return false;
        }
    }

    public static boolean isBusy() {
        if (!LOADED) {
            return false;
        }
        try {
            return nativeIsBusy();
        } catch (Throwable t) {
            return false;
        }
    }

    public static String systemInfo() {
        if (!LOADED) {
            return "";
        }
        try {
            return nativeSystemInfo();
        } catch (Throwable t) {
            return "";
        }
    }

    // Called from the native progress callback.
    @SuppressWarnings("unused")
    private static void onNativeProgress(int step, int steps, float secondsPerStep) {
        Progress listener = progressListener;
        if (listener != null) {
            listener.onStep(step, steps, secondsPerStep);
        }
    }

    private static native String nativeLoadModel(String path, int threads, Progress listener);

    private static native int[] nativeGenerate(String prompt, String negativePrompt, int width,
                                               int height, int steps, float cfg, long seed,
                                               String sampler);

    private static native void nativeFree();

    private static native boolean nativeIsLoaded();

    private static native boolean nativeIsBusy();

    private static native String nativeSystemInfo();
}
