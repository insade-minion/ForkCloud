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
        auto state = readSettings(file, cfg);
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
        if (!draft.sameIdentity(cfg.account))
            next.cats.clear();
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
    message(ru("Пароль удалён с карты SD", "Saved password removed"));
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
    dav->mk(p);
    if (newGame) {
        dav->mk(join(p, "_game"));
        dav->mk(join(p, "backups"));
    }
    cfg.cats.push_back({newName, newGame, ""});
    go(Page::Home, 2);
    int batch = cfg.grid ? 6 : 5;
    view.offset = ((int(cfg.cats.size()) - 1) / batch) * batch;
    view.selected += (int(cfg.cats.size()) - 1) % batch;
    save();
    message(ru("Каталог создан", "Catalog created"));
}
void App::openCat(const S& name) {
    parentView = view;
    catName = name;
    cloudSub.clear();
    if (cat().game)
        go(Page::Game);
    else
        refreshFiles("");
}
void App::refreshFiles(S sub) {
    auto result = dav->list(sub.empty() ? remoteCat() : join(remoteCat(), sub));
    cloudSub = std::move(sub);
    cloud = std::move(result);
    go(Page::Files);
}
void App::navigateSD(const S& path) {
    auto result = localList(path);
    if (pickingPath)
        result.erase(std::remove_if(result.begin(), result.end(), [](auto& e) { return !e.dir; }),
                     result.end());
    browser = path;
    local = std::move(result);
    go(Page::Browser);
}
void App::openBrowser(bool path) {
    beforeBrowser = view;
    pickingPath = path;
    navigateSD(isDir(cat().path) ? cat().path : "sdmc:/");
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
    if (pickingPath) {
        if (cat().game)
            validateGamePath(p);
        change([&](Config& next) {
            for (auto& c : next.cats)
                if (c.name == catName) {
                    if (c.path != p)
                        c.lastSync.clear();
                    c.path = p;
                }
        });
        view = beforeBrowser;
        message(ru("Папка сохранена", "Path saved"));
        return;
    }
    const S n = p.substr(p.find_last_of('/') + 1), dest = join(remoteFiles(), n);
    if (cloudSub.empty() && n == "_game")
        throw Error("Reserved name: _game");
    for (auto& e : cloud)
        if (e.name == n && e.dir)
            throw Error(ru("В облаке есть папка с этим именем", "A cloud folder has this name"));
    const bool overwrite = dav->present(dest);
    auto send = [this, p, dest, overwrite, n] {
        S temp = dest + ".fc_incoming_" + uniqueId();
        while (dav->present(temp))
            temp = dest + ".fc_incoming_" + uniqueId();
        dav->put(temp, p);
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
        dav->get(src, temp);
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
    archives = Sync(*dav, work, cfg.limit).history(remoteCat());
    go(Page::History);
}
void App::syncGame(bool upload, S archive) {
    if (cat().path.empty())
        throw Error(ru("Сначала выбери папку сохранений", "Choose a save folder first"));
    S question = upload            ? ru("Обновить файлы в облаке?", "Update cloud files?")
                 : archive.empty() ? ru("Заменить папку сохранений на SD?", "Replace save folder on SD?")
                                   : ru("Восстановить архив на SD?", "Restore this backup on SD?");
    S desc = upload ? ru("Закрой игру на обоих устройствах. Лимит архивов на игру — ",
                         "Close the game on both devices. Backup limit per game: ") +
                          std::to_string(cfg.limit)
                    : ru("Закрой игру. Прежняя папка останется рядом на SD.",
                         "Close the game. Your old folder will be kept on SD.");
    confirm(
        question, (archive.empty() ? catName : archive) + "   ·   " + cat().path,
        [this, upload, archive] {
            Sync sync(*dav, work, cfg.limit);
            if (upload) {
                bool changed = sync.publish(remoteCat(), cat().path);
                message(changed ? ru("Сохранения выгружены", "Saves uploaded")
                                : ru("Изменений нет. Архив не создан.", "No changes. No backup created."));
            } else {
                sync.load(remoteCat(), cat().path, archive);
                go(Page::Game);
                message(archive.empty() ? ru("Сохранения скачаны", "Saves downloaded")
                                        : ru("Архив восстановлен на SD", "Backup restored on SD"));
            }
            cat().lastSync = stamp();
            save();
        },
        desc);
}

void App::back() {
    switch (view.page) {
    case Page::Confirm:
        pending = {};
        view = beforeConfirm;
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
        go(Page::Game, 3);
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
        go(Page::Settings, 3);
        break;
    case Page::Settings:
        go(Page::Home, 1);
        break;
    case Page::New:
        go(Page::Home);
        break;
    case Page::Home:
        go(Page::Home);
        break;
    }
}
void App::menu() {
    if (view.page == Page::Menu) {
        back();
        return;
    }
    if (view.page == Page::Confirm)
        return;
    beforeMenu = view;
    go(Page::Menu);
}
void App::scroll(int by) {
    if (capacity <= 0 || total <= capacity)
        return;
    int start = std::clamp(view.offset + by * capacity, 0, ((total - 1) / capacity) * capacity);
    if (start != view.offset) {
        view.offset = start;
        view.selected = first;
    }
}
void App::move(int dx, int dy) {
    if (buttons.empty())
        return;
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
            scroll(1);
            view.selected += std::min(col, total - view.offset - 1);
            return;
        }
        if (dy < 0 && best < first && view.offset > 0) {
            int col = (view.selected - first) % columns;
            scroll(-1);
            view.selected = first + capacity - columns + col;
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
        move((k == Input::Right) - (k == Input::Left), (k == Input::Down) - (k == Input::Up));
    dirty = true;
}
void App::touch(int x, int y) {
    SDL_Point p{x, y};
    for (auto& hit : targets)
        if (SDL_PointInRect(&p, &hit.first)) {
            auto action = hit.second;
            action();
            return;
        }
    for (int i = 0; i < int(buttons.size()); ++i)
        if (SDL_PointInRect(&p, &buttons[i].r)) {
            view.selected = i;
            input(Input::Accept);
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
    view.offset = std::clamp(view.offset, 0, std::max(0, (size - 1) / count * count));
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
        row(
            y + j * 82, name, hist ? e.name + "    ·    " + hint : hint,
            e.dir  ? Folder
            : hist ? History
                   : fileIcon(e.name),
            [fn, e] { fn(e); }, e.dir ? t.gold : t.accent);
    }
}
void App::frame() {
    clear();
    icon(Cloud, 46, 19, 51, t.accent);
    text(109, 44, "Fork Cloud", t.ink, Label);
    text(126 + measure("Fork Cloud", Label), 46, "0.2.0", t.muted, Small);
    S name = (signingIn ? draft.url : cfg.account.url) == Koofr ? "Koofr" : "WebDAV";
    S state = signingIn ? ru("Подключение", "Connecting")
              : dav     ? ru("Подключено", "Connected")
                        : ru("Нет подключения", "Disconnected");
    S line = name + "   ·   " + state;
    int w = measure(line, Small);
    box({1200 - w, 40, 10, 10}, dav && !signingIn ? t.mint : t.gold, 5);
    text(1230, 45, line, t.muted, Small, 560, 2);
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
    text(235, 439, ru("Не вынимай карту SD", "Keep the SD card inserted"), t.muted, Small, 415);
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
            newName.clear();
            newGame = true;
            go(Page::New);
        },
        t.upload, t.accent);
    add({1010, 108, 222, 56}, ru("Настройки", "Settings"), "", Gear, [this] { go(Page::Settings); });
    paginate(int(cfg.cats.size()), cfg.grid ? 6 : 5, cfg.grid ? 2 : 1);
    if (cfg.cats.empty()) {
        icon(NewFolder, 593, 271, 94, t.gold);
        text(640, 404, ru("Создай первый каталог", "Create your first catalog"), t.ink, Label, 1050, 1);
        text(640, 449,
             ru("Выбери игровую папку для сохранений или обычную для файлов.",
                "Choose a game folder for saves or a regular folder for files."),
             t.muted, Body, 1100, 1);
    }
    for (int i = 0; i < capacity && view.offset + i < total; i++) {
        auto c = cfg.cats[view.offset + i];
        SDL_Rect r = cfg.grid ? SDL_Rect{48 + (i % 2) * 601, 190 + i / 2 * 136, 583, 118}
                              : SDL_Rect{48, 185 + i * 82, 1184, 72};
        S type = c.game ? ru("Сохранения", "Game saves") : ru("Файлы", "Files");
        S hint = c.path.empty() ? ru("Указать папку на SD", "Choose an SD folder") : c.path;
        add(
            r, c.name, type + "   ·   " + hint, c.game ? Game : Folder, [this, c] { openCat(c.name); }, 0,
            c.game ? t.accent : t.gold, true);
    }
}
void App::login() {
    text(48, 136, ru("Вход в облако", "Cloud account"), t.ink, Heading);
    text(1232, 136, ru("Используй пароль приложения", "Use an app password"), t.muted, Body, 565, 2);
    row(185, ru("Сервер", "Server"), draft.url, Earth, [this] {
        S url = draft.url;
        if (keyboard(ru("Сервер HTTPS WebDAV", "HTTPS WebDAV server"), url) && url != draft.url) {
            draft.url = url;
            draft.password.clear();
        }
    });
    row(267, ru("Электронная почта", "Email / username"),
        draft.email.empty() ? ru("Ввести адрес", "Enter email") : draft.email, Person, [this] {
            S email = draft.email;
            if (keyboard(ru("Почта Koofr", "Koofr email"), email) && email != draft.email) {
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
            bool enable = !draft.remember;
            // A switch for the active account takes effect immediately, even when offline.
            if (draft.sameIdentity(cfg.account) && draft.complete() &&
                draft.password == cfg.account.password) {
                change([enable](Config& c) { c.account.remember = enable; });
                message(enable ? ru("Автовход включён", "Auto sign-in enabled")
                               : ru("Пароль удалён с SD. Сеанс остаётся открытым.",
                                    "Password removed from SD for future launches."));
            }
            draft.remember = enable;
        },
        draft.remember ? t.mint : t.muted);
    add(
        {48, 520, 894, 68},
        draft.complete() ? ru("Подключиться", "Connect") : ru("Войти в облако", "Sign in"), "", Cloud,
        [this] { connectAccount(); }, t.upload, t.accent);
    add({960, 520, 272, 68}, cfg.russian ? "English" : "Русский", "", Earth, [this] {
        if (dav)
            change([](Config& c) { c.russian = !c.russian; });
        else
            cfg.russian = !cfg.russian;
    });
}
void App::settings() {
    text(48, 136, ru("Настройки", "Settings"), t.ink, Heading);
    const S names[] = {ru("Ночь", "Night"), ru("Сумерки", "Dusk"), ru("День", "Day")};
    row(
        185, ru("Цветовая тема", "Colour theme"), names[cfg.theme], Sun,
        [this] { change([](Config& c) { c.theme = (c.theme + 1) % 3; }); }, t.gold);
    row(267, ru("Вид каталогов", "Catalog layout"), cfg.grid ? ru("Плитки", "Tiles") : ru("Список", "List"),
        cfg.grid ? Grid : List, [this] { change([](Config& c) { c.grid = !c.grid; }); });
    row(349, ru("Язык", "Language"), cfg.russian ? "Русский" : "English", Earth,
        [this] { change([](Config& c) { c.russian = !c.russian; }); });
    row(431, ru("Архивы сохранений", "Save history"),
        ru("На каждую игру · ", "Per game · ") + std::to_string(cfg.limit), History, [this] {
            proposed = cfg.limit;
            go(Page::Limit, 1);
        });
    row(
        513, ru("Облачный аккаунт", "Cloud account"),
        cfg.account.email + (cfg.account.remember
                                 ? ru("   ·   Автовход включён", "   ·   Auto sign-in on")
                                 : ru("   ·   Автовход выключен", "   ·   Auto sign-in off")),
        Person, [this] { showLogin(); }, t.mint);
}
void App::game() {
    text(48, 136, catName, t.ink, Heading, 710);
    text(1230, 136,
         cat().lastSync.empty() ? ru("Синхронизаций пока нет", "Not synced yet")
                                : ru("Синхронизация · ", "Last sync · ") + dateTime(cat().lastSync),
         t.muted, Small, 470, 2);
    row(
        185, ru("Папка сохранений на SD", "Local save folder"),
        cat().path.empty() ? ru("Выбрать папку", "Select folder") : cat().path, Folder,
        [this] { openBrowser(true); }, t.gold);
    add(
        {48, 276, 583, 188}, ru("Выгрузить", "Upload saves"), ru("С карты SD в облако", "SD card to cloud"),
        Upload, [this] { syncGame(true); }, t.upload, t.accent);
    add(
        {649, 276, 583, 188}, ru("Скачать", "Download saves"),
        ru("Из облака на карту SD", "Cloud to SD card"), Download, [this] { syncGame(false); }, t.download,
        t.mint);
    add(
        {48, 483, 1184, 94}, ru("Старые сохранения", "Old saves"),
        ru("Восстановить из ZIP   ·   Лимит ", "Restore from ZIP   ·   Limit ") + std::to_string(cfg.limit),
        History, [this] { openHistory(); }, 0, t.accent, true);
}
void App::context() {
    text(48, 136, ru("Действия", "Actions"), t.ink, Heading);
    int y = 185;
    auto option = [&](S name, Icon g, Action f) {
        row(y, name, "", g, [this, f] {
            view = beforeMenu;
            f();
        });
        y += 82;
    };
    Page p = beforeMenu.page;
    if (p == Page::Home || p == Page::Files || p == Page::History) {
        option(ru("Обновить", "Refresh"), Reload, [this, p] {
            if (p == Page::Home)
                change([this](Config& copy) { refresh(copy, *dav); });
            else if (p == Page::History)
                openHistory();
            else
                refreshFiles(cloudSub);
            message(ru("Список обновлён", "Refreshed"));
        });
    }
    if (p == Page::Browser)
        option(ru("Закрыть проводник", "Close SD browser"), Close, [this] { view = beforeBrowser; });
    if (p == Page::Game || p == Page::Files)
        option(ru("Сменить папку на SD", "Change SD folder"), Folder, [this] { openBrowser(true); });
    if (p == Page::Game)
        option(ru("Старые сохранения", "Old saves"), History, [this] { openHistory(); });
    if (dav && p != Page::Settings && p != Page::Login)
        option(ru("Настройки", "Settings"), Gear, [this] { go(Page::Settings); });
    if ((p == Page::Settings || p == Page::Login) && (dav || cfg.account.remember) &&
        !cfg.account.email.empty())
        option(ru("Забыть пароль и выйти из аккаунта", "Forget password and sign out"), Key, [this] {
            confirm(ru("Удалить сохранённый пароль?", "Remove saved password?"),
                    ru("Каталоги, пути и файлы сохранятся.", "Catalogs, paths and files will stay."),
                    [this] { forget(); });
        });
    if (p != Page::Home && p != Page::Login && dav)
        option(ru("Мои каталоги", "My catalogs"), Grid, [this] { go(Page::Home); });
    option(ru("Закрыть Fork Cloud", "Exit Fork Cloud"), Exit, [this] { quit = true; });
}
void App::build() {
    switch (view.page) {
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
            [this] { createCatalog(); }, t.download, t.mint);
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
                    S p = join(remoteFiles(), n);
                    if (dav->present(p))
                        throw Error(ru("Имя уже занято", "Name already in use"));
                    dav->mk(p);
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
                 ru("    Лимит · ", "    Limit · ") + std::to_string(cfg.limit),
             t.muted, Body, 440, 2);
        list(
            archives, 185, 5, [this](Entry e) { syncGame(false, e.name); },
            ru("Архивы появятся после изменения сохранений", "Backups appear after saves change"));
        break;
    case Page::Limit:
        text(48, 136, ru("Архивы сохранений", "Save history"), t.ink, Heading);
        box({48, 185, 1184, 290}, t.panel, 21);
        text(640, 231, ru("Количество ZIP на каждую игру", "ZIP backups per game"), t.ink, Label, 1100, 1);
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
                    change([this](Config& c) { c.limit = proposed; });
                    go(Page::Settings, 3);
                    message(ru("Лимит сохранён", "Limit saved"));
                };
                if (proposed < cfg.limit)
                    confirm(ru("Уменьшить лимит архивов?", "Lower the backup limit?"),
                            ru("Было ", "Current limit: ") + std::to_string(cfg.limit) +
                                ru("   ·   Станет ", "   ·   New limit: ") + std::to_string(proposed) +
                                ru(" на каждую игру", " per game"),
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
    box(r, b.fill, 16);
    bool tall = r.h >= 110;
    if (b.sub.empty() && !b.arrow) {
        int w = measure(b.label, Body) + (b.glyph == None ? 0 : b.label.empty() ? 36 : 45);
        x = std::max(r.x + 15, r.x + (r.w - w) / 2);
    }
    if (b.glyph != None) {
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
        icon(Next, r.x + r.w - 42, mid - 12, 24, t.muted);
    bool stacked = !b.sub.empty() && (tall || !b.arrow || r.h > 80);
    if (stacked) {
        text(x, mid - (tall ? 17 : 15), b.label, tall && !b.arrow ? b.tint : t.ink, Label, w);
        text(x, mid + (tall ? 21 : 17), b.sub, t.muted, tall && !b.arrow ? Body : Small, w);
    } else if (!b.sub.empty()) {
        int titleW = std::min(measure(b.label, Body), w * 55 / 100);
        text(x, mid, b.label, t.ink, Body, titleW);
        text(x + w, mid, b.sub, t.muted, Small, w - titleW - 20, 2);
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
    if (p == Page::Limit && view.selected == 1)
        action = ru("Ввести", "Enter");
    if (p == Page::Files && view.selected >= first)
        action = buttons[view.selected].glyph == Folder ? ru("Открыть", "Open") : ru("Скачать", "Download");
    if (p == Page::Confirm)
        action = view.selected ? ru("Да", "Yes") : ru("Отмена", "Cancel");
    if (!buttons.empty())
        hint(48, "A", action, Input::Accept);
    if (p == Page::Home) {
        icon(Up, 247, 658, 21, t.muted);
        icon(Down, 247, 678, 21, t.muted);
        icon(Left, 234, 668, 21, t.muted);
        icon(Right, 260, 668, 21, t.muted);
        text(295, 680, ru("Навигация", "Move"), t.ink, Small);
    } else
        hint(242, "B", backCaption, Input::Back);
    if (p != Page::Confirm)
        hint(496, "X", p == Page::Menu ? ru("Закрыть", "Close") : ru("Действия", "Actions"), Input::Context);
    if (p != Page::Confirm && !exit)
        hint(1086, "-", ru("Выход", "Exit"), Input::Exit);
    if (total > capacity && capacity > 0) {
        int pages = (total + capacity - 1) / capacity;
        hint(755, "L", "", Input::Prev);
        text(873, 680, std::to_string(view.offset / capacity + 1) + " / " + std::to_string(pages), t.ink,
             Small, 145, 1);
        hint(957, "R", "", Input::Next);
    } else if (p == Page::Limit) {
        icon(Left, 786, 668, 24, t.muted);
        icon(Right, 924, 668, 24, t.muted);
        text(867, 680, ru("Число", "Value"), t.muted, Small, 110, 1);
    }
    S hintLine = status;
    if (hintLine.empty() && p == Page::Settings)
        hintLine = ru("Чтобы забыть пароль, открой меню действий кнопкой X.",
                      "Open the X menu to forget the saved password.");
    if (hintLine.empty() && p == Page::Game)
        hintLine = ru("Перед синхронизацией закрой игру на обоих устройствах.",
                      "Close the game on both devices before syncing.");
    if (hintLine.empty() && p == Page::Browser)
        hintLine = ru("B поднимает на уровень выше. X открывает меню действий.",
                      "B goes up a level. X opens browser actions.");
    if (hintLine.empty() && p == Page::Home)
        hintLine = ru("Крестовина или стик для навигации   ·   X открывает меню действий",
                      "D-pad or stick to move   ·   X opens the actions menu");
    text(49, 615, hintLine, status.empty() ? t.muted : error ? t.alert : t.mint, Small, 1182);
}
void App::render() {
    t = themes[cfg.theme];
    buttons.clear();
    targets.clear();
    first = capacity = total = 0;
    columns = 1;
    frame();
    build();
    view.selected = std::clamp(view.selected, 0, std::max(0, int(buttons.size()) - 1));
    for (int i = 0; i < int(buttons.size()); i++)
        drawButton(buttons[i], i == view.selected);
    if (view.page == Page::New)
        icon(Check, newGame ? 568 : 1169, 304, 33, t.mint);
    footer();
    present();
    dirty = false;
}
} // namespace app
