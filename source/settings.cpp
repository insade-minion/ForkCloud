#include "settings.hpp"
#include <fstream>
#include <iomanip>
#include <cstdio>

namespace fc {
ReadResult readSettings(const S& file, Config& cfg) {
    S name = exists(file) ? file : file + ".old";
    if (!exists(name))
        return ReadResult::Ready;
    std::ifstream in(name);
    Config c;
    auto& a = c.account;
    S version, token;
    if (!(in >> version) || (version != "FC1" && version != "FC2") ||
        !(in >> std::quoted(a.url) >> std::quoted(a.email) >> a.remember >> std::quoted(token)))
        throw Error("Invalid settings.txt");
    const bool legacy = version == "FC1";
    if (!legacy && (!(in >> c.theme >> c.grid >> c.russian >> c.limit) || c.theme < 0 || c.theme >= 3 ||
                    c.limit < 1 || c.limit > MaxLimit))
        throw Error("Invalid preferences");
    while (in >> std::ws && !in.eof()) {
        Catalog item{};
        if (!(in >> std::quoted(item.name) >> item.game >> std::quoted(item.path)) ||
            (!legacy && !(in >> std::quoted(item.lastSync))) || !safeName(item.name))
            throw Error("Invalid catalog settings");
        c.cats.push_back(std::move(item));
    }
    if (in.bad())
        throw Error("Settings read failed");
    auto result = legacy ? ReadResult::Legacy : ReadResult::Ready;
    if (a.remember && !token.empty()) {
        if (legacy)
            a.password = token;
        else {
            try {
                a.password = openPassword(a, token);
            } catch (const Error&) {
                result = ReadResult::Locked;
            }
        }
    }
    cfg = std::move(c);
    return result;
}

void writeSettings(const S& file, const Config& cfg) {
    const auto& a = cfg.account;
    if (cfg.limit < 1 || cfg.limit > MaxLimit)
        throw Error("Invalid backup limit");
    const S token = a.remember && a.complete() ? sealPassword(a) : S{};
    const S temp = file + ".tmp", old = file + ".old";
    std::ofstream out(temp, std::ios::trunc);
    out << "FC2\n"
        << std::quoted(a.url) << ' ' << std::quoted(a.email) << ' ' << a.remember << ' ' << std::quoted(token)
        << '\n'
        << cfg.theme << ' ' << cfg.grid << ' ' << cfg.russian << ' ' << cfg.limit << '\n';
    for (const auto& c : cfg.cats)
        out << std::quoted(c.name) << ' ' << c.game << ' ' << std::quoted(c.path) << ' '
            << std::quoted(c.lastSync) << '\n';
    out.close();
    if (!out) {
        std::remove(temp.c_str());
        throw Error("Settings write failed");
    }
    // When recovering from an interrupted rename, keep .old until install succeeds.
    if (exists(file)) {
        if (exists(old) && std::remove(old.c_str()))
            throw Error("Settings backup busy");
        if (std::rename(file.c_str(), old.c_str()))
            throw Error("Settings backup failed");
    }
    if (std::rename(temp.c_str(), file.c_str())) {
        if (exists(old))
            std::rename(old.c_str(), file.c_str());
        throw Error("Settings install failed");
    }
    if (exists(old) && std::remove(old.c_str()))
        throw Error("Check settings.txt.old on SD");
}
} // namespace fc
