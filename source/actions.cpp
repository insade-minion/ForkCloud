#include "app.hpp"
#include <algorithm>
namespace app {
void App::editCat(const std::function<void(Catalog&)>& fn) {
    change([&](Config& next) {
        for (auto& c : next.cats)
            if (c.name == catName) {
                fn(c);
                return;
            }
        throw Error("Catalog not found");
    });
}
void App::imagePicker(int type) {
    beforeBrowser = view;
    imageMode = type;
    pickingPath = false;
    sdPositions.clear();
    navigateSD("sdmc:/");
}
void App::showSettings() {
    beforeSettings = view;
    go(Page::Settings, tab);
}
void App::showLimit(bool custom) {
    perGame = custom;
    proposed = custom ? keep() : cfg.limit;
    beforeLimit = view;
    go(Page::Limit, 1);
}
void App::picker(S title, std::vector<S> items, int current, std::function<void(int)> action,
                 bool providers) {
    beforeChoice = view;
    services = providers;
    choiceTitle = std::move(title);
    choices = std::move(items);
    choose = std::move(action);
    go(Page::Choice, current);
    view.offset = std::max(0, current - 5);
    view.selected -= view.offset;
}
void App::profiles() {
    auto path = join(remoteCat(), "_game/profiles");
    if (!cat().profiles) {
        picker(ru("Несколько профилей?", "Use multiple profiles?"), {ru("Нет", "No"), ru("Да", "Yes")}, 0,
               [this](int i) {
                   if (i) {
                       editCat([](Catalog& c) { c.profiles = true; });
                       profiles();
                   }
               });
        return;
    }
    std::vector<S> names{ru("Основной", "Default")};
    int selected = 0;
    if (dav->present(path)) {
        for (auto& e : dav->list(path))
            if (e.dir) {
                if (e.name == cat().active)
                    selected = int(names.size());
                names.push_back(e.name);
            }
    }
    int create = int(names.size());
    names.push_back(ru("Создать профиль", "New profile"));
    names.push_back(ru("Отключить профили", "Disable profiles"));
    picker(ru("Профиль сохранений", "Save profile"), names, selected, [this, names, create, path](int i) {
        S name;
        if (i == create) {
            if (!keyboard(ru("Имя профиля", "Profile name"), name))
                return;
            if (!safeName(name) || name == "Default" || name == "Основной")
                throw Error("Invalid profile name");
            dav->mk(path);
            S p = join(path, name);
            if (dav->present(p))
                throw Error("Profile already exists");
            dav->createDirectory(p);
        } else if (i > create) {
            confirm(ru("Вернуться к основному профилю?", "Return to default profile?"),
                    ru("Другие профили и архивы сохранятся.", "Other profiles and backups will be kept."),
                    [this] {
                        editCat([](Catalog& c) {
                            c.active.clear();
                            c.profiles = false;
                        });
                    });
            return;
        } else if (i)
            name = names[i];
        editCat([&](Catalog& c) {
            if (!name.empty() && std::none_of(c.slots.begin(), c.slots.end(),
                                              [&](const Profile& p) { return p.name == name; }))
                c.slots.push_back({name, {}, {}, {}});
            c.active = name;
        });
        message(ru("Профиль · ", "Profile · ") + (name.empty() ? names[0] : name));
    });
}
void App::reorder(int delta) {
    int from = view.offset + view.selected - 2;
    if (from < 0 || from >= int(cfg.cats.size()))
        return;
    int to = std::clamp(from + delta, 0, int(cfg.cats.size()) - 1);
    if (from == to)
        return;
    change([&](Config& c) {
        auto item = c.cats[from];
        c.cats.erase(c.cats.begin() + from);
        c.cats.insert(c.cats.begin() + to, item);
    });
    if (to < view.offset)
        shift(-1);
    if (to >= view.offset + capacity)
        shift(1);
    view.selected = 2 + to - view.offset;
}
static void trash(Dav& dav, const S& source) {
    // Reversible removal. No recursive DELETE on user-selected paths.
    const S bin = "ChroNova-Trash";
    dav.mk(bin);
    auto dest = join(bin, uniqueId());
    while (dav.present(dest))
        dest = join(bin, uniqueId());
    dav.createDirectory(dest);
    dav.move(source, join(dest, source.substr(source.rfind('/') + 1)));
}
void App::folderActions(const std::function<void(S, Icon, Action)>& option) {
    option(ru("Переименовать", "Rename"), Pencil, [this] {
        S name = catName;
        if (!keyboard(ru("Название каталога", "Catalog name"), name) || name == catName)
            return;
        if (!safeName(name) || name.front() == '_')
            throw Error("Invalid catalog name");
        S next = join(remote, name);
        if (dav->present(next))
            throw Error("Catalog already exists");
        dav->move(remoteCat(), next);
        cat().name = name;
        catName = name;
        clipboard.clear();
        save();
    });
    option(ru("Обложка", "Cover image"), Picture, [this] {
        picker(ru("Обложка", "Cover image"),
               {ru("Выбрать с SD", "Choose from SD"), ru("Стандартная", "Default")}, 0, [this](int i) {
                   if (!i)
                       imagePicker(2);
                   else
                       editCat([](Catalog& c) { c.cover.clear(); });
               });
    });
    option(ru("Локальная папка", "Local folder"), Folder, [this] { openBrowser(true); });
    if (cat().game) {
        option(ru("Профили", "Profiles"), Person, [this] { profiles(); });
        option(ru("Лимит архивов", "Backup limit"), Archive, [this] {
            picker(ru("Лимит на профиль", "Limit per profile"),
                   {ru("Общий · ", "Default · ") + std::to_string(cfg.limit),
                    ru("Свой · ", "Custom · ") + std::to_string(keep())},
                   cat().limit ? 1 : 0, [this](int i) {
                       if (i)
                           showLimit(true);
                       else
                           confirm(
                               ru("Применить общий лимит?", "Use default limit?"),
                               std::to_string(cfg.limit) + " ZIP",
                               [this] { editCat([](Catalog& c) { c.limit = 0; }); },
                               ru("После следующей выгрузки изменений лишние архивы будут удалены.",
                                  "Excess archives will be removed after the next changed upload."));
                   });
        });
    }
    if (beforeMenu.page == Page::Home)
        option(ru("Переместить", "Reorder"), Grid, [this] { reordering = true; });
    option(ru("Заметка", "Note"), File, [this] {
        S n = cat().notes;
        if (keyboard(ru("Заметка", "Note"), n))
            editCat([&](Catalog& c) { c.notes = n; });
    });
    option(ru("Удалить в корзину", "Move to trash"), Trash, [this] {
        confirm(
            ru("Убрать каталог из облачных папок?", "Remove catalog from cloud folders?"), catName,
            [this] {
                trash(*dav, remoteCat());
                auto i = std::find_if(cfg.cats.begin(), cfg.cats.end(),
                                      [this](auto& c) { return c.name == catName; });
                int index = int(i - cfg.cats.begin());
                if (i != cfg.cats.end())
                    cfg.cats.erase(i);
                clipboard.clear();
                marks.clear();
                focusHome(index);
                save();
                message(ru("Перемещено в ChroNova-Trash", "Moved to ChroNova-Trash"));
            },
            ru("Весь каталог останется в ChroNova-Trash. Файлы на SD не затрагиваются.",
               "The catalog will stay in ChroNova-Trash. SD files are untouched."));
    });
}
void App::sortFiles() {
    std::sort(cloud.begin(), cloud.end(), [this](auto& a, auto& b) {
        if (a.dir != b.dir)
            return a.dir > b.dir;
        if (cfg.sort == 2 && !a.dir && a.size != b.size)
            return a.size > b.size;
        return cfg.sort == 1 ? a.name > b.name : a.name < b.name;
    });
}
void App::regularTarget(const S& name) {
    S lower = name;
    for (char& c : lower)
        if (c >= 'A' && c <= 'Z')
            c += 32;
    if (!safeName(name) || (cloudSub.empty() && lower == "_game"))
        throw Error("Invalid or reserved name");
    if (cat().game || dav->present(join(remoteCat(), "_game")))
        throw Error("Not a regular folder");
}
void App::mark() {
    if (view.page != Page::Files || view.selected < first)
        return;
    int index = view.offset + view.selected - first;
    if (index >= int(cloud.size()))
        return;
    auto& name = cloud[index].name;
    if (!marks.erase(name))
        marks.insert(name);
}
void App::fileActions(const std::function<void(S, Icon, Action)>& option) {
    std::vector<S> names;
    for (auto& e : cloud)
        if (marks.count(e.name))
            names.push_back(e.name);
    if (names.empty() && menuItem >= 0 && menuItem < int(cloud.size()))
        names.push_back(cloud[menuItem].name);
    if (menuItem >= 0)
        option(ru("Выбрать / снять отметку", "Toggle selection"), Check, [this] {
            auto name = cloud.at(menuItem).name;
            if (!marks.erase(name))
                marks.insert(name);
        });
    if (names.size() == 1)
        option(ru("Переименовать", "Rename"), Pencil, [this, n = names.front()] {
            S next = n;
            if (!keyboard(ru("Новое имя", "New name"), next) || next == n)
                return;
            regularTarget(next);
            dav->move(join(remoteFiles(), n), join(remoteFiles(), next));
            marks.clear();
            refreshFiles(cloudSub);
        });
    if (!names.empty()) {
        for (bool cut : {false, true})
            option(cut ? ru("Вырезать", "Cut") : ru("Копировать", "Copy"), cut ? Folder : File,
                   [this, names, cut] {
                       clipboard.clear();
                       cutting = cut;
                       for (auto& n : names)
                           clipboard.push_back(join(remoteFiles(), n));
                       marks.clear();
                       message(ru("Открой папку назначения и выбери «Вставить»",
                                  "Choose Paste in the destination folder"));
                   });
        option(ru("В корзину", "Move to trash"), Trash, [this, names] {
            confirm(ru("Переместить в ChroNova-Trash?", "Move to ChroNova-Trash?"),
                    names.size() == 1 ? names.front()
                                      : ru("Объектов · ", "Items · ") + std::to_string(names.size()),
                    [this, names] {
                        regularTarget(names.front());
                        for (const auto& n : names)
                            trash(*dav, join(remoteFiles(), n));
                        marks.clear();
                        clipboard.clear();
                        refreshFiles(cloudSub);
                    });
        });
    }
    if (!clipboard.empty())
        option(ru("Вставить · ", "Paste · ") + std::to_string(clipboard.size()), Download, [this] {
            std::vector<S> targets;
            for (auto& from : clipboard) {
                auto n = from.substr(from.rfind('/') + 1);
                regularTarget(n);
                auto rootEnd = from.find('/', remote.size() + 1);
                if (rootEnd == S::npos || dav->present(join(from.substr(0, rootEnd), "_game")))
                    throw Error("Source changed");
                S dst = join(remoteFiles(), n);
                if (dst == from || dst.rfind(from + "/", 0) == 0 || dav->present(dst))
                    throw Error("Destination exists or is inside source");
                targets.push_back(dst);
            }
            for (size_t i = 0; i < targets.size(); ++i) {
                if (cutting)
                    dav->move(clipboard[i], targets[i]);
                else
                    dav->copy(clipboard[i], targets[i]);
            }
            clipboard.clear();
            refreshFiles(cloudSub);
        });
    option(ru("Сортировка", "Sort"), List, [this] {
        picker(ru("Сортировка", "Sort by"),
               {ru("Имя А–Я", "Name A–Z"), ru("Имя Я–А", "Name Z–A"), ru("Сначала крупные", "Largest first")},
               cfg.sort, [this](int i) {
                   change([=](Config& c) { c.sort = i; });
                   sortFiles();
               });
    });
    if (!marks.empty())
        option(ru("Снять все отметки", "Clear selection"), Close, [this] { marks.clear(); });
}
} // namespace app
