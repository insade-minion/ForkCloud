#include "app.hpp"
#include <algorithm>
#include <cstdio>
#include <sys/stat.h>

namespace app {
static S parent(S p) {
    auto i = p.find_last_of('/');
    return i == S::npos || i <= 5 ? "sdmc:/" : p.substr(0, i);
}
static S dateTime(S date) {
    if (date.size() < 19)
        return date;
    date.resize(19);
    date[10] = ' ';
    date[13] = date[16] = ':';
    return date + " UTC";
}
static S bytes(int64_t n) {
    if (n < 0)
        return {};
    if (n < 1024)
        return std::to_string(n) + " B";
    double size = n;
    int i = 0;
    const char* units[] = {"B", "KiB", "MiB", "GiB", "TiB"};
    while (size >= 1024 && i < 4) {
        size /= 1024;
        ++i;
    }
    char b[40];
    std::snprintf(b, sizeof b, "%.1f %s", size, units[i]);
    return b;
}
static Icon fileIcon(const S& name) {
    auto i = name.find_last_of('.');
    if (i == S::npos)
        return File;
    S ext = name.substr(i + 1);
    for (char& c : ext)
        if (c >= 'A' && c <= 'Z')
            c += 32;
    if (ext == "jpg" || ext == "jpeg" || ext == "png" || ext == "webp" || ext == "gif")
        return Picture;
    if (ext == "zip" || ext == "7z" || ext == "rar")
        return Archive;
    if (ext == "nro" || ext == "cfg" || ext == "json" || ext == "ini")
        return Code;
    if (ext == "ogg" || ext == "mp3" || ext == "wav")
        return Music;
    return File;
}
App::App(S base) : root(std::move(base)), file(join(root, "settings.txt")), work(join(root, "work")) {
    progress = [this](const S& s) {
        operation = s;
        done = length = 0;
        busy();
    };
    transfer = [this](int64_t n, int64_t totalBytes) {
        if (operation.rfind("GET ", 0) && operation.rfind("PUT ", 0))
            return;
        done = n;
        length = totalBytes;
        if (SDL_GetTicks() - lastDraw >= 120 || (n == totalBytes && n > 0))
            busy();
    };
}
App::~App() {
    progress = [](const S&) {};
    transfer = {};
}
void App::run(Action f) {
    message("");
    try {
        f();
    } catch (const std::exception& e) {
        S msg = e.what();
        if (msg.rfind("HTTP 401", 0) == 0)
            msg = ru("Проверь почту и пароль приложения (401)", "Check email and app password (401)");
        else if (msg.rfind("HTTP 507", 0) == 0)
            msg = ru("Недостаточно места в облаке (507)", "Cloud storage full (507)");
        else if (msg == "Local folder is empty or missing")
            msg = ru("В локальной папке нет файлов", "Local folder has no files");
        else if (msg == "Cloud save is empty")
            msg = ru("В облаке нет файлов сохранения", "Cloud save has no files");
        else if (msg == "Transfer cancelled")
            msg = ru("Передача отменена", "Transfer cancelled");
        else if (msg == "Not enough free space on SD")
            msg = ru("Недостаточно места на SD", "Not enough free space on SD");
        else if (msg == "Protected folder")
            msg = ru("Это защищённая папка", "Protected folder");
        else if (msg == "Invalid catalog name")
            msg = ru("Проверь название каталога", "Check the catalog name");
        else if (msg == "Catalog already exists")
            msg = ru("Каталог уже существует", "Catalog already exists");
        message(ru("Ошибка · ", "Error · ") + msg, true);
    }
    dirty = true;
}
void App::save() {
    writeSettings(file, cfg);
}
void App::change(const std::function<void(Config&)>& edit) {
    Config copy = cfg;
    edit(copy);
    writeSettings(file, copy);
    cfg = std::move(copy);
}
void App::start() {
    run([this] {
        mkdirs(work);
        S source = file;
        if (root == "sdmc:/switch/ChroNova" && !exists(file) && !exists(file + ".old")) {
            S legacy = "sdmc:/switch/ForkCloud/settings.txt";
            if (exists(legacy) || exists(legacy + ".old"))
                source = legacy;
        }
        auto state = readSettings(source, cfg);
        t = themes[cfg.theme];
        draft = cfg.account;
        if (state == ReadResult::Locked) {
            message(ru("Введи пароль заново на этой консоли", "Re-enter the app password on this console"),
                    true);
            view.selected = 2;
            return;
        }
        if (state == ReadResult::Legacy) {
            // Convert an existing password even if Wi-Fi is down. No plaintext fallback.
            if (!draft.remember)
                draft.remember = true;
            if (cfg.account.complete()) {
                try {
                    save();
                } catch (const Error&) {
                    draft.remember = false;
                    message(ru("Не удалось защитить старый пароль. Отключи автовход и сохрани настройки.",
                               "Cannot protect old password. Turn off auto sign-in and save settings."),
                            true);
                    return;
                }
                if (draft.url != Koofr)
                    return; // Verify a legacy custom endpoint once.
            }
        }
        if (draft.complete() && draft.remember)
            connectAccount();
        else
            view.selected = draft.email.empty() ? 1 : 2;
    });
}
void App::showLogin() {
    beforeLogin = view;
    draft = cfg.account;
    go(Page::Login, 1);
}
void App::connectAccount() {
    if (!draft.complete())
        throw Error(ru("Заполни сервер, почту и пароль", "Enter server, email and app password"));
    signingIn = true;
    view.selected = 4;
    try {
        auto client = std::make_unique<Dav>(draft.url, draft.email, draft.password, ca);
        client->mk(remote);
        Config next = cfg;
        if (!draft.sameIdentity(cfg.account)) {
            next.cats.clear();
            next.events.clear();
        }
        next.account = draft;
        refresh(next, *client);
        // Keep the previous session intact on a network or credential failure.
        try {
            writeSettings(file, next);
        } catch (const VaultError&) {
            if (!next.account.remember)
                throw;
            next.account.remember = false;
            writeSettings(file, next);
            message(ru("Автовход недоступен. Пароль не записан.",
                       "Auto sign-in unavailable. Password not stored."),
                    true);
        }
        cfg = std::move(next);
        dav = std::move(client);
        clipboard.clear();
        marks.clear();
        filePositions.clear();
        sdPositions.clear();
        draft = {};
        go(Page::Home, cfg.cats.empty() ? 0 : 2);
    } catch (...) {
        signingIn = false;
        throw;
    }
    signingIn = false;
}
void App::forget() {
    change([](Config& c) {
        c.account.remember = false;
        c.account.password.clear();
    });
    dav.reset();
    draft = cfg.account;
    cloud.clear();
    local.clear();
    archives.clear();
    go(Page::Login, 2);
    message(ru("Пароль удалён из ChroNova", "ChroNova password removed"));
}
void App::refresh(Config& target, Dav& client) {
    auto list = client.list(remote);
    std::vector<Catalog> refreshed;
    for (const auto& e : list)
        if (e.dir) {
            bool game = client.present(join(join(remote, e.name), "_game"));
            auto it = std::find_if(target.cats.begin(), target.cats.end(),
                                   [&](const auto& c) { return c.name == e.name && c.game == game; });
            refreshed.push_back(it == target.cats.end() ? Catalog{e.name, game, ""} : *it);
        }
    // Keep the user's order, append newly discovered catalogs.
    std::map<S, size_t> rank;
    for (size_t i = 0; i < target.cats.size(); ++i)
        rank[target.cats[i].name] = i;
    auto order = [&](const Catalog& c) {
        auto it = rank.find(c.name);
        return it == rank.end() ? rank.size() : it->second;
    };
    std::stable_sort(refreshed.begin(), refreshed.end(),
                     [&](const auto& a, const auto& b) { return order(a) < order(b); });
    target.cats = std::move(refreshed);
}
Catalog& App::cat() {
    for (auto& c : cfg.cats)
        if (c.name == catName)
            return c;
    throw Error("Catalog not found");
}
void App::createCatalog() {
    if (!safeName(newName) || newName.front() == '_')
        throw Error("Invalid catalog name");
    S p = join(remote, newName);
    if (dav->present(p))
        throw Error("Catalog already exists");
    dav->createDirectory(p);
    if (newGame) {
        dav->mk(join(p, "_game"));
        dav->mk(join(p, "backups"));
    }
    cfg.cats.push_back({newName, newGame, ""});
    cfg.cats.back().profiles = newGame && newProfiles;
    focusHome(int(cfg.cats.size()) - 1);
    save();
    message(ru("Каталог создан", "Catalog created"));
}
void App::openCat(const S& name) {
    parentView = view;
    catName = name;
    cloudSub.clear();
    filePositions.clear();
    marks.clear();
    if (cat().game)
        go(Page::Game);
    else
        refreshFiles("");
}
void App::refreshFiles(S sub) {
    auto result = dav->list(sub.empty() ? remoteCat() : join(remoteCat(), sub));
    if (view.page == Page::Files)
        filePositions[cloudSub] = view;
    if (sub != cloudSub)
        marks.clear();
    cloudSub = std::move(sub);
    cloud = std::move(result);
    sortFiles();
    auto found = filePositions.find(cloudSub);
    if (found != filePositions.end())
        view = found->second;
    else
        go(Page::Files, cloud.empty() ? 0 : 3);
}
void App::navigateSD(const S& path) {
    auto result = localList(path);
    if (pickingPath)
        result.erase(std::remove_if(result.begin(), result.end(), [](auto& e) { return !e.dir; }),
                     result.end());
    if (imageMode)
        result.erase(std::remove_if(result.begin(), result.end(),
                                    [](auto& e) {
                                        if (e.dir)
                                            return false;
                                        auto dot = e.name.rfind('.');
                                        if (dot == S::npos)
                                            return true;
                                        auto ext = e.name.substr(dot + 1);
                                        for (char& c : ext)
                                            if (c >= 'A' && c <= 'Z')
                                                c += 32;
                                        return ext != "jpg" && ext != "jpeg" && ext != "png";
                                    }),
                     result.end());
    if (view.page == Page::Browser)
        sdPositions[browser] = view;
    browser = path;
    local = std::move(result);
    auto found = sdPositions.find(path);
    if (found != sdPositions.end())
        view = found->second;
    else
        go(Page::Browser, pickingPath || local.empty() ? 0 : 1);
}
void App::openBrowser(bool path) {
    beforeBrowser = view;
    pickingPath = path;
    imageMode = 0;
    sdPositions.clear();
    navigateSD(isDir(cat().localPath()) ? cat().localPath() : "sdmc:/");
}
void App::confirm(S question, S info, Action f, S more) {
    prompt = std::move(question);
    detail = std::move(info);
    note = std::move(more);
    pending = std::move(f);
    beforeConfirm = view;
    go(Page::Confirm);
}
void App::chooseLocal(S p) {
    if (imageMode) {
        clearImages();
        if (!picture(p, imageMode == 1 ? SDL_Rect{0, 0, 1280, 720} : SDL_Rect{0, 0, 208, 110}))
            throw Error(
                ru("Выбери PNG или JPEG до 12 Мп и 16 МиБ", "Select PNG or JPEG up to 12 MP and 16 MiB"));
        if (imageMode == 1)
            change([&](Config& c) { c.wallpaper = p; });
        else
            editCat([&](Catalog& c) { c.cover = p; });
        imageMode = 0;
        view = beforeBrowser;
        return;
    }
    if (pickingPath) {
        if (cat().game)
            validateGamePath(p);
        change([&](Config& next) {
            for (auto& c : next.cats)
                if (c.name == catName) {
                    if (c.localPath() != p) {
                        c.last().clear();
                        c.baseline().clear();
                    }
                    c.localPath() = p;
                }
        });
        view = beforeBrowser;
        message(ru("Папка сохранена", "Path saved"));
        return;
    }
    const S n = p.substr(p.find_last_of('/') + 1), dest = join(remoteFiles(), n);
    regularTarget(n);
    for (auto& e : cloud)
        if (e.name == n && e.dir)
            throw Error(ru("В облаке есть папка с этим именем", "A cloud folder has this name"));
    const bool overwrite = dav->present(dest);
    auto send = [this, p, dest, overwrite, n] {
        S temp = dest + ".fc_incoming_" + uniqueId();
        while (dav->present(temp))
            temp = dest + ".fc_incoming_" + uniqueId();
        try {
            dav->put(temp, p);
            auto entries = dav->list(remoteFiles());
            auto staged = std::find_if(entries.begin(), entries.end(), [&](const Entry& e) {
                return join(remoteFiles(), e.name) == temp && !e.dir;
            });
            struct stat st{};
            if (staged == entries.end() || stat(p.c_str(), &st) ||
                (staged->size >= 0 && staged->size != st.st_size))
                throw Error("Upload size mismatch");
        } catch (...) {
            try {
                dav->del(temp);
            } catch (...) {
            }
            throw;
        }
        S old = dest + ".fc_previous_" + uniqueId();
        bool had = dav->present(dest);
        if (had) {
            // Never replace a folder or a file that appeared after the prompt.
            auto listing = dav->list(remoteFiles());
            if (!overwrite ||
                std::none_of(listing.begin(), listing.end(), [&](auto& e) { return e.name == n && !e.dir; }))
                throw Error(ru("Файл изменился. Обнови список.", "Cloud entry changed. Refresh first."));
            dav->move(dest, old);
        }
        try {
            dav->move(temp, dest);
        } catch (...) {
            if (had) {
                try {
                    if (!dav->present(dest))
                        dav->move(old, dest);
                } catch (...) {
                }
            }
            throw;
        }
        if (had)
            dav->del(old);
        refreshFiles(cloudSub);
        message(ru("Выгружено · ", "Uploaded · ") + n);
    };
    view = beforeBrowser;
    if (overwrite)
        confirm(ru("Заменить файл в облаке?", "Replace cloud file?"), dest, send);
    else
        send();
}
void App::downloadFile(Entry e) {
    if (cat().path.empty())
        throw Error(ru("Сначала выбери папку для загрузок", "Choose a download folder first"));
    S dst = join(cat().path, e.name), src = join(remoteFiles(), e.name);
    auto receive = [this, src, dst, e] {
        mkdirs(cat().path);
        S temp = dst + ".fc_part_" + uniqueId();
        while (exists(temp))
            temp = dst + ".fc_part_" + uniqueId();
        requireSpace(cat().path, e.size);
        dav->getFile(src, temp, e);
        struct stat st{};
        if (e.size >= 0 && (stat(temp.c_str(), &st) || st.st_size != e.size)) {
            std::remove(temp.c_str());
            throw Error("Download size mismatch");
        }
        if (isDir(dst)) {
            std::remove(temp.c_str());
            throw Error("A local folder has this name");
        }
        S old = dst + ".fc_previous_" + uniqueId();
        while (exists(old))
            old = dst + ".fc_previous_" + uniqueId();
        bool had = exists(dst);
        if (had && rename(dst.c_str(), old.c_str())) {
            std::remove(temp.c_str());
            throw Error("Cannot preserve old file");
        }
        if (rename(temp.c_str(), dst.c_str())) {
            if (had && rename(old.c_str(), dst.c_str()))
                throw Error("Original: " + old);
            throw Error("Cannot install file");
        }
        message(ru("Скачано · ", "Downloaded · ") + dst);
    };
    if (exists(dst))
        confirm(ru("Заменить файл на SD?", "Replace file on SD?"), dst, receive,
                ru("Предыдущая копия останется рядом.", "The previous file will be kept alongside it."));
    else
        receive();
}
void App::openHistory() {
    archives = Sync(*dav, work, keep()).history(profileRoot());
    if (view.page != Page::History) {
        beforeHistory = view;
        go(Page::History);
    }
}
void App::syncGame(bool upload, S archive) {
    if (cat().localPath().empty())
        throw Error(ru("Сначала выбери папку сохранений", "Choose a save folder first"));
    S question = upload            ? ru("Обновить файлы в облаке?", "Update cloud files?")
                 : archive.empty() ? ru("Заменить сохранения на SD?", "Replace saves on SD?")
                                   : ru("Восстановить архив на SD?", "Restore this backup on SD?");
    S desc = upload ? ru("Закрой игру на обоих устройствах. Лимит ZIP · ",
                         "Close the game on both devices. ZIP limit · ") +
                          std::to_string(keep())
                    : ru("Закрой игру. Прежняя папка останется рядом на SD.",
                         "Close the game. Your old folder will be kept on SD.");
    confirm(
        question,
        (archive.empty() ? catName : archive) + (cat().active.empty() ? "" : " / " + cat().active) +
            "   ·   " + cat().localPath(),
        [this, upload, archive] { performSync(upload, archive); }, desc);
}
void App::performSync(bool upload, S archive, S localHash, S remoteHash) {
    Sync sync(*dav, work, keep());
    sync.smart = cfg.smart;
    sync.baseline = cat().baseline();
    sync.approvedLocal = localHash;
    sync.approvedCloud = remoteHash;
    bool changed = true;
    try {
        if (upload)
            changed = sync.publish(profileRoot(), cat().localPath());
        else
            sync.load(profileRoot(), cat().localPath(), archive);
    } catch (const Conflict& c) {
        picker(ru("Обе версии изменились", "Both versions changed"),
               {ru("Отмена", "Cancel"), ru("Оставить с SD · заменить облако", "Keep SD · replace cloud"),
                ru("Оставить из облака · заменить SD", "Keep cloud · replace SD")},
               0, [this, l = c.local, r = c.cloud](int i) {
                   if (!i)
                       return;
                   confirm(
                       ru("Подтвердить замену?", "Confirm replacement?"),
                       i == 1 ? "SD → " + catName : catName + " → SD",
                       [this, i, l, r] { performSync(i == 1, "", l, r); }, cat().localPath());
               });
        return;
    }
    if (!archive.empty())
        view = beforeHistory;
    cat().last() = stamp();
    if (archive.empty())
        cat().baseline() = sync.result;
    S label = !changed          ? ru("Изменений нет", "No changes")
              : upload          ? ru("Выгружено", "Uploaded")
              : archive.empty() ? ru("Скачано", "Downloaded")
                                : ru("Архив восстановлен", "Backup restored");
    logEvent(label + " · " + catName + (cat().active.empty() ? "" : " / " + cat().active));
    save();
    message(label);
}
void App::logEvent(const S& value) {
    if (!cfg.log)
        return;
    cfg.events.insert(cfg.events.begin(), dateTime(stamp()) + "   " + value);
    if (cfg.events.size() > 50)
        cfg.events.resize(50);
}
void App::back() {
    switch (view.page) {
    case Page::Confirm:
        pending = {};
        view = beforeConfirm;
        break;
    case Page::Choice:
        view = beforeChoice;
        break;
    case Page::Events:
        view = beforeEvents;
        break;
    case Page::Menu:
        view = beforeMenu;
        break;
    case Page::Browser:
        if (browser != "sdmc:/")
            navigateSD(parent(browser));
        else
            view = beforeBrowser;
        break;
    case Page::History:
        view = beforeHistory;
        break;
    case Page::Files:
        if (!cloudSub.empty()) {
            auto i = cloudSub.find_last_of('/');
            refreshFiles(i == S::npos ? "" : cloudSub.substr(0, i));
        } else
            view = parentView;
        break;
    case Page::Game:
        view = parentView;
        break;
    case Page::Login:
        if (dav) {
            draft = {};
            view = beforeLogin;
        } else
            quit = true;
        break;
    case Page::Limit:
        view = beforeLimit;
        break;
    case Page::Settings:
        view = beforeSettings;
        break;
    case Page::New:
        view = beforeNew;
        break;
    case Page::Home:
        if (view.selected >= 2)
            view.selected = 1;
        else if (!cfg.cats.empty())
            view.selected = 2;
        reordering = false;
        break;
    }
}
void App::menu() {
    if (view.page == Page::Menu) {
        back();
        return;
    }
    if (view.page == Page::Confirm || view.page == Page::Choice || view.page == Page::Events)
        return;
    menuItem = view.selected >= first && capacity ? view.offset + view.selected - first : -1;
    if (view.page == Page::Home && menuItem >= 0 && menuItem < int(cfg.cats.size()))
        catName = cfg.cats[menuItem].name;
    beforeMenu = view;
    menuStart = SDL_GetTicks();
    go(Page::Menu);
}
void App::focusHome(int index) {
    int cols = cfg.grid ? 5 : 1, count = cfg.grid ? 10 : 5;
    go(Page::Home);
    if (cfg.cats.empty())
        return;
    index = std::clamp(index, 0, int(cfg.cats.size()) - 1);
    view.offset = std::max(0, (index / cols + 1) * cols - count);
    view.selected = 2 + index - view.offset;
}
void App::shift(int rows) {
    slide = 0;
    if (capacity <= 0 || total <= capacity)
        return;
    int last = std::max(0, ((total + columns - 1) / columns) * columns - capacity);
    int target = std::clamp(view.offset + rows * columns, 0, last);
    if (view.offset == target)
        return;
    if (cfg.animate && std::abs(rows) == 1) {
        slide = rows;
        scrollStart = SDL_GetTicks();
        scrollPage = view.page;
        departing.clear();
        int index = rows > 0 ? first : first + capacity - columns;
        for (int i = index; i < std::min(index + columns, int(buttons.size())); i++)
            departing.push_back(buttons[i]);
    }
    view.offset = target;
    view.selected = std::clamp(view.selected, first, first + std::min(capacity, total - target) - 1);
}
void App::scroll(int by) {
    shift(by * capacity / columns);
}
void App::swipe(int rows) {
    if (!reordering) {
        shift(rows);
        dirty = true;
    }
}
void App::move(int dx, int dy) {
    if (buttons.empty())
        return;
    if (reordering && view.page == Page::Home) {
        reorder(dx + dy * columns);
        return;
    }
    if (view.page == Page::Settings) {
        if (view.selected < 5) {
            if (dx > 0 && buttons.size() > 5)
                view.selected = 5;
            if (dy) {
                tab = view.selected = std::clamp(view.selected + dy, 0, 4);
            }
        } else if (dx < 0)
            view.selected = tab;
        else if (dy)
            view.selected = std::clamp(view.selected + dy, 5, int(buttons.size()) - 1);
        return;
    }
    if (view.page == Page::Limit && dx && view.selected < 3) {
        proposed = std::clamp(proposed + dx, 1, MaxLimit);
        view.selected = 1;
        return;
    }
    const auto& a = buttons.at(view.selected).r;
    int best = -1, score = 1000000;
    for (int i = 0; i < int(buttons.size()); ++i) {
        const auto& b = buttons[i].r;
        int x = (b.x + b.w / 2) - (a.x + a.w / 2), y = (b.y + b.h / 2) - (a.y + a.h / 2);
        if (dx ? (x * dx <= 0 || std::abs(y) > 10) : (y * dy <= 10))
            continue;
        int dist = dx ? std::abs(x) : std::abs(y) * 2000 + std::abs(x);
        if (dist < score) {
            score = dist;
            best = i;
        }
    }
    if (capacity && view.selected >= first && dy) {
        if (dy > 0 && best < 0 && view.offset + capacity < total) {
            int col = (view.selected - first) % columns;
            shift(1);
            view.selected = first + std::min(capacity - columns + col, total - view.offset - 1);
            return;
        }
        if (dy < 0 && best < first && view.offset > 0) {
            int col = (view.selected - first) % columns;
            shift(-1);
            view.selected = first + col;
            return;
        }
    }
    if (best >= 0)
        view.selected = best;
}
void App::input(Input k) {
    if (k == Input::Exit) {
        quit = true;
        return;
    }
    if (reordering) {
        if (k == Input::Accept || k == Input::Back || k == Input::Context) {
            reordering = false;
            dirty = true;
            return;
        }
        if (k == Input::Next || k == Input::Prev)
            return;
    }
    if (k == Input::Mark) {
        run([this] { mark(); });
        return;
    }
    if (k == Input::Accept) {
        if (view.selected < int(buttons.size()))
            run(buttons.at(view.selected).action);
        return;
    }
    if (k == Input::Back)
        run([this] { back(); });
    else if (k == Input::Context)
        run([this] { menu(); });
    else if (k == Input::Prev || k == Input::Next)
        scroll(k == Input::Prev ? -1 : 1);
    else
        run([this, k] {
            move((k == Input::Right) - (k == Input::Left), (k == Input::Down) - (k == Input::Up));
        });
    dirty = true;
}
void App::touch(int x, int y, bool hold) {
    if ((view.page == Page::Menu && cfg.animate && SDL_GetTicks() - menuStart < 155) ||
        (slide && scrollPage == view.page && SDL_GetTicks() - scrollStart < 100))
        return;
    SDL_Point p{x, y};
    for (auto& hit : targets)
        if (SDL_PointInRect(&p, &hit.first)) {
            auto action = hit.second;
            action();
            return;
        }
    for (int i = 0; i < int(buttons.size()); ++i)
        if (SDL_PointInRect(&p, &buttons[i].r)) {
            if (reordering && i >= first) {
                run([this, i] {
                    reorder(i - view.selected);
                    reordering = false;
                });
                return;
            }
            view.selected = i;
            input(hold && i >= first && (view.page == Page::Home || view.page == Page::Files)
                      ? Input::Context
                      : Input::Accept);
            return;
        }
}

void App::add(SDL_Rect r, S title, S sub, Icon i, Action action, Color fill, Color tint, bool arrow) {
    buttons.push_back({r, std::move(title), std::move(sub), i, std::move(action), fill ? fill : t.panel,
                       tint ? tint : t.accent, arrow});
}
void App::row(int y, S title, S sub, Icon i, Action f, Color tint) {
    add({48, y, 1184, 72}, std::move(title), std::move(sub), i, std::move(f), 0, tint, true);
}
void App::paginate(int size, int count, int cols) {
    total = size;
    capacity = count;
    columns = cols;
    first = int(buttons.size());
    int last = std::max(0, (size + cols - 1) / cols * cols - count);
    view.offset = std::clamp(view.offset / cols * cols, 0, last);
}
void App::list(const std::vector<Entry>& items, int y, int count, std::function<void(Entry)> fn, S empty) {
    paginate(int(items.size()), count);
    if (items.empty()) {
        icon(view.page == Page::History ? History : Folder, 610, y + 48, 60, t.muted);
        text(640, y + 137, empty, t.muted, Body, 1100, 1);
    }
    for (int j = 0; j < count && view.offset + j < total; j++) {
        Entry e = items[view.offset + j];
        bool hist = view.page == Page::History;
        S name = hist ? dateTime(e.name.substr(5)) : e.name;
        S hint = e.dir                      ? ru("Открыть", "Open")
                 : hist                     ? ru("Восстановить", "Restore")
                 : view.page == Page::Files ? ru("Скачать", "Download")
                                            : ru("Выгрузить", "Upload");
        if (!e.dir && e.size >= 0)
            hint = bytes(e.size) + "    ·    " + hint;
        if (imageMode && view.page == Page::Browser && !e.dir)
            hint = ru("Выбрать", "Choose");
        bool marked = view.page == Page::Files && marks.count(e.name);
        row(
            y + j * 82, name, hist ? e.name + "    ·    " + hint : hint,
            marked  ? Check
            : e.dir ? Folder
            : hist  ? History
                    : fileIcon(e.name),
            [fn, e] { fn(e); },
            marked  ? t.mint
            : e.dir ? t.gold
                    : t.accent);
    }
}
void App::frame() {
    clear();
    if (picture(cfg.wallpaper, {0, 0, 1280, 720})) {
        box({0, 0, 1280, 720}, t.bg, 0, 255 * cfg.shade / 100);
        box({0, 0, 1280, 88}, t.bg, 0, 195);
        box({0, 596, 1280, 124}, t.bg, 0, 180);
    }
    icon(Nova, 45, 16, 57, cfg.theme == 2 ? t.accent : 0x26ddff);
    text(109, 44, "ChroNova", t.ink, Label);

    S name = (signingIn ? draft.url : cfg.account.url) == Koofr ? "Koofr" : "WebDAV";
    S state = signingIn ? ru("Подключение", "Connecting")
              : dav     ? ru("Подключено", "Connected")
                        : ru("Нет подключения", "Disconnected");
    S line = name + "   ·   " + state;
    if (dav && dav->available >= 0)
        line = ru("Свободно ", "Free ") + bytes(dav->available) + "    ·    " + line;
    if (dav && dav->used >= 0)
        line = ru("Занято ", "Used ") + bytes(dav->used) + "    ·    " + line;
    int w = measure(line, Small);
    box({1200 - w, 40, 10, 10}, dav && !signingIn ? t.mint : t.gold, 5);
    text(1230, 45, line, t.muted, Small, 898, 2);
    box({48, 87, 1184, 1}, t.line);
}
void App::busy() {
    lastDraw = SDL_GetTicks();
    frame();
    box({186, 208, 908, 282}, t.panel, 24);
    bool up = operation.rfind("PUT ", 0) == 0, down = operation.rfind("GET ", 0) == 0;
    Color c = down ? t.mint : t.accent;
    icon(up ? Upload : down ? Download : Cloud, 232, 248, 62, c);
    S label = signingIn ? ru("Подключение к облаку", "Connecting to cloud")
              : up      ? ru("Выгрузка", "Uploading")
              : down    ? ru("Загрузка", "Downloading")
                        : ru("Обновление данных", "Updating");
    text(318, 277, label, t.ink, Label, 710);
    text(235, 342, operation, t.muted, Body, 810);
    box({235, 390, 810, 10}, t.well, 5);
    int pct = length > 0 ? std::min(100, int(100.0 * done / length)) : 0;
    if (length > 0)
        box({235, 390, 810 * pct / 100, 10}, c, 5);
    text(235, 439,
         up || down ? ru("B   Отменить передачу", "B   Cancel transfer")
                    : ru("Не вынимай карту SD", "Keep the SD card inserted"),
         t.muted, Small, 415);
    if (done)
        text(1045, 439,
             bytes(done) + (length > 0 ? " / " + bytes(length) + "   " + std::to_string(pct) + "%" : ""), c,
             Small, 385, 2);
    present();
}
void App::home() {
    text(48, 136, ru("Мои каталоги", "My catalogs"), t.ink, Heading, 550);
    add(
        {730, 108, 264, 56}, ru("Новый каталог", "New catalog"), "", NewFolder,
        [this] {
            beforeNew = view;
            newProfiles = false;
            newName.clear();
            newGame = true;
            go(Page::New);
        },
        t.panel, t.gold);
    add({1010, 108, 222, 56}, ru("Настройки", "Settings"), "", Gear, [this] { showSettings(); });
    paginate(int(cfg.cats.size()), cfg.grid ? 10 : 5, cfg.grid ? 5 : 1);
    if (cfg.cats.empty()) {
        icon(NewFolder, 593, 271, 94, t.gold);
        text(640, 404, ru("Создай первый каталог", "Create your first catalog"), t.ink, Label, 1050, 1);
        text(640, 449,
             ru("Выбери игровую папку для сохранений или обычную для файлов.",
                "Choose a game folder for saves or a regular folder for files."),
             t.muted, Body, 1100, 1);
    }
    for (int i = 0; i < capacity && view.offset + i < total; i++) {
        auto& c = cfg.cats[view.offset + i];
        SDL_Rect r = cfg.grid ? SDL_Rect{48 + i % 5 * 240, 186 + i / 5 * 204, 224, 188}
                              : SDL_Rect{48, 185 + i * 82, 1184, 72};
        S meta = c.game ? (c.last().empty() ? ru("Нет синхронизаций", "Not synced")
                                            : dateTime(c.last()).substr(0, 16))
                        : (c.path.empty() ? ru("Файлы", "Files") : c.path);
        add(
            r, c.name, meta, c.game ? Game : Folder, [this, name = c.name] { openCat(name); }, 0,
            c.game ? t.accent : t.gold, true);
        buttons.back().tile = cfg.grid;
        buttons.back().cover = c.cover;
    }
}
void App::login() {
    text(48, 136, ru("Вход в облако", "Cloud account"), t.ink, Heading);
    text(1232, 136, ru("Используй пароль приложения", "Use an app password"), t.muted, Body, 565, 2);
    row(185, draft.url == Koofr ? "Koofr" : "WebDAV", draft.url, Earth, [this] { servicePicker(); });
    serviceButton(draft.url == Koofr ? 0 : 1);
    buttons.back().dropdown = true;
    row(267, ru("Электронная почта", "Email / username"),
        draft.email.empty() ? ru("Ввести адрес", "Enter email") : draft.email, Person, [this] {
            S email = draft.email;
            if (keyboard(ru("Почта или логин", "Email or username"), email) && email != draft.email) {
                draft.email = email;
                draft.password.clear();
                view.selected = 2;
            }
        });
    row(349, ru("Пароль приложения", "App password"),
        draft.password.empty() ? ru("После ввода начнётся подключение", "Submit to sign in") : "••••••••",
        Key, [this] {
            S secret;
            if (keyboard(ru("Пароль приложения", "App password"), secret, Field::Password) &&
                !secret.empty()) {
                draft.password = secret;
                if (draft.complete())
                    connectAccount();
            }
        });
    row(
        431, ru("Автовход", "Auto sign-in"),
        draft.remember
            ? ru("Вкл. · Пароль шифруется для этой консоли", "On · Password encrypted for this console")
            : ru("Выкл. · Пароль только на этот сеанс", "Off · Password for this session only"),
        draft.remember ? Check : Key,
        [this] {
            picker(ru("Автовход", "Auto sign-in"),
                   {ru("Выкл. · только на этот сеанс", "Off · this session only"),
                    ru("Вкл. · на этой консоли", "On · this console")},
                   draft.remember, [this](int enabled) {
                       bool enable = enabled;
                       // A switch for the active account takes effect immediately, even when offline.
                       if (draft.sameIdentity(cfg.account) && draft.complete() &&
                           draft.password == cfg.account.password) {
                           change([enable](Config& c) { c.account.remember = enable; });
                           message(enable ? ru("Автовход включён", "Auto sign-in enabled")
                                          : ru("Автовход ChroNova отключён. Сеанс остаётся открытым.",
                                               "Password removed from SD for future launches."));
                       }
                       draft.remember = enable;
                   });
        },
        draft.remember ? t.mint : t.muted);
    buttons.back().dropdown = true;
    add(
        {48, 520, 894, 68},
        draft.complete() ? ru("Подключиться", "Connect") : ru("Войти в облако", "Sign in"), "", Cloud,
        [this] { connectAccount(); }, t.upload, t.accent);
    add({960, 520, 272, 68}, cfg.russian ? "English" : "Русский", "", Earth, [this] {
        picker(ru("Язык", "Language"), {"English", "Русский"}, cfg.russian, [this](int i) {
            if (dav)
                change([=](Config& c) { c.russian = i; });
            else
                cfg.russian = i;
        });
    });
    buttons.back().arrow = buttons.back().dropdown = true;
}
void App::game() {
    text(48, 136, catName, t.ink, Heading, 710);
    text(1230, 136,
         cat().last().empty() ? ru("Синхронизаций пока нет", "Not synced yet")
                              : ru("Синхронизация · ", "Last sync · ") + dateTime(cat().last()),
         t.muted, Small, 470, 2);
    row(
        185, ru("Папка сохранений на SD", "Local save folder"),
        cat().localPath().empty() ? ru("Выбрать папку", "Select folder") : cat().localPath(), Folder,
        [this] { openBrowser(true); }, t.gold);
    if (cat().profiles) {
        buttons.back().r.w = 740;
        add(
            {804, 185, 428, 72}, ru("Профиль", "Profile"),
            cat().active.empty() ? ru("Основной", "Default") : cat().active, Person, [this] { profiles(); },
            0, t.accent, true);
        buttons.back().dropdown = true;
    }
    add(
        {48, 276, 583, 188}, ru("Выгрузить", "Upload saves"), ru("С карты SD в облако", "SD card to cloud"),
        Upload, [this] { syncGame(true); }, t.upload, t.accent);
    add(
        {649, 276, 583, 188}, ru("Скачать", "Download saves"),
        ru("Из облака на карту SD", "Cloud to SD card"), Download, [this] { syncGame(false); }, t.download,
        t.mint);
    add(
        {48, 483, 1184, 94}, ru("Старые сохранения", "Old saves"),
        ru("Восстановить из ZIP   ·   Лимит ", "Restore from ZIP   ·   Limit ") + std::to_string(keep()),
        History, [this] { openHistory(); }, 0, t.accent, true);
}
void App::context() {
    Page p = beforeMenu.page;
    bool folder = p == Page::Game || (p == Page::Home && menuItem >= 0 && menuItem < int(cfg.cats.size()));
    int x = 784;
    Uint32 elapsed = SDL_GetTicks() - menuStart;
    if (cfg.animate && elapsed < 155) {
        float left = 1 - elapsed / 155.f;
        x += int(left * left * 496);
        dirty = true;
    }
    box({0, 88, 1280, 552}, 0, 0, 70);
    box({x, 88, 496, 552}, t.panel, 0, 238);
    text(x + 28, 125, folder ? catName : ru("Действия", "Actions"), t.ink, Label, 440);
    std::vector<Button> all;
    auto option = [&](S label, Icon g, Action f) {
        add(
            {x + 24, 0, 424, 45}, label, "", g,
            [this, f] {
                view = beforeMenu;
                f();
            },
            t.well,
            (g == Close || g == Trash) ? t.alert
            : g == Folder              ? t.gold
                                       : t.accent,
            true);
        all.push_back(std::move(buttons.back()));
        buttons.pop_back();
    };
    if (folder)
        folderActions(option);
    if (p == Page::Files)
        fileActions(option);
    if (p == Page::Home || p == Page::Files || p == Page::History)
        option(ru("Обновить", "Refresh"), Reload, [this, p] {
            if (p == Page::Home)
                change([this](Config& next) { refresh(next, *dav); });
            else if (p == Page::History)
                openHistory();
            else
                refreshFiles(cloudSub);
            message(ru("Список обновлён", "Refreshed"));
        });
    if (p == Page::Settings)
        option(ru("Проверить обновления", "Check for updates"), Reload, [this] { checkRelease(); });
    if (p == Page::Browser)
        option(ru("Закрыть проводник", "Close browser"), Close, [this] { view = beforeBrowser; });
    if (p == Page::Files)
        option(ru("Папка на SD", "SD folder"), Folder, [this] { openBrowser(true); });
    if (p == Page::Game)
        option(ru("Старые сохранения", "Old saves"), History, [this] { openHistory(); });
    if ((p == Page::Settings || p == Page::Login) && (dav || cfg.account.remember) &&
        !cfg.account.email.empty())
        option(ru("Забыть пароль и выйти", "Forget password and sign out"), Key, [this] {
            confirm(ru("Удалить сохранённый пароль?", "Remove saved password?"),
                    ru("Каталоги, пути и файлы сохранятся.", "Folders and paths will stay."),
                    [this] { forget(); });
        });
    if (!folder && dav && p != Page::Settings && p != Page::Login)
        option(ru("Настройки", "Settings"), Gear, [this] { showSettings(); });
    if (p != Page::Home && p != Page::Login && dav)
        option(ru("Мои каталоги", "My folders"), Grid, [this] { go(Page::Home); });
    if (!folder)
        option(ru("Закрыть ChroNova", "Exit ChroNova"), Exit, [this] { quit = true; });
    paginate(int(all.size()), 9);
    for (int j = 0; j < capacity && view.offset + j < total; j++) {
        auto item = all[view.offset + j];
        item.r.y = 157 + 52 * j;
        buttons.push_back(std::move(item));
    }
    targets.push_back({{0, 88, x, 552}, [this] { input(Input::Back); }});
}
void App::build() {
    switch (view.page) {
    case Page::Choice: {
        box({0, 88, 1280, 552}, 0, 0, 110);
        box({225, 98, 830, 527}, t.panel, 22);
        text(255, 137, choiceTitle, t.ink, Label, 775);
        paginate(int(choices.size()), 6);
        for (int j = 0; j < capacity && view.offset + j < total; j++) {
            int i = view.offset + j;
            add(
                {253, 178 + j * 72, 774, 60}, choices[i], "", None,
                [this, i] {
                    auto callback = choose;
                    view = beforeChoice;
                    callback(i);
                },
                t.well, t.ink, true);
            if (services)
                serviceButton(i);
        }
        break;
    }
    case Page::Events:
        text(48, 136, ru("История синхронизаций", "Sync history"), t.ink, Heading);
        paginate(int(cfg.events.size()), 5);
        if (!total)
            text(640, 342, ru("Здесь появятся завершённые операции", "Completed operations will appear here"),
                 t.muted, Body, 1100, 1);
        for (int j = 0; j < capacity && view.offset + j < total; j++)
            row(185 + j * 82, cfg.events[view.offset + j], "", Clock,
                [this, j] { message(cfg.events[view.offset + j]); });
        break;
    case Page::Login:
        login();
        break;
    case Page::Home:
        home();
        break;
    case Page::Settings:
        settings();
        break;
    case Page::Game:
        game();
        break;
    case Page::Menu:
        context();
        break;
    case Page::New:
        text(48, 136, ru("Новый каталог", "New catalog"), t.ink, Heading);
        row(
            185, ru("Название", "Name"), newName.empty() ? ru("Ввести название", "Enter name") : newName,
            NewFolder, [this] { keyboard(ru("Название", "Catalog name"), newName); }, t.gold);
        add(
            {48, 280, 583, 178}, ru("Игровая папка", "Game folder"),
            ru("Сохранения и история ZIP", "Saves and ZIP backups"), Game, [this] { newGame = true; },
            newGame ? t.upload : t.panel, t.accent);
        add(
            {649, 280, 583, 178}, ru("Обычная папка", "Regular folder"),
            ru("Файлы и вложенные папки", "Files and subfolders"), Folder, [this] { newGame = false; },
            !newGame ? t.upload : t.panel, t.gold);
        add(
            {48, 481, 1184, 94}, ru("Создать", "Create"),
            newGame ? ru("Игровая папка", "Game folder") : ru("Обычная папка", "Regular folder"), Check,
            [this] {
                if (!newGame) {
                    createCatalog();
                    return;
                }
                if (!safeName(newName) || newName.front() == '_')
                    throw Error("Invalid catalog name");
                picker(ru("Использовать несколько профилей?", "Use multiple profiles?"),
                       {ru("Нет · один профиль", "No · one profile"),
                        ru("Да · можно изменить в свойствах", "Yes · change later in properties")},
                       0, [this](int i) {
                           newProfiles = i;
                           createCatalog();
                       });
            },
            t.download, t.mint);
        break;
    case Page::Files:
        text(48, 136, catName + (cloudSub.empty() ? "" : "  /  " + cloudSub), t.ink, Heading, 1184);
        row(
            185, ru("Папка для загрузок", "Download destination"),
            cat().path.empty() ? ru("Выбрать на SD", "Choose on SD") : cat().path, Folder,
            [this] { openBrowser(true); }, t.gold);
        add(
            {48, 267, 583, 72}, ru("Выгрузить файл", "Upload file"), "", Upload,
            [this] { openBrowser(false); }, t.upload, t.accent);
        add(
            {649, 267, 583, 72}, ru("Новая папка", "New subfolder"), "", NewFolder,
            [this] {
                S n;
                if (keyboard(ru("Название папки", "Folder name"), n)) {
                    if (!safeName(n) || (cloudSub.empty() && n == "_game"))
                        throw Error(ru("Недопустимое имя", "Invalid folder name"));
                    regularTarget(n);
                    S p = join(remoteFiles(), n);
                    if (dav->present(p))
                        throw Error(ru("Имя уже занято", "Name already in use"));
                    dav->createDirectory(p);
                    refreshFiles(cloudSub);
                }
            },
            t.panel, t.gold);
        list(
            cloud, 349, 3,
            [this](Entry e) {
                if (e.dir)
                    refreshFiles(cloudSub.empty() ? e.name : join(cloudSub, e.name));
                else
                    downloadFile(e);
            },
            ru("Здесь пока нет файлов", "No files yet"));
        break;
    case Page::Browser:
        text(48, 136, pickingPath ? ru("Выбор папки", "Select a folder") : ru("Выбор файла", "Select a file"),
             t.ink, Heading, 490);
        text(1230, 136, browser, t.muted, Body, 705, 2);
        if (pickingPath)
            add(
                {48, 185, 781, 72}, ru("Выбрать эту папку", "Select this folder"), "", Check,
                [this] { chooseLocal(browser); }, t.download, t.mint);
        add({pickingPath ? 847 : 48, 185, pickingPath ? 385 : 1184, 72},
            ru("Закрыть проводник", "Close browser"), "", Close, [this] { view = beforeBrowser; });
        list(
            local, 267, 4,
            [this](Entry e) {
                S path = join(browser, e.name);
                if (e.dir)
                    navigateSD(path);
                else
                    chooseLocal(path);
            },
            pickingPath ? ru("Нет вложенных папок", "No subfolders") : ru("Нет файлов", "No files"));
        break;
    case Page::History:
        text(48, 136, ru("Старые сохранения", "Old saves"), t.ink, Heading, 735);
        text(1230, 136,
             ru("Архивов · ", "Backups · ") + std::to_string(archives.size()) +
                 ru("    Лимит · ", "    Limit · ") + std::to_string(keep()),
             t.muted, Body, 440, 2);
        list(
            archives, 185, 5, [this](Entry e) { syncGame(false, e.name); },
            ru("Архивы появятся после изменения сохранений", "Backups appear after saves change"));
        break;
    case Page::Limit:
        text(48, 136, ru("Архивы сохранений", "Save history"), t.ink, Heading);
        box({48, 185, 1184, 290}, t.panel, 21);
        text(640, 231, perGame ? catName : ru("Количество ZIP на каждую игру", "ZIP backups per game"), t.ink,
             Label, 1100, 1);
        add({337, 270, 120, 92}, "", "", Minus, [this] { proposed = std::max(1, proposed - 1); }, t.well);
        add(
            {478, 270, 324, 92}, std::to_string(proposed), "", None,
            [this] {
                S n = std::to_string(proposed);
                if (!keyboard(ru("Введи число от 1 до 99", "Enter a number from 1 to 99"), n, Field::Number))
                    return;
                if (n.empty() || n.size() > 2 || n.find_first_not_of("0123456789") != S::npos || n == "0" ||
                    n == "00")
                    throw Error(ru("Введи число от 1 до 99", "Enter 1 to 99"));
                proposed = std::stoi(n);
            },
            t.upload);
        add(
            {823, 270, 120, 92}, "", "", Plus, [this] { proposed = std::min(MaxLimit, proposed + 1); },
            t.well);
        text(
            640, 403,
            ru("От 1 до 99. Текущие файлы хранятся отдельно.", "Choose 1 to 99. Current files are separate."),
            t.ink, Body, 1110, 1);
        text(640, 442,
             ru("Лишние архивы удаляются после успешной выгрузки изменений в этой игре.",
                "Excess backups are removed only after a successful upload of changed saves for that game."),
             t.muted, Small, 1110, 1);
        add(
            {48, 501, 1184, 80}, ru("Применить", "Apply"), "", Check,
            [this] {
                auto apply = [this] {
                    if (perGame)
                        editCat([this](Catalog& c) { c.limit = proposed; });
                    else
                        change([this](Config& c) { c.limit = proposed; });
                    view = beforeLimit;
                    message(ru("Лимит сохранён", "Limit saved"));
                };
                int old = perGame ? keep() : cfg.limit;
                if (proposed < old)
                    confirm(ru("Уменьшить лимит архивов?", "Lower the backup limit?"),
                            ru("Было ", "Current limit: ") + std::to_string(old) +
                                ru("   ·   Станет ", "   ·   New limit: ") + std::to_string(proposed) +
                                ru(" на профиль", " per profile"),
                            apply,
                            ru("После выгрузки изменений самые старые ZIP сверх лимита будут удалены.",
                               "After changed saves upload successfully, the oldest ZIPs above the limit "
                               "will be deleted."));
                else
                    apply();
            },
            t.download, t.mint);
        break;
    case Page::Confirm:
        box({120, 172, 1040, 365}, t.panel, 25);
        icon(Info, 166, 224, 46, t.gold);
        text(235, 247, prompt, t.ink, Label, 875);
        text(170, 315, detail, t.ink, Body, 940);
        text(170, 362, note, t.muted, Small, 940);
        add({170, 410, 457, 78}, ru("Отмена", "Cancel"), "", Close, [this] { back(); }, t.well, t.muted);
        add(
            {653, 410, 457, 78}, ru("Подтвердить", "Confirm"), "", Check,
            [this] {
                auto f = std::move(pending);
                pending = {};
                view = beforeConfirm;
                if (f)
                    f();
            },
            t.upload, t.accent);
        break;
    }
}
void App::drawButton(const Button& b, bool focused) {
    SDL_Rect r = b.r;
    int x = r.x + 22, mid = r.y + r.h / 2;
    if (focused) {
        box({r.x - 4, r.y - 4, r.w + 8, r.h + 8}, t.accent, 20);
        box({r.x - 1, r.y - 1, r.w + 2, r.h + 2}, t.bg, 17);
    }
    box(r, b.fill, std::min(16, r.h / 3), focused ? 255 : cfg.opacity * 255 / 100);
    if (b.tile) {
        SDL_Rect thumb{r.x + 8, r.y + 8, 208, 110};
        if (!picture(b.cover, thumb)) {
            box(thumb, b.glyph == Game ? t.upload : t.well, 12);
            icon(b.glyph, r.x + 82, r.y + 33, 60, b.tint);
        }
        text(r.x + 13, r.y + 139, b.label, t.ink, Body, 198);
        text(r.x + 13, r.y + 166, b.sub, t.muted, Small, 198);
        return;
    }
    if (!b.badge.empty()) {
        icon(b.glyph, x, mid - 17, 34, b.tint);
        int width = measure(b.badge, Small) + 26;
        int left = r.x + r.w - width - (b.dropdown ? 58 : 20);
        box({left, mid - 17, width, 34}, b.badgeColor, 10);
        box({left + 1, mid - 16, width - 2, 32}, b.fill, 9);
        text(left + width / 2, mid, b.badge, b.badgeColor, Small, width, 1);
        text(x + 50, mid, b.label, t.ink, Body, left - x - 64);
        text(x + 205, mid, b.sub, t.muted, Small, left - x - 225);
        if (b.dropdown)
            icon(Down, r.x + r.w - 42, mid - 12, 24, t.muted);
        return;
    }
    bool tall = r.h >= 110;
    if (b.sub.empty() && !b.arrow) {
        int w = measure(b.label, Body) + (b.glyph == None ? 0 : b.label.empty() ? 36 : 45);
        x = std::max(r.x + 15, r.x + (r.w - w) / 2);
    }
    if (!b.cover.empty() && picture(b.cover, {x, mid - 24, 78, 48}))
        x += 94;
    else if (b.glyph != None) {
        int d = tall ? (r.h > 150 ? 70 : 45) : 34;
        if (tall && b.arrow) {
            box({x, mid - 35, 70, 70}, b.glyph == Game ? t.upload : t.well, 20);
            icon(b.glyph, x + 12, mid - d / 2, d, b.tint);
            x += 90;
        } else {
            if (tall)
                x += 17;
            icon(b.glyph, x, mid - d / 2, d, b.tint);
            x += d + (tall ? 27 : 13);
        }
    }
    int w = r.x + r.w - x - (b.arrow ? 58 : 19);
    if (b.arrow)
        icon(b.dropdown ? Down : Next, r.x + r.w - 42, mid - 12, 24, t.muted);
    bool stacked = !b.sub.empty() && (tall || !b.arrow || r.h > 80);
    if (stacked) {
        text(x, mid - (tall ? 17 : 15), b.label, tall && !b.arrow ? b.tint : t.ink, Label, w);
        text(x, mid + (tall ? 21 : 17), b.sub, t.muted, tall && !b.arrow ? Body : Small, w);
    } else if (!b.sub.empty()) {
        int titleW = std::min(measure(b.label, Body), w * 55 / 100);
        text(x, mid, b.label, t.ink, Body, titleW);
        text(x + w, mid, b.sub, t.muted, Small, w - titleW - 20, 2);
    } else if (b.glyph == None && b.arrow) {
        text(x, mid, b.label, t.ink, Body, w);
    } else if (b.glyph == None) {
        text(r.x + r.w / 2, mid, b.label, t.ink, Heading, r.w - 30, 1);
    } else
        text(x, mid, b.label, b.fill == t.panel ? t.ink : b.tint, Body, w);
}
void App::footer() {
    box({48, 640, 1184, 1}, t.line);
    auto hint = [this](int x, S key, S caption, Input k) {
        box({x, 663, 35, 34}, t.well, 11);
        if (key == "-")
            icon(Minus, x + 4, 667, 27, t.ink);
        else
            text(x + 17, 680, key, t.ink, Small, 33, 1);
        text(x + 46, 680, caption, t.ink, Small, 162);
        targets.push_back({{x - 6, 648, 58 + measure(caption, Small), 65}, [this, k] { input(k); }});
    };
    Page p = view.page;
    bool exit = p == Page::Login && !dav;
    S backCaption = exit                                        ? ru("Выход", "Exit")
                    : p == Page::Browser && browser != "sdmc:/" ? ru("На уровень выше", "Up one level")
                                                                : ru("Назад", "Back");
    S action = ru("Выбрать", "Select");
    if (p == Page::Settings)
        action = ru("Изменить", "Change");
    if (p == Page::Home && view.selected >= 2)
        action = ru("Открыть", "Open");
    if (reordering)
        action = ru("Готово", "Done");
    if (p == Page::Limit && view.selected == 1)
        action = ru("Ввести", "Enter");
    if (p == Page::Files && view.selected >= first)
        action = cloud.at(view.offset + view.selected - first).dir ? ru("Открыть", "Open")
                                                                   : ru("Скачать", "Download");
    if (p == Page::Confirm)
        action = view.selected ? ru("Да", "Yes") : ru("Отмена", "Cancel");
    if (!buttons.empty())
        hint(48, "A", action, Input::Accept);
    if (p == Page::Home && cfg.cats.empty())
        text(242, 680, ru("Стик · Навигация", "Stick · Move"), t.muted, Small, 200);
    else
        hint(242, "B",
             reordering        ? ru("Готово", "Done")
             : p == Page::Home ? (view.selected >= 2 ? ru("К меню", "Menu") : ru("К папкам", "Folders"))
                               : backCaption,
             Input::Back);
    if (p != Page::Confirm && p != Page::Choice && p != Page::Events && !reordering)
        hint(443, "X",
             p == Page::Menu                      ? ru("Закрыть", "Close")
             : p == Page::Home || p == Page::Game ? ru("Свойства", "Properties")
                                                  : ru("Действия", "Actions"),
             Input::Context);
    if (p == Page::Files)
        hint(623, "Y", ru("Метка", "Mark"), Input::Mark);
    if (p != Page::Confirm && !exit)
        hint(1086, "-", ru("Выход", "Exit"), Input::Exit);
    if (total > capacity && capacity > 0) {
        int position = view.offset + std::max(0, view.selected - first) + 1;
        hint(792, "L", "", Input::Prev);
        text(873, 680, std::to_string(position) + " / " + std::to_string(total), t.ink, Small, 145, 1);
        hint(975, "R", "", Input::Next);
    } else if (p == Page::Limit) {
        icon(Left, 786, 668, 24, t.muted);
        icon(Right, 924, 668, 24, t.muted);
        text(867, 680, ru("Число", "Value"), t.muted, Small, 110, 1);
    }
    S hintLine = status;
    if (p == Page::Settings) {
        if (hintLine.empty() && !release.empty())
            hintLine = ru("Последний релиз GitHub · ", "Latest on GitHub · ") + release;
        text(389, 617, hintLine, error ? t.alert : t.mint, Small, 835);
        return;
    }
    if (p == Page::Menu || p == Page::Choice)
        return;
    if (p == Page::Files && !marks.empty() && hintLine.empty())
        hintLine = ru("Выбрано · ", "Selected · ") + std::to_string(marks.size());
    if (hintLine.empty() && p == Page::Game)
        hintLine = ru("Перед синхронизацией закрой игру на обоих устройствах.",
                      "Close the game on both devices before syncing.");
    if (p == Page::Home && reordering)
        hintLine = ru("Перемещение · выбери место стрелками, затем нажми A",
                      "Reordering · move with the D-pad and finish with A");
    if (hintLine.empty() && p == Page::Home && view.selected >= 2 &&
        view.offset + view.selected - 2 < int(cfg.cats.size())) {
        auto& item = cfg.cats[view.offset + view.selected - 2];
        hintLine = item.name + "   ·   " +
                   (!item.notes.empty()        ? item.notes
                    : item.localPath().empty() ? ru("Указать путь на SD", "Choose an SD path")
                                               : item.localPath());
    }
    text(49, 615, hintLine, status.empty() ? t.muted : error ? t.alert : t.mint, Small, 1182);
}
void App::paint() {
    buttons.clear();
    targets.clear();
    first = capacity = total = 0;
    columns = 1;
    build();
    view.selected = std::clamp(view.selected, 0, std::max(0, int(buttons.size()) - 1));
    int offset = 0, step = 0;
    Uint32 elapsed = SDL_GetTicks() - scrollStart;
    if (slide && scrollPage == view.page && cfg.animate && elapsed < 100 &&
        first + columns < int(buttons.size())) {
        float left = 1 - elapsed / 100.f;
        step = buttons[first + columns].r.y - buttons[first].r.y;
        offset = int(slide * left * left * step);
        dirty = true;
    } else if (view.page == scrollPage)
        slide = 0;
    for (int i = 0; i < int(buttons.size()); i++) {
        auto b = buttons[i];
        if (offset && i == first) {
            SDL_Rect clip{0, b.r.y - 5, 1280, step * (capacity / columns)};
            SDL_RenderSetClipRect(renderer, &clip);
            for (auto old : departing) {
                old.r.y += offset - slide * step;
                drawButton(old, false);
            }
        }
        if (capacity && i >= first)
            b.r.y += offset;
        drawButton(b, i == view.selected);
    }
    SDL_RenderSetClipRect(renderer, nullptr);
    if (view.page == Page::New)
        icon(Check, newGame ? 568 : 1169, 304, 33, t.mint);
}
void App::render() {
    dirty = false;
    t = themes[cfg.theme];
    frame();
    if (view.page == Page::Menu || view.page == Page::Choice) {
        auto top = view;
        view = top.page == Page::Menu ? beforeMenu : beforeChoice;
        paint();
        view = top;
    }
    paint();
    footer();
    present();
}
} // namespace app
