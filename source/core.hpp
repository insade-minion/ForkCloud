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
};
struct Catalog {
    S name;
    bool game;
    S path;
    S lastSync{};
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
S stamp();
S uniqueId();
void validateGamePath(const S&);
void zipFolder(const S& src, const S& out);
void unzipFolder(const S& in, const S& dst);
class Dav {
    S base, user, pass, ca;
    long request(const S& method, const S& path, S* response = nullptr, const S& file = {},
                 const S& dest = {}, bool allow404 = false);

  public:
    Dav(S base, S user, S pass, S ca);
    S url(const S&) const;
    std::vector<Entry> list(const S&);
    bool present(const S&);
    void mk(const S&);
    void del(const S&);
    void move(const S&, const S&);
    void put(const S&, const S&);
    void get(const S&, const S&);
    void downloadTree(const S&, const S&);
    void uploadTree(const S&, const S&);
};
class Sync {
    Dav& d;
    S work;
    int limit;
    void recover(const S&);
    void replaceLocal(const S& stage, const S& path);
    void trim(const S&);

  public:
    Sync(Dav& dav, S workDir, int keep = DefaultLimit) : d(dav), work(std::move(workDir)), limit(keep) {
        if (keep < 1 || keep > MaxLimit)
            throw Error("Invalid backup limit");
    }
    bool publish(const S& cat, const S& path);
    void load(const S& cat, const S& path, const S& archive = {});
    std::vector<Entry> history(const S& cat);
};
} // namespace fc
