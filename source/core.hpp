#pragma once
#include <string>
#include <cstdint>
#include <vector>
#include <functional>
#include <stdexcept>
namespace fc {
using S = std::string;
constexpr int DefaultLimit = 10, MaxLimit = 99;
struct Entry {
    S name;
    bool dir;
    int64_t size = -1;
    S etag{};
};
struct Profile {
    S name, path, lastSync, digest;
};
struct Catalog {
    S name;
    bool game = false;
    S path, lastSync, digest, cover, active, notes;
    int limit = 0;
    bool profiles = false;
    std::vector<Profile> slots;
    Catalog() = default;
    Catalog(S n, bool game, S p, S last = {})
        : name(std::move(n)), game(game), path(std::move(p)), lastSync(std::move(last)) {}
    Profile* selected() {
        if (active.empty())
            return nullptr;
        for (auto& slot : slots)
            if (slot.name == active)
                return &slot;
        throw std::runtime_error("Unknown profile");
    }
    S& localPath() {
        auto* slot = selected();
        return slot ? slot->path : path;
    }
    S& last() {
        auto* slot = selected();
        return slot ? slot->lastSync : lastSync;
    }
    S& baseline() {
        auto* slot = selected();
        return slot ? slot->digest : digest;
    }
};
struct Error : std::runtime_error {
    using runtime_error::runtime_error;
};
extern std::function<void(const S&)> progress;
extern std::function<void(int64_t, int64_t)> transfer;
S join(const S&, const S&);
bool safeName(const S&);
bool exists(const S&);
bool isDir(const S&);
void mkdirs(const S&);
void removeTree(const S&);
std::vector<Entry> localList(const S&);
S fileHash(const S&);
S treeHash(const S&);
void requireSpace(const S&, int64_t);
extern std::function<bool()> cancelRequested;
struct Conflict : Error {
    S local, cloud;
    Conflict(S l, S r) : Error("Save conflict"), local(std::move(l)), cloud(std::move(r)) {}
};
S stamp();
S uniqueId();
void validateGamePath(const S&);
void zipFolder(const S& src, const S& out);
void unzipFolder(const S& in, const S& dst);
class Dav {
    S base, user, pass, ca;
    long request(const S& method, const S& path, S* response = nullptr, const S& file = {},
                 const S& dest = {}, bool allow404 = false, int64_t resume = 0, const S& etag = {});

  public:
    int64_t used = -1, available = -1;
    void copy(const S&, const S&);
    void getFile(const S&, const S&, const Entry&);
    Dav(S base, S user, S pass, S ca);
    S url(const S&) const;
    std::vector<Entry> list(const S&);
    bool present(const S&);
    void mk(const S&);
    void createDirectory(const S&);
    void del(const S&);
    void move(const S&, const S&);
    void put(const S&, const S&);
    void get(const S&, const S&);
    void downloadTree(const S&, const S&);
    void uploadTree(const S&, const S&, const S& prior = {}, const S& old = {});
};
class Sync {
    Dav& d;
    S work;
    int limit;
    void check(const S&, const S&);
    void recover(const S&);
    void replaceLocal(const S& stage, const S& path);
    void trim(const S&);

  public:
    bool smart = true;
    S baseline, approvedLocal, approvedCloud, result;
    Sync(Dav& dav, S workDir, int keep = DefaultLimit) : d(dav), work(std::move(workDir)), limit(keep) {
        if (keep < 1 || keep > MaxLimit)
            throw Error("Invalid backup limit");
    }
    bool publish(const S& cat, const S& path);
    void load(const S& cat, const S& path, const S& archive = {});
    std::vector<Entry> history(const S& cat);
};
} // namespace fc
