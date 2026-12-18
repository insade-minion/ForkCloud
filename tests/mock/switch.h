#pragma once
// Host tests only. OpenSSL models the libnx primitives and a per-test console key.
// The Switch target never includes this directory.
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <cassert>
#include <cstring>
#include <cstdint>
using u32 = uint32_t;
#define R_SUCCEEDED(r) ((r) == 0)
#define R_FAILED(r) ((r) != 0)
inline int device = 1;
inline int splCryptoInitialize() {
    return device == 0 ? -1 : 0;
}
inline void splCryptoExit() {}
inline int splGetRandomBytes(void* out, size_t n) {
    return RAND_bytes((unsigned char*)out, n) == 1 ? 0 : 1;
}
inline int splCryptoGenerateAesKek(const void* src, u32 gen, u32 flags, void* out) {
    assert(gen == 0 && flags == 1);
    std::memcpy(out, src, 16);
    ((unsigned char*)out)[0] ^= device;
    return 0;
}
inline void cmacAes128CalculateMac(void* dst, const void* key, const void* input, size_t n) {
    auto result = EVP_Q_mac(nullptr, "CMAC", nullptr, "AES-128-CBC", nullptr, key, 16,
                            (const unsigned char*)input, n, (unsigned char*)dst, 16, nullptr);
    assert(result);
}
inline int splCryptoGenerateAesKey(const void* k, const void* src, void* dst) {
    cmacAes128CalculateMac(dst, k, src, 16);
    return 0;
}
struct Aes128CtrContext {
    EVP_CIPHER_CTX* ctx;
};
inline void aes128CtrContextCreate(Aes128CtrContext* ctx, const void* key, const void* iv) {
    ctx->ctx = EVP_CIPHER_CTX_new();
    assert(EVP_EncryptInit_ex(ctx->ctx, EVP_aes_128_ctr(), nullptr, (const unsigned char*)key,
                              (const unsigned char*)iv) == 1);
}
inline void aes128CtrCrypt(Aes128CtrContext* ctx, void* dst, const void* src, size_t len) {
    int used;
    assert(EVP_EncryptUpdate(ctx->ctx, (unsigned char*)dst, &used, (const unsigned char*)src, len) == 1);
    assert(used == int(len));
    EVP_CIPHER_CTX_free(ctx->ctx);
}
