#include "retas/studio/content_id.hpp"
#include <algorithm>
#include <stdexcept>
#ifdef __APPLE__
#include <CommonCrypto/CommonDigest.h>
#elif defined(_WIN32)
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#elif defined(__ANDROID__)
#include "../../platform/android.hpp"
#else
#include <openssl/evp.h>
#endif
namespace retas::studio {
ContentId content_id(std::span<const std::uint8_t> bytes) {
    ContentId out{};
#ifdef __APPLE__
    CC_SHA256_CTX ctx;
    CC_SHA256_Init(&ctx);
    while (!bytes.empty()) {
        const auto n = CC_LONG(std::min<std::size_t>(bytes.size(), UINT32_MAX));
        CC_SHA256_Update(&ctx, bytes.data(), n);
        bytes = bytes.subspan(n);
    }
    CC_SHA256_Final(out.data(), &ctx);
#elif defined(_WIN32)
    struct Handle {
        BCRYPT_ALG_HANDLE algorithm{};
        BCRYPT_HASH_HANDLE hash{};
        ~Handle() {
            if (hash)
                BCryptDestroyHash(hash);
            if (algorithm)
                BCryptCloseAlgorithmProvider(algorithm, 0);
        }
    } h;
    if (BCryptOpenAlgorithmProvider(&h.algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0 ||
        BCryptCreateHash(h.algorithm, &h.hash, nullptr, 0, nullptr, 0, 0) < 0)
        throw std::runtime_error("Cannot initialize the frame cache digest");
    while (!bytes.empty()) {
        const auto n = ULONG(std::min<std::size_t>(bytes.size(), UINT32_MAX));
        if (BCryptHashData(h.hash, const_cast<PUCHAR>(bytes.data()), n, 0) < 0)
            throw std::runtime_error("Cannot identify the cache source");
        bytes = bytes.subspan(n);
    }
    if (BCryptFinishHash(h.hash, out.data(), ULONG(out.size()), 0) < 0)
        throw std::runtime_error("Cannot finish the frame cache digest");
#elif defined(__ANDROID__)
    android::sha256(bytes, out);
#else
    unsigned length{};
    if (EVP_Digest(bytes.data(), bytes.size(), out.data(), &length, EVP_sha256(), nullptr) != 1 ||
        length != out.size())
        throw std::runtime_error("Cannot identify the cache source");
#endif
    return out;
}
} // namespace retas::studio
