#include <switch.h>
#include "settings.hpp"
#include <cstring>

namespace fc {
namespace {
constexpr int N = 16;
struct Block {
    alignas(16) unsigned char b[N]{};
};
void wipe(void* data, size_t size) {
    auto p = static_cast<volatile unsigned char*>(data);
    while (size--)
        *p++ = 0;
}
struct Keys {
    Block enc, mac;
    ~Keys() { wipe(this, sizeof(*this)); }
};

// Public domain separators for the console service, not stored keys.
// No serial numbers, console identifiers or key material are written to the SD.
void derive(Keys& keys, Block* nonce) {
    if (R_FAILED(splCryptoInitialize()))
        throw VaultError("SPL unavailable");
    Block kek;
    constexpr u32 deviceUnique = 1u;
    bool ok = R_SUCCEEDED(splCryptoGenerateAesKek("ForkCloud/FC2/v1", 0, deviceUnique, kek.b)) &&
              R_SUCCEEDED(splCryptoGenerateAesKey(kek.b, "ForkCloud/enc/v1", keys.enc.b)) &&
              R_SUCCEEDED(splCryptoGenerateAesKey(kek.b, "ForkCloud/mac/v1", keys.mac.b)) &&
              (!nonce || R_SUCCEEDED(splGetRandomBytes(nonce->b, N)));
    wipe(&kek, sizeof(kek));
    splCryptoExit();
    if (!ok)
        throw VaultError("Secure storage unavailable");
}
S cryptText(const S& text, const Block& key, const void* iv) {
    Aes128CtrContext ctx{};
    S output(text.size(), '\0');
    aes128CtrContextCreate(&ctx, key.b, iv);
    aes128CtrCrypt(&ctx, output.data(), text.data(), text.size());
    wipe(&ctx, sizeof(ctx));
    return output;
}
Block tagFor(const Account& a, const S& data, const Block& key) {
    S message = "FC2/" + std::to_string(a.url.size()) + "/" + a.url + "/" + std::to_string(a.email.size()) +
                "/" + a.email + data;
    Block tag;
    cmacAes128CalculateMac(tag.b, key.b, message.data(), message.size());
    return tag;
}
int digit(char c) {
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    throw VaultError("Invalid login token");
}
} // namespace
// Encrypt then authenticate the IV, ciphertext and exact server/account pair.
S sealPassword(const Account& a) {
    Keys k;
    Block iv;
    derive(k, &iv);
    S data(reinterpret_cast<const char*>(iv.b), N);
    data += cryptText(a.password, k.enc, iv.b);
    Block tag = tagFor(a, data, k.mac);
    data.append(reinterpret_cast<const char*>(tag.b), N);
    constexpr char digits[] = "0123456789abcdef";
    S token;
    for (unsigned char c : data) {
        token += digits[c >> 4];
        token += digits[c & 15];
    }
    return token;
}
S openPassword(const Account& a, const S& token) {
    if (token.size() <= 4 * N || token.size() > 8192 || token.size() % 2)
        throw VaultError("Invalid login token");
    S data;
    for (size_t i = 0; i < token.size(); i += 2)
        data += char(digit(token[i]) * 16 + digit(token[i + 1]));
    Keys k;
    derive(k, nullptr);
    S body = data.substr(0, data.size() - N);
    Block tag = tagFor(a, body, k.mac);
    volatile unsigned diff = 0;
    for (int i = 0; i < N; ++i)
        diff |= tag.b[i] ^ static_cast<unsigned char>(data[body.size() + i]);
    if (diff)
        throw VaultError("Login token verification failed");
    return cryptText(body.substr(N), k.enc, body.data());
}
} // namespace fc
