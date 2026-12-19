#include "app.hpp"
#include <algorithm>
#include <curl/curl.h>
namespace app {
static const std::vector<S> providers{"Koofr", "WebDAV", "Google Drive", "MEGA", "Dropbox"};
// This request never uses the WebDAV client, credentials or user paths.
void App::checkRelease() {
    progress("GitHub · ChroNova-NX");
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> h(curl_easy_init(), curl_easy_cleanup);
    if (!h)
        throw Error("curl init failed");
    constexpr const char* url = "https://github.com/insade-minion/ForkCloud/releases/latest";
    curl_easy_setopt(h.get(), CURLOPT_URL, url);
    curl_easy_setopt(h.get(), CURLOPT_NOBODY, 1L);
    curl_easy_setopt(h.get(), CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(h.get(), CURLOPT_USERAGENT, "ChroNova-NX/0.3.0");
    curl_easy_setopt(h.get(), CURLOPT_TIMEOUT, 12L);
    char* location = nullptr;
    auto rc = curl_easy_perform(h.get());
    curl_easy_getinfo(h.get(), CURLINFO_REDIRECT_URL, &location);
    if (rc != CURLE_OK)
        throw Error(ru("Не удалось проверить релизы", "Could not check releases"));
    const S prefix = "https://github.com/insade-minion/ForkCloud/releases/tag/";
    if (!location || S(location).rfind(prefix, 0) != 0) {
        message(ru("Не найден опубликованный стабильный релиз", "No stable release found"));
        return;
    }
    S tag = S(location).substr(prefix.size());
    if (tag.empty() || tag.size() > 64 ||
        tag.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.") != S::npos)
        throw Error("Invalid release tag");
    release = tag;
    message(ru("Последний релиз GitHub · ", "Latest on GitHub · ") + release);
}
void App::serviceButton(int i) {
    auto& b = buttons.back();
    const Icon logos[] = {KoofrIcon, Earth, Drive, Mega, Dropbox};
    Color colors[] = {t.mint, t.accent, t.gold, t.alert, t.accent};
    b.glyph = logos[i];
    b.tint = colors[i];
    b.badge = i == 0   ? ru("Рекомендуемый", "Recommended")
              : i == 1 ? ru("Бета", "Beta")
                       : ru("В разработке", "In development");
    b.badgeColor = i > 1 ? t.muted : i ? t.gold : t.mint;
}
void App::servicePicker() {
    picker(
        ru("Облачный сервис", "Cloud service"), providers, draft.url == Koofr ? 0 : 1,
        [this](int i) {
            if (i > 1) {
                message(ru("Подключение пока недоступно · ", "Not yet available · ") + providers[i]);
                return;
            }
            S url = Koofr;
            if (i == 1) {
                url = draft.url == Koofr ? "https://" : draft.url;
                if (!keyboard(ru("Сервер HTTPS WebDAV", "HTTPS WebDAV server"), url))
                    return;
                if (url.size() <= 8 || url.rfind("https://", 0) != 0)
                    throw Error("HTTPS WebDAV URL required");
            }
            if (url != draft.url) {
                draft.url = url;
                draft.password.clear();
                draft.email.clear();
                view.selected = 1;
            }
        },
        true);
}
void App::settings() {
    const S pages[] = {ru("Оформление", "Appearance"), ru("Облако", "Cloud"), ru("Синхронизация", "Sync"),
                       ru("Архивы", "Backups"), ru("Управление", "Controls")};
    const Icon symbols[] = {Sun, Cloud, Reload, Archive, Game};
    text(48, 130, ru("Настройки", "Settings"), t.ink, Heading);
    text(1230, 130, ru("Изменения сохраняются автоматически", "Changes are saved automatically"), t.muted,
         Small, 720, 2);
    for (int i = 0; i < 5; i++) {
        add(
            {48, 176 + i * 74, 306, 62}, pages[i], "", symbols[i],
            [this, i] {
                tab = i;
                view.selected = 5;
            },
            i == tab ? t.upload : t.panel, i == tab ? t.accent : t.muted, true);
    }
    int y = 176;
    auto item = [&](S label, S value, Icon icon, Action fn, bool dropdown = true) {
        add({380, y, 852, 52}, label, value, icon, fn, t.panel, t.accent, true);
        buttons.back().dropdown = dropdown;
        y += 61;
    };
    auto select = [&](S label, Icon icon, std::vector<S> values, int active,
                      std::function<void(int)> callback) {
        item(label, values[active], icon, [=] { picker(label, values, active, callback); });
    };
    auto toggle = [&](S label, Icon icon, bool Config::* key) {
        select(label, icon, {ru("Выкл.", "Off"), ru("Вкл.", "On")}, cfg.*key,
               [=](int value) { change([=](Config& c) { c.*key = value; }); });
    };
    auto percent = [&](S label, int Config::* key, int min) {
        std::vector<S> values;
        for (int i = min; i <= 100; i += 5)
            values.push_back(std::to_string(i) + "%");
        select(label, Sun, values, (cfg.*key - min) / 5,
               [=](int i) { change([=](Config& c) { c.*key = min + 5 * i; }); });
    };
    if (tab == 0) {
        select(ru("Язык", "Language"), Earth, {"English", "Русский"}, cfg.russian,
               [this](int i) { change([=](Config& c) { c.russian = i; }); });
        select(ru("Тема", "Theme"), Sun, {"ChroNova Dark", "Nova Purple", "Light", "AMOLED", "Ocean Blue"},
               cfg.theme, [this](int i) { change([=](Config& c) { c.theme = i; }); });
        select(ru("Фон", "Wallpaper"), Picture,
               {ru("Стандартный", "Default"), ru("Изображение с SD", "Image from SD")},
               !cfg.wallpaper.empty(), [this](int i) {
                   if (i)
                       imagePicker(1);
                   else
                       change([](Config& c) { c.wallpaper.clear(); });
               });
        percent(ru("Затемнение фона", "Wallpaper dimming"), &Config::shade, 0);
        percent(ru("Непрозрачность карточек", "Card opacity"), &Config::opacity, 20);
        select(ru("Вид каталогов", "Catalog view"), Grid, {ru("Список", "List"), ru("Плитки", "Tiles")},
               cfg.grid, [this](int i) { change([=](Config& c) { c.grid = i; }); });
        toggle(ru("Плавные анимации", "Animations"), Reload, &Config::animate);
    } else if (tab == 1) {
        item(cfg.account.url == Koofr ? "Koofr" : "WebDAV", "", Cloud, [this] {
            showLogin();
            view.selected = 0;
            servicePicker();
        });
        serviceButton(cfg.account.url == Koofr ? 0 : 1);
        item(ru("Аккаунт", "Account"), cfg.account.email, Person, [this] { showLogin(); }, false);
        item(ru("Автовход", "Auto sign-in"), cfg.account.remember ? ru("Вкл.", "On") : ru("Выкл.", "Off"),
             Key, [this] {
                 picker(ru("Автовход", "Auto sign-in"), {ru("Выкл.", "Off"), ru("Вкл.", "On")},
                        cfg.account.remember,
                        [this](int i) { change([=](Config& c) { c.account.remember = i; }); });
             });
        item(
            ru("Забыть пароль и выйти", "Forget password and sign out"), "", Exit,
            [this] {
                confirm(ru("Выйти из аккаунта?", "Sign out?"),
                        ru("Пути и каталоги сохранятся.", "Folders and paths will stay."),
                        [this] { forget(); });
            },
            false);
        text(400, y + 26, cfg.account.url, t.muted, Small, 800);
    } else if (tab == 2) {
        toggle(ru("Умная выгрузка", "Smart upload"), Reload, &Config::smart);
        toggle(ru("Записывать историю", "Record sync history"), Clock, &Config::log);
        item(
            ru("История синхронизаций", "Sync history"), std::to_string(cfg.events.size()), History,
            [this] {
                beforeEvents = view;
                go(Page::Events);
            },
            false);
        item(
            ru("Очистить историю", "Clear history"), "", Close,
            [this] {
                confirm(ru("Очистить историю операций?", "Clear activity log?"),
                        ru("Сохранения и ZIP останутся на месте.", "Saves and archives will stay."),
                        [this] { change([](Config& c) { c.events.clear(); }); });
            },
            false);
        text(400, y + 28,
             ru("При конфликте обеих версий ChroNova попросит выбрать копию.",
                "ChroNova asks which copy to keep if both versions changed."),
             t.muted, Small, 808);
        text(400, y + 65,
             ru("Выгрузка сохранений проверяется по SHA-256.", "Save uploads are checked with SHA-256."),
             t.mint, Small, 808);
    } else if (tab == 3) {
        item(
            ru("Общий лимит ZIP", "Default ZIP limit"), std::to_string(cfg.limit), Archive,
            [this] { showLimit(false); }, false);
        text(400, y + 32,
             ru("Для отдельной игры лимит задаётся в свойствах папки.",
                "Set a game-specific limit in folder properties."),
             t.muted, Body, 808);
        text(400, y + 80,
             ru("Перед заменой сохраняем прежнюю папку рядом на SD.",
                "Before replacing saves, the previous folder is kept alongside them."),
             t.mint, Small, 808);
    } else {
        toggle(ru("Вибрация Joy-Con", "Joy-Con vibration"), Game, &Config::vibrate);
        std::vector<S> lines = {ru("Выбрать", "Select"),
                                ru("Назад · отмена передачи", "Back · cancel transfer"),
                                ru("Свойства и действия", "Properties and actions"),
                                ru("Отметить файл", "Mark file"),
                                ru("Прокрутить страницу", "Page up or down"),
                                ru("Выйти", "Exit")};
        const char* keys[] = {"A", "B", "X", "Y", "L / R", "−"};
        for (int i = 0; i < 6; ++i) {
            text(421, y + 30 + i * 46, keys[i], t.accent, Body);
            text(529, y + 30 + i * 46, lines[i], t.ink, Body, 670);
        }
    }
    box({48, 556, 306, 58}, t.panel, 12, 100);
    text(63, 572, "ChroNova  0.3.0", t.muted, Small, 282);
    text(63, 597, ru("Рекомендуемая  0.2.0", "Recommended  0.2.0"), t.mint, Small, 210);
    text(339, 572, ru("Тест", "Beta"), t.gold, Small, 75, 2);
}
} // namespace app
