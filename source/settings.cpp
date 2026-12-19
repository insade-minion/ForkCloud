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
    if (!(in >> version) || (version != "FC1" && version != "FC2" && version != "CN3") ||
        !(in >> std::quoted(a.url) >> std::quoted(a.email) >> a.remember >> std::quoted(token)))
        throw Error("Invalid settings.txt");
    const bool legacy = version == "FC1", modern = version == "CN3";
    if (!legacy && (!(in >> c.theme >> c.grid >> c.russian >> c.limit) || c.theme < 0 ||
                    c.theme >= (modern ? 5 : 3) || c.limit < 1 || c.limit > MaxLimit))
        throw Error("Invalid preferences");
    if (modern) {
        unsigned n = 0;
        if (!(in >> std::quoted(c.wallpaper) >> c.shade >> c.opacity >> c.animate >> c.smart >> c.log >>
              c.vibrate >> c.sort >> n) ||
            c.shade < 0 || c.shade > 100 || c.opacity < 20 || c.opacity > 100 || c.sort < 0 || c.sort > 2 ||
            n > 50)
            throw Error("Invalid ChroNova preferences");
        for (unsigned i = 0; i < n; ++i) {
            S event;
            if (!(in >> std::quoted(event)))
                throw Error("Invalid history");
            c.events.push_back(event);
        }
    }
    while (in >> std::ws && !in.eof()) {
        Catalog item{};
        if (!(in >> std::quoted(item.name) >> item.game >> std::quoted(item.path)) ||
            (!legacy && !(in >> std::quoted(item.lastSync))) || !safeName(item.name))
            throw Error("Invalid catalog settings");
        if (modern) {
            size_t count;
            if (!(in >> std::quoted(item.digest) >> std::quoted(item.cover) >> item.limit >> item.profiles >>
                  std::quoted(item.active) >> std::quoted(item.notes) >> count) ||
                item.limit < 0 || item.limit > MaxLimit ||
                (!item.active.empty() && (!item.profiles || !item.game)))
                throw Error("Invalid catalog details");
            for (size_t j = 0; j < count; ++j) {
                Profile slot;
                if (!(in >> std::quoted(slot.name) >> std::quoted(slot.path) >> std::quoted(slot.lastSync) >>
                      std::quoted(slot.digest)) ||
                    !safeName(slot.name))
                    throw Error("Invalid profile");
                item.slots.push_back(std::move(slot));
            }
            item.selected();
        }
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
    out << "CN3\n"
        << std::quoted(a.url) << ' ' << std::quoted(a.email) << ' ' << a.remember << ' ' << std::quoted(token)
        << '\n'
        << cfg.theme << ' ' << cfg.grid << ' ' << cfg.russian << ' ' << cfg.limit << '\n';
    out << std::quoted(cfg.wallpaper) << ' ' << cfg.shade << ' ' << cfg.opacity << ' ' << cfg.animate << ' '
        << cfg.smart << ' ' << cfg.log << ' ' << cfg.vibrate << ' ' << cfg.sort << ' ' << cfg.events.size()
        << '\n';
    for (const auto& event : cfg.events)
        out << std::quoted(event) << '\n';
    for (const auto& c : cfg.cats) {
        out << std::quoted(c.name) << ' ' << c.game << ' ' << std::quoted(c.path) << ' '
            << std::quoted(c.lastSync) << ' ' << std::quoted(c.digest) << ' ' << std::quoted(c.cover) << ' '
            << c.limit << ' ' << c.profiles << ' ' << std::quoted(c.active) << ' ' << std::quoted(c.notes)
            << ' ' << c.slots.size() << '\n';
        for (const auto& slot : c.slots)
            out << std::quoted(slot.name) << ' ' << std::quoted(slot.path) << ' '
                << std::quoted(slot.lastSync) << ' ' << std::quoted(slot.digest) << '\n';
    }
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
