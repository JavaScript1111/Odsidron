#include <jni.h>
#include <android/log.h>
#include "stable-diffusion.h"

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "ObsidianSD", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "ObsidianSD", __VA_ARGS__)

namespace {

std::mutex g_mutex;
sd_ctx_t *g_ctx = nullptr;
std::string g_loadedPath;
std::atomic<bool> g_busy{false};

JavaVM *g_vm = nullptr;
jobject g_listener = nullptr;
jmethodID g_progressMid = nullptr;

std::string fromJString(JNIEnv *env, jstring js) {
    if (!js) return {};
    const char *chars = env->GetStringUTFChars(js, nullptr);
    if (!chars) return {};
    std::string out(chars);
    env->ReleaseStringUTFChars(js, chars);
    return out;
}

void setProgressListener(JNIEnv *env, jobject listener) {
    if (g_listener) {
        env->DeleteGlobalRef(g_listener);
        g_listener = nullptr;
    }
    g_progressMid = nullptr;
    if (!listener) return;
    jclass cls = env->GetObjectClass(listener);
    jmethodID mid = env->GetMethodID(cls, "onStep", "(IIF)V");
    env->DeleteLocalRef(cls);
    if (!mid) return;
    g_listener = env->NewGlobalRef(listener);
    g_progressMid = mid;
}

JNIEnv *attachEnv(bool &attached) {
    attached = false;
    if (!g_vm) return nullptr;
    JNIEnv *env = nullptr;
    jint res = g_vm->GetEnv((void **) &env, JNI_VERSION_1_6);
    if (res == JNI_OK && env) return env;
    if (g_vm->AttachCurrentThread(&env, nullptr) != JNI_OK) return nullptr;
    attached = true;
    return env;
}

void progressCallback(int step, int steps, float seconds, void * /*data*/) {
    if (!g_listener || !g_progressMid) return;
    bool attached = false;
    JNIEnv *env = attachEnv(attached);
    if (!env) return;
    env->CallVoidMethod(g_listener, g_progressMid, step, steps, seconds);
    if (env->ExceptionCheck()) env->ExceptionClear();
    if (attached) g_vm->DetachCurrentThread();
}

void logCallback(enum sd_log_level_t level, const char *text, void * /*data*/) {
    if (!text) return;
    if (level >= SD_LOG_ERROR) {
        LOGE("%s", text);
    } else if (level >= SD_LOG_WARN) {
        LOGI("warn: %s", text);
    }
}

void freeContextLocked() {
    if (g_ctx) {
        free_sd_ctx(g_ctx);
        g_ctx = nullptr;
    }
    g_loadedPath.clear();
}

} // namespace

extern "C" JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM *vm, void * /*reserved*/) {
    g_vm = vm;
    return JNI_VERSION_1_6;
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_obsidiancore_sd_SdEngine_nativeLoadModel(
    JNIEnv *env, jclass, jstring jPath, jint nThreads, jobject jListener) {

    std::lock_guard<std::mutex> lk(g_mutex);
    if (g_busy.load()) return env->NewStringUTF("ERROR: still generating");

    setProgressListener(env, jListener);
    sd_set_log_callback(logCallback, nullptr);
    sd_set_progress_callback(progressCallback, nullptr);

    freeContextLocked();

    std::string path = fromJString(env, jPath);
    if (path.empty()) return env->NewStringUTF("ERROR: empty model path");

    sd_ctx_params_t params;
    sd_ctx_params_init(&params);
    params.model_path            = path.c_str();
    params.n_threads             = nThreads > 0 ? (int) nThreads : sd_get_num_physical_cores();
    params.vae_decode_only       = true;
    params.free_params_immediately = false; // keep the weights for the next picture
    params.enable_mmap           = true;  // 1.5 GB checkpoints should not be copied to RAM
    params.wtype                 = SD_TYPE_COUNT; // pick from the file itself
    params.rng_type              = STD_DEFAULT_RNG;

    LOGI("loading model %s (threads=%d)", path.c_str(), params.n_threads);
    sd_ctx_t *ctx = new_sd_ctx(&params);
    if (!ctx) {
        LOGE("new_sd_ctx failed for %s", path.c_str());
        return env->NewStringUTF("ERROR: cannot load this model file");
    }
    g_ctx = ctx;
    g_loadedPath = path;

    std::string info = "OK:" + path + " (threads=" + std::to_string(params.n_threads) + ")";
    LOGI("loaded %s", info.c_str());
    return env->NewStringUTF(info.c_str());
}

extern "C" JNIEXPORT jintArray JNICALL
Java_com_obsidiancore_sd_SdEngine_nativeGenerate(
    JNIEnv *env, jclass, jstring jPrompt, jstring jNegative,
    jint width, jint height, jint steps, jfloat cfg, jlong seed, jstring jSampler) {

    std::lock_guard<std::mutex> lk(g_mutex);
    if (!g_ctx) return nullptr;
    if (g_busy.exchange(true)) return nullptr;

    std::string prompt   = fromJString(env, jPrompt);
    std::string negative = fromJString(env, jNegative);
    std::string sampler  = fromJString(env, jSampler);

    sd_img_gen_params_t params;
    sd_img_gen_params_init(&params);
    params.prompt          = prompt.c_str();
    params.negative_prompt = negative.empty() ? nullptr : negative.c_str();
    params.width           = (int) width;
    params.height          = (int) height;
    params.seed            = (int64_t) seed;
    params.batch_count     = 1;
    params.sample_params.sample_steps   = steps > 0 ? (int) steps : 20;
    params.sample_params.guidance.txt_cfg = cfg > 0.f ? (float) cfg : 7.f;

    if (!sampler.empty()) {
        enum sample_method_t method = str_to_sample_method(sampler.c_str());
        if (method != SAMPLE_METHOD_COUNT) {
            params.sample_params.sample_method = method;
        }
    }
    if (params.sample_params.sample_method == SAMPLE_METHOD_COUNT) {
        params.sample_params.sample_method = sd_get_default_sample_method(g_ctx);
    }
    if (params.sample_params.scheduler == SCHEDULER_COUNT) {
        params.sample_params.scheduler =
            sd_get_default_scheduler(g_ctx, params.sample_params.sample_method);
    }

    LOGI("generate %dx%d steps=%d cfg=%.2f seed=%lld", (int) width, (int) height,
         (int) params.sample_params.sample_steps, (double) params.sample_params.guidance.txt_cfg,
         (long long) params.seed);

    sd_image_t *images = generate_image(g_ctx, &params);
    g_busy.store(false);
    if (!images) {
        LOGE("generate_image returned null");
        return nullptr;
    }

    // Hand the first picture to Java as ARGB pixels, then free everything the
    // library allocated (documented as free() on each data pointer and the array).
    sd_image_t first = images[0];
    jintArray out = nullptr;
    if (first.data && first.width > 0 && first.height > 0) {
        const int w = (int) first.width;
        const int h = (int) first.height;
        const int channels = first.channel > 0 ? (int) first.channel : 3;
        std::vector<jint> pixels((size_t) w * h + 2);
        pixels[0] = w;
        pixels[1] = h;
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const uint8_t *p = first.data + ((size_t) y * w + x) * channels;
                const jint r = channels >= 3 ? p[0] : p[0];
                const jint g = channels >= 3 ? p[1] : p[0];
                const jint b = channels >= 3 ? p[2] : p[0];
                pixels[2 + (size_t) y * w + x] = (jint) (0xFF000000u | (r << 16) | (g << 8) | b);
            }
        }
        jintArray arr = env->NewIntArray((jsize) pixels.size());
        if (arr) {
            env->SetIntArrayRegion(arr, 0, (jsize) pixels.size(), pixels.data());
            out = arr;
        }
    }

    const int count = params.batch_count > 0 ? params.batch_count : 1;
    for (int i = 0; i < count; ++i) {
        if (images[i].data) free(images[i].data);
    }
    free(images);
    return out;
}

extern "C" JNIEXPORT void JNICALL
Java_com_obsidiancore_sd_SdEngine_nativeFree(JNIEnv *env, jclass) {
    std::lock_guard<std::mutex> lk(g_mutex);
    freeContextLocked();
    setProgressListener(env, nullptr);
    sd_set_progress_callback(nullptr, nullptr);
}

extern "C" JNIEXPORT jboolean JNICALL
Java_com_obsidiancore_sd_SdEngine_nativeIsLoaded(JNIEnv *, jclass) {
    return g_ctx != nullptr ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jboolean JNICALL
Java_com_obsidiancore_sd_SdEngine_nativeIsBusy(JNIEnv *, jclass) {
    return g_busy.load() ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_obsidiancore_sd_SdEngine_nativeSystemInfo(JNIEnv *env, jclass) {
    const char *info = sd_get_system_info();
    return env->NewStringUTF(info ? info : "");
}
