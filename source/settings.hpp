#pragma once
#include "core.hpp"

namespace fc {
inline constexpr char Koofr[] = "https://app.koofr.net/dav/Koofr/";
struct Account {
    S url = Koofr, email, password;
    bool remember = true;
    bool complete() const { return !url.empty() && !email.empty() && !password.empty(); }
    bool sameIdentity(const Account& a) const { return url == a.url && email == a.email; }
};
struct Config {
    Account account;
    int theme = 0, limit = DefaultLimit;
    bool grid = true, russian = true;
    std::vector<Catalog> cats;
    S wallpaper;
    int shade = 40, opacity = 90, sort = 0;
    bool animate = true, smart = true, log = true, vibrate = false;
    std::vector<S> events;
};

// Only the protected token goes to disk. Login drafts never enter the saved config.
struct VaultError : Error {
    using Error::Error;
};
S sealPassword(const Account&);
S openPassword(const Account&, const S&);
enum class ReadResult { Ready, Legacy, Locked };
ReadResult readSettings(const S& file, Config& cfg);
void writeSettings(const S& file, const Config& cfg);
} // namespace fc
