#include "android.hpp"
#include <SDL3/SDL_system.h>
#include <jni.h>
#include <cstdio>
#include <memory>
#include <unistd.h>
#include <algorithm>
#include <limits>
#include <stdexcept>
#include <string>

namespace retas::android {
namespace {
struct Frame {
    JNIEnv* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    Frame() {
        if (!env)
            throw std::runtime_error("Android JVM unavailable");
        check(env->PushLocalFrame(16) == 0);
    }
    ~Frame() { env->PopLocalFrame(nullptr); }
    std::optional<std::string> text(jbyteArray data) const {
        check();
        if (!data)
            return {};
        auto length = env->GetArrayLength(data);
        check();
        std::string result(length, '\0');
        if (length) {
            env->GetByteArrayRegion(data, 0, length, reinterpret_cast<jbyte*>(result.data()));
            check();
        }
        return result;
    }
    void check(bool valid = true) const {
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            valid = false;
        }
        if (!valid)
            throw std::runtime_error("Android system service unavailable");
    }
};
}  // namespace

void window_presented(int width, int height, bool lock_orientation) noexcept {
    try {
        Frame frame;
        auto* e = frame.env;
        auto host = static_cast<jobject>(SDL_GetAndroidActivity());
        frame.check(host);
        auto call = e->GetMethodID(e->GetObjectClass(host), "windowPresented", "(IIZ)V");
        frame.check(call);
        e->CallVoidMethod(host, call, jint(width), jint(height), jboolean(lock_orientation));
        frame.check();
    } catch (...) {
        // The Activity may already be going away. The Java surface also
        // completes pending callbacks on destruction.
    }
}
std::uint64_t clipboard_revision() {
    Frame frame;
    auto* e = frame.env;
    auto app = static_cast<jobject>(SDL_GetAndroidActivity());
    frame.check(app);
    auto call = e->GetMethodID(e->GetObjectClass(app), "pictureClipboardVersion", "()J");
    frame.check(call);
    const auto value = e->CallLongMethod(app, call);
    frame.check();
    return std::uint64_t(value);
}
std::optional<std::string> clipboard_uri() {
    Frame frame;
    auto* e = frame.env;
    auto app = static_cast<jobject>(SDL_GetAndroidActivity());
    frame.check(app);
    auto call = e->GetMethodID(e->GetObjectClass(app), "pictureClipboardUri", "()[B");
    frame.check(call);
    return frame.text(static_cast<jbyteArray>(e->CallObjectMethod(app, call)));
}
std::vector<std::int32_t> clipboard_bitmap(std::string_view uri) {
    Frame frame;
    auto* e = frame.env;
    auto app = static_cast<jobject>(SDL_GetAndroidActivity());
    frame.check(app && uri.size() <= std::size_t(INT32_MAX));
    auto call = e->GetMethodID(e->GetObjectClass(app), "readClipboardPicture", "([B)[I");
    frame.check(call);
    auto bytes = e->NewByteArray(jsize(uri.size()));
    frame.check(bytes);
    e->SetByteArrayRegion(bytes, 0, jsize(uri.size()), reinterpret_cast<const jbyte*>(uri.data()));
    frame.check();
    auto pixels = static_cast<jintArray>(e->CallObjectMethod(app, call, bytes));
    frame.check(pixels);
    const auto size = e->GetArrayLength(pixels);
    frame.check(size >= 2);
    std::vector<std::int32_t> result(size);
    e->GetIntArrayRegion(pixels, 0, size, result.data());
    frame.check();
    return result;
}
void image_target(std::string_view path, float left, float top, float right, float bottom, bool multiple, bool folders,
                  bool images) {
    Frame frame;
    auto* e = frame.env;
    auto host = static_cast<jobject>(SDL_GetAndroidActivity());
    frame.check(host && path.size() <= std::size_t(INT32_MAX));
    auto call = e->GetMethodID(e->GetObjectClass(host), "imageTarget", "([BFFFFZZZ)V");
    frame.check(call);
    auto bytes = e->NewByteArray(jsize(path.size()));
    frame.check(bytes);
    if (!path.empty())
        e->SetByteArrayRegion(bytes, 0, jsize(path.size()), reinterpret_cast<const jbyte*>(path.data()));
    frame.check();
    e->CallVoidMethod(host, call, bytes, jfloat(left), jfloat(top), jfloat(right), jfloat(bottom), jboolean(multiple),
                      jboolean(folders), jboolean(images));
    frame.check();
}
void choose_images(int source) {
    Frame frame;
    auto* e = frame.env;
    auto host = static_cast<jobject>(SDL_GetAndroidActivity());
    frame.check(host);
    auto call = e->GetMethodID(e->GetObjectClass(host), "chooseImages", "(I)V");
    frame.check(call);
    e->CallVoidMethod(host, call, jint(source));
    frame.check();
}
std::optional<std::string> picked_images() {
    Frame frame;
    auto* e = frame.env;
    auto host = static_cast<jobject>(SDL_GetAndroidActivity());
    frame.check(host);
    auto call = e->GetMethodID(e->GetObjectClass(host), "pickedImages", "()[B");
    frame.check(call);
    return frame.text(static_cast<jbyteArray>(e->CallObjectMethod(host, call)));
}

void choose_csp_folder(bool materials, std::string_view language) {
    Frame frame;
    auto* env = frame.env;
    auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
    frame.check(activity);
    auto type = env->GetObjectClass(activity);
    frame.check(type);
    auto open = env->GetMethodID(type, "chooseCspFolder", "(ZLjava/lang/String;)V");
    frame.check(open);
    const auto locale = language == "ja" ? "japanese" : language == "zh-Hans" ? "chinese_sc" : "english";
    auto name = env->NewStringUTF(locale);
    frame.check(name);
    env->CallVoidMethod(activity, open, static_cast<jboolean>(materials), name);
    frame.check();
}

std::optional<std::string> picked_csp_folder() {
    Frame frame;
    auto* env = frame.env;
    auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
    frame.check(activity);
    auto type = env->GetObjectClass(activity);
    frame.check(type);
    auto poll = env->GetMethodID(type, "pickedCspFolder", "()[B");
    frame.check(poll);
    return frame.text(static_cast<jbyteArray>(env->CallObjectMethod(activity, poll)));
}

std::string csp_folder_title(bool materials) {
    Frame frame;
    auto* env = frame.env;
    auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
    frame.check(activity);
    auto type = env->GetObjectClass(activity);
    frame.check(type);
    auto title = env->GetMethodID(type, "cspFolderTitle", "(Z)[B");
    frame.check(title);
    return frame.text(static_cast<jbyteArray>(env->CallObjectMethod(activity, title, static_cast<jboolean>(materials))))
        .value_or("");
}

std::optional<std::vector<std::uint8_t>> csp_material(std::string_view root, std::string_view file) {
    Frame frame;
    auto* env = frame.env;
    auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
    frame.check(activity);
    auto type = env->GetObjectClass(activity);
    frame.check(type);
    auto read = env->GetMethodID(type, "openCspMaterial", "(Ljava/lang/String;Ljava/lang/String;)I");
    frame.check(read);
    // Both paths come from STAR's private ASCII directory name and the
    // validated CSP member path, never a provider's Unicode display name.
    auto from = env->NewStringUTF(std::string(root).c_str());
    frame.check(from);
    auto member = env->NewStringUTF(std::string(file).c_str());
    frame.check(member);
    const int fd = env->CallIntMethod(activity, read, from, member);
    frame.check();
    if (fd < 0)
        return {};
    std::unique_ptr<std::FILE, decltype(&std::fclose)> input(fdopen(fd, "rb"), std::fclose);
    if (!input) {
        close(fd);
        return {};
    }
    std::vector<std::uint8_t> result;
    std::uint8_t chunk[65536];
    while (auto n = std::fread(chunk, 1, sizeof(chunk), input.get())) {
        if (result.size() + n > 128u * 1024 * 1024)
            throw std::length_error("brush.sut_missing");
        result.insert(result.end(), chunk, chunk + n);
    }
    if (std::ferror(input.get()))
        throw std::runtime_error("brush.sut_missing");
    return result;
}

void export_project(std::string_view path, std::string_view success, std::string_view failure) {
    Frame frame;
    auto* env = frame.env;
    auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
    frame.check(activity);
    auto type = env->GetObjectClass(activity);
    frame.check(type);
    auto start = env->GetMethodID(type, "exportProject", "([B[B[B)V");
    frame.check(start);
    const auto bytes = [&](std::string_view text) {
        if (text.size() > std::size_t(std::numeric_limits<jsize>::max()))
            throw std::length_error("Android document name too long");
        auto data = env->NewByteArray(jsize(text.size()));
        frame.check(data);
        env->SetByteArrayRegion(data, 0, jsize(text.size()), reinterpret_cast<const jbyte*>(text.data()));
        frame.check();
        return data;
    };
    env->CallVoidMethod(activity, start, bytes(path), bytes(success), bytes(failure));
    frame.check();
}

std::string convert(std::string_view bytes, const char* source, const char* target) {
    if (bytes.empty())
        return {};
    if (bytes.size() > std::size_t(std::numeric_limits<jsize>::max()))
        throw std::length_error("Encoded text is too long");
    Frame frame;
    auto* env = frame.env;
    auto host = static_cast<jobject>(SDL_GetAndroidActivity());
    frame.check(host);
    auto activity = env->GetObjectClass(host);
    frame.check(activity);
    auto convert = env->GetStaticMethodID(activity, "convertText", "([BLjava/lang/String;Ljava/lang/String;)[B");
    frame.check(convert);
    auto from = env->NewStringUTF(source);
    frame.check(from);
    auto to = env->NewStringUTF(target);
    frame.check(to);
    auto input = env->NewByteArray(jsize(bytes.size()));
    frame.check(input);
    env->SetByteArrayRegion(input, 0, jsize(bytes.size()), reinterpret_cast<const jbyte*>(bytes.data()));
    frame.check();
    auto data = static_cast<jbyteArray>(env->CallStaticObjectMethod(activity, convert, input, from, to));
    frame.check();
    if (!data)
        throw std::invalid_argument("Invalid or lossy native preference text conversion");
    const auto length = env->GetArrayLength(data);
    frame.check();
    std::string result(length, '\0');
    if (length)
        env->GetByteArrayRegion(data, 0, length, reinterpret_cast<jbyte*>(result.data()));
    frame.check();
    return result;
}

void sha256(std::span<const std::uint8_t> input, std::span<std::uint8_t, 32> output) {
    Frame frame;
    auto* env = frame.env;
    auto type = env->FindClass("java/security/MessageDigest");
    frame.check(type);
    auto create = env->GetStaticMethodID(type, "getInstance", "(Ljava/lang/String;)Ljava/security/MessageDigest;");
    frame.check(create);
    auto name = env->NewStringUTF("SHA-256");
    frame.check(name);
    auto digest = env->CallStaticObjectMethod(type, create, name);
    frame.check(digest);
    auto update = env->GetMethodID(type, "update", "([BII)V");
    frame.check(update);
    auto finish = env->GetMethodID(type, "digest", "()[B");
    frame.check(finish);
    // Use a bounded copy even when the source is an uncompressed camera frame.
    const auto capacity = std::min<std::size_t>(input.size(), 65536);
    auto bytes = env->NewByteArray(jsize(capacity));
    frame.check(bytes);
    while (!input.empty()) {
        const auto n = std::min(capacity, input.size());
        env->SetByteArrayRegion(bytes, 0, jsize(n), reinterpret_cast<const jbyte*>(input.data()));
        frame.check();
        env->CallVoidMethod(digest, update, bytes, 0, jsize(n));
        frame.check();
        input = input.subspan(n);
    }
    auto data = static_cast<jbyteArray>(env->CallObjectMethod(digest, finish));
    frame.check(data);
    frame.check(env->GetArrayLength(data) == 32);
    env->GetByteArrayRegion(data, 0, 32, reinterpret_cast<jbyte*>(output.data()));
    frame.check();
}
}  // namespace retas::android
