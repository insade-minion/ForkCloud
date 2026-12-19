#include "core.hpp"
#include <cstdio>
#include <memory>
#ifdef __SWITCH__
#include <switch.h>
#else
#include <openssl/evp.h>
#include <sys/statvfs.h>
#endif

namespace fc {
namespace {
struct Hash {
#ifdef __SWITCH__
    Sha256Context h{};
    Hash() { sha256ContextCreate(&h); }
    void add(const void* p, size_t size) { sha256ContextUpdate(&h, p, size); }
#else
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> h{EVP_MD_CTX_new(), EVP_MD_CTX_free};
    Hash() {
        if (!h || !EVP_DigestInit_ex(h.get(), EVP_sha256(), nullptr))
            throw Error("SHA-256 unavailable");
    }
    void add(const void* p, size_t size) {
        if (!EVP_DigestUpdate(h.get(), p, size))
            throw Error("SHA-256 update failed");
    }
#endif
    S finish() {
        unsigned char bytes[32];
#ifdef __SWITCH__
        sha256ContextGetHash(&h, bytes);
#else
        if (!EVP_DigestFinal_ex(h.get(), bytes, nullptr))
            throw Error("SHA-256 failed");
#endif
        S out;
        for (auto c : bytes) {
            const char* hex = "0123456789abcdef";
            out += hex[c >> 4];
            out += hex[c & 15];
        }
        return out;
    }
};
} // namespace
S fileHash(const S& path) {
    std::unique_ptr<FILE, int (*)(FILE*)> f(fopen(path.c_str(), "rb"), fclose);
    if (!f)
        throw Error("Cannot read " + path);
    Hash h;
    std::vector<char> buf(65536);
    while (auto n = fread(buf.data(), 1, buf.size(), f.get()))
        h.add(buf.data(), n);
    if (ferror(f.get()))
        throw Error("SD read failed");
    return h.finish();
}
S treeHash(const S& path) {
    if (!exists(path))
        return "-";
    Hash h;
    for (const auto& e : localList(path)) {
        S name = (e.dir ? "D" : "F") + e.name;
        h.add(name.c_str(), name.size() + 1);
        S p = join(path, e.name), digest = e.dir ? treeHash(p) : fileHash(p);
        h.add(digest.data(), digest.size());
    }
    return h.finish();
}
void requireSpace(const S& path, int64_t required) {
    if (required <= 0)
        return;
#ifdef __SWITCH__
    s64 freeBytes = 0;
    auto* sd = fsdevGetDeviceFileSystem("sdmc");
    if (!sd || R_FAILED(fsFsGetFreeSpace(sd, "/", &freeBytes)))
        throw Error("Cannot check SD space");
    (void)path;
#else
    struct statvfs stats{};
    if (statvfs(path.c_str(), &stats))
        throw Error("Cannot check SD space");
    auto freeBytes = int64_t(stats.f_bavail) * stats.f_frsize;
#endif
    if (uint64_t(freeBytes) < uint64_t(required) + 65536)
        throw Error("Not enough free space on SD");
}
} // namespace fc
