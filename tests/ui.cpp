#include <algorithm>
#include <iomanip>
#include "mock/switch.h"
#include "../source/app.hpp"
#include <curl/curl.h>
#include <iostream>
#include <fstream>
#include <cassert>
#include <cstdlib>

namespace app {
static S answer;
bool keyboard(const S&, S& val, Field) {
    val = std::move(answer);
    return true;
}
static S read(const S& p) {
    std::ifstream in(p);
    return S(std::istreambuf_iterator<char>(in), {});
}
static void snapshot(SDL_Surface* surface, const S& name) {
    if (auto dir = std::getenv("FC_SHOTS"))
        assert(!SDL_SaveBMP(surface, join(dir, name + ".bmp").c_str()));
}
struct UITest {
    static void tapLogin(App& ui, SDL_Surface* surface) {
        ui.touch(600, 222);
        ui.render();
        assert(ui.view.page == Page::Choice);
        snapshot(surface, "services");
        auto old = ui.draft;
        ui.touch(640, 350);
        ui.render();
        assert(ui.view.page == Page::Login && ui.draft.sameIdentity(old) &&
               ui.draft.password == old.password);
    }
    static void run(SDL_Surface* surface, S root, S url, S cert) {
        S file = join(root, "settings.txt");
        mkdirs(root);
        S pass = "not-a-real-password";
        std::ofstream(file) << "FC1\n"
                            << std::quoted(url) << " \"test\" 1 " << std::quoted(pass)
                            << "\n\"Game\" 1 \"sdmc:/switch/Test/save\"\n";
        Config old;
        assert(readSettings(file, old) == ReadResult::Legacy);
        assert(old.account.password == pass && old.cats[0].path == "sdmc:/switch/Test/save");
        std::ofstream(file) << "FC2\n"
                            << std::quoted(url) << " \"test\" 1 " << std::quoted(sealPassword(old.account))
                            << "\n0 1 1 10\n\"Game\" 1 \"sdmc:/switch/Test/save\" \"\"\n";
        assert(readSettings(file, old) == ReadResult::Ready && old.account.password == pass);
        writeSettings(file, old);
        assert(read(file).find(pass) == S::npos);
        S token = sealPassword(old.account);
        assert(sealPassword(old.account) != token);
        Account other = old.account;
        other.url += "somewhere-else";
        try {
            openPassword(other, token);
            assert(false);
        } catch (const Error&) {
        }
        token[0] = token[0] == '0' ? '1' : '0';
        try {
            openPassword(old.account, token);
            assert(false);
        } catch (const Error&) {
        }
        device = 2;
        Config cfg;
        assert(readSettings(file, cfg) == ReadResult::Locked && cfg.account.password.empty());
        device = 0;
        try {
            writeSettings(file, old);
            assert(false);
        } catch (const Error&) {
        }
        device = 1;
        assert(readSettings(file, cfg) == ReadResult::Ready && cfg.account.password == pass);
        Dav d(url, "test", "test", cert);
        d.mk("ForkCloud/Game/_game");
        {
            App ui(root);
            ui.ca = cert;
            ui.start();
            ui.render();
            auto press = [&](Input key) {
                ui.input(key);
                ui.render();
            };
            auto tap = [&](int x, int y) {
                ui.touch(x, y);
                ui.render();
            };
            assert(ui.view.page == Page::Home && ui.dav);
            assert(ui.cfg.cats.size() >= 2);
            ui.catName = "Game";
            assert(ui.cat().path == "sdmc:/switch/Test/save");
            ui.cfg.cats = {{"Ocarina of Time", true, "sdmc:/switch/soh/Save", "2026-12-18_15-34-12"},
                           {"Majora's Mask", true, "sdmc:/switch/2ship/Save"},
                           {"Downloads", false, "sdmc:/Downloads"},
                           {"Screenshots", false, "sdmc:/Pictures"},
                           {"Test", true, ""},
                           {"Homebrew", false, "sdmc:/switch"}};
            ui.render();
            snapshot(surface, "home");
            press(Input::Accept);
            assert(ui.view.page == Page::Game);
            snapshot(surface, "game");
            press(Input::Down);
            press(Input::Right);
            assert(ui.view.selected == 2);
            press(Input::Accept);
            assert(ui.view.page == Page::Confirm && !ui.view.selected);
            snapshot(surface, "confirm");
            press(Input::Back);
            press(Input::Back);
            assert(ui.view.page == Page::Home);
            for (int i = 0; i < 15; i++)
                ui.cfg.cats.push_back({"Other " + std::to_string(i), false, ""});
            ui.render();
            press(Input::Down);
            assert(ui.view.offset == 0 && ui.view.selected == 7);
            press(Input::Down);
            assert(ui.view.offset == 5 && ui.view.selected == 7);
            press(Input::Down);
            assert(ui.view.offset == 10 && ui.view.selected == 7);
            press(Input::Down);
            assert(ui.view.offset == 15 && ui.view.selected == 7);
            press(Input::Down);
            assert(ui.view.offset == 15 && ui.view.selected == 7);
            press(Input::Context);
            assert(ui.view.page == Page::Menu);
            press(Input::Back);
            assert(ui.view.offset == 15 && ui.view.selected == 7);
            press(Input::Prev);
            assert(ui.view.offset == 5);
            press(Input::Prev);
            assert(!ui.view.offset);
            ui.view.selected = 2;
            ui.slide = 0;
            ui.render();
            press(Input::Context);
            ui.menuStart -= 300;
            ui.render();
            snapshot(surface, "properties");
            assert(ui.buttons[0].r.x > 750);
            press(Input::Back);
            assert(ui.view.page == Page::Home && ui.view.selected == 2);
            ui.touch(345, 235, true);
            ui.render();
            assert(ui.view.page == Page::Menu && ui.catName == "Majora's Mask");
            press(Input::Back);
            assert(ui.view.selected == 3);
            ui.view.selected = 2;
            ui.cfg.cats.resize(6);
            ui.cfg.cats[0].cover = "icon.jpg";
            ui.render();
            snapshot(surface, "cover");
            assert(picture("icon.jpg", {0, 0, 208, 110}));
            assert(!picture("Makefile", {0, 0, 208, 110}));
            ui.imageMode = 1;
            ui.beforeBrowser = ui.view;
            ui.chooseLocal("icon.jpg");
            ui.render();
            assert(ui.cfg.wallpaper == "icon.jpg");
            ui.cfg.wallpaper.clear();
            tap(1100, 130);
            assert(ui.view.page == Page::Settings);
            snapshot(surface, "settings");
            tap(600, 265);
            assert(ui.view.page == Page::Choice);
            snapshot(surface, "dropdown");
            press(Input::Down);
            press(Input::Accept);
            assert(ui.cfg.theme == 1);
            tap(600, 507);
            press(Input::Up);
            press(Input::Accept);
            assert(!ui.cfg.grid);
            tap(600, 206);
            press(Input::Up);
            press(Input::Accept);
            assert(!ui.cfg.russian);
            tap(130, 420);
            tap(620, 201);
            assert(ui.view.page == Page::Limit);
            snapshot(surface, "limit");
            press(Input::Left);
            assert(ui.proposed == 9);
            press(Input::Down);
            press(Input::Accept);
            assert(ui.view.page == Page::Confirm);
            press(Input::Accept);
            assert(ui.cfg.limit == 10);
            tap(580, 540);
            press(Input::Right);
            press(Input::Accept);
            assert(ui.cfg.limit == 9 && ui.view.page == Page::Settings);
            tap(140, 193);
            tap(500, 267);
            press(Input::Down);
            press(Input::Accept);
            assert(ui.cfg.theme == 2);
            press(Input::Back);
            snapshot(surface, "list");
            press(Input::Context);
            assert(ui.view.page == Page::Menu);
            press(Input::Back);
            assert(ui.view.page == Page::Home);
            tap(800, 120);
            assert(ui.view.page == Page::New);
            tap(810, 321);
            assert(!ui.newGame);
            snapshot(surface, "new");
            press(Input::Back);
            ui.catName = "Downloads";
            ui.cloud = {{"Music", true}, {"wallpaper.png", false, 987777}, {"sample.nro", false, 4235432}};
            ui.go(Page::Files);
            ui.render();
            snapshot(surface, "files");
        }
        {
            App ui(root);
            ui.ca = cert;
            ui.start();
            ui.render();
            assert(ui.view.page == Page::Home && ui.cfg.limit == 9 && !ui.cfg.grid && !ui.cfg.russian &&
                   ui.cfg.theme == 2);
            ui.showLogin();
            ui.render();
            snapshot(surface, "login");
            tapLogin(ui, surface);

            ui.touch(300, 468);
            ui.render();
            assert(ui.view.page == Page::Choice);
            ui.input(ui.draft.remember ? Input::Up : Input::Down);
            ui.render();
            ui.input(Input::Accept);
            ui.render();
            assert(readSettings(file, cfg) == ReadResult::Ready && !cfg.account.remember &&
                   cfg.account.password.empty());
            ui.touch(300, 468);
            ui.render();
            assert(ui.view.page == Page::Choice);
            ui.input(ui.draft.remember ? Input::Up : Input::Down);
            ui.render();
            ui.input(Input::Accept);
            ui.render();
            assert(readSettings(file, cfg) == ReadResult::Ready && cfg.account.remember &&
                   cfg.account.password == pass);
            ui.input(Input::Context);
            ui.render();
            ui.input(Input::Accept);
            ui.render();
            assert(ui.view.page == Page::Confirm);
            ui.input(Input::Right);
            ui.render();
            ui.input(Input::Accept);
            ui.render();
            assert(ui.view.page == Page::Login && !ui.dav && ui.draft.password.empty());
            assert(readSettings(file, cfg) == ReadResult::Ready && cfg.account.password.empty() &&
                   !cfg.account.remember);
            ui.touch(300, 468);
            ui.render();
            assert(ui.view.page == Page::Choice);
            ui.input(ui.draft.remember ? Input::Up : Input::Down);
            ui.render();
            ui.input(Input::Accept);
            ui.render();
            answer = pass;
            ui.touch(300, 390);
            ui.render();
            assert(ui.view.page == Page::Home && ui.cfg.account.remember);
        }
        {
            App ui(root);
            ui.start();
            ui.render(); // self-signed server without a trusted CA
            assert(ui.view.page == Page::Login && ui.error && !ui.dav);
            assert(readSettings(file, cfg) == ReadResult::Ready && cfg.account.password == pass);
            ui.ca = cert;
            ui.input(Input::Accept);
            ui.render();
            assert(ui.view.page == Page::Home);
        }
        {
            // Create a normal catalog. List, upload and download through the same
            // actions as the production SD browser, then reload the saved path.
            S dest = join(root, "downloads"), src = join(root, "test.txt");
            mkdirs(dest);
            std::ofstream(src) << "fork-cloud-test";
            App ui(root);
            ui.ca = cert;
            ui.start();
            ui.render();
            ui.touch(800, 120);
            ui.render();
            answer = "UI files";
            ui.touch(300, 200);
            ui.render();
            ui.touch(810, 321);
            ui.render();
            ui.touch(500, 530);
            ui.render();
            ui.input(Input::Accept);
            ui.render();
            assert(ui.view.page == Page::Files);
            ui.beforeBrowser = ui.view;
            ui.pickingPath = true;
            ui.chooseLocal(dest);
            ui.render();
            ui.pickingPath = false;
            ui.chooseLocal(src);
            ui.render();
            assert(ui.cloud.size() == 1 && ui.cloud[0].size == 15);
            ui.touch(350, 375);
            ui.render();
            assert(read(join(dest, "test.txt")) == "fork-cloud-test");
            std::ofstream(join(dest, "test.txt")) << "local";
            ui.touch(350, 375);
            ui.render();
            assert(ui.view.page == Page::Confirm);
            ui.input(Input::Accept);
            ui.render();
            assert(read(join(dest, "test.txt")) == "local");
            ui.touch(350, 375);
            ui.render();
            ui.touch(820, 445);
            ui.render();
            assert(read(join(dest, "test.txt")) == "fork-cloud-test");
            bool retained = false;
            for (auto& e : localList(dest))
                if (e.name.find(".fc_previous_") != S::npos)
                    retained = read(join(dest, e.name)) == "local";
            assert(retained);
            assert(readSettings(file, cfg) == ReadResult::Ready);
            assert(cfg.cats.back().path == dest);
            auto key = [&](Input k) {
                ui.input(k);
                ui.render();
                if (ui.error)
                    std::cerr << ui.status << std::endl;
                assert(!ui.error);
            };
            auto act = [&](const S& label) {
                key(Input::Context);
                auto i = std::find_if(ui.buttons.begin(), ui.buttons.end(),
                                      [&](const Button& b) { return b.label.rfind(label, 0) == 0; });
                assert(i != ui.buttons.end());
                ui.view.selected = int(i - ui.buttons.begin());
                key(Input::Accept);
            };
            ui.view.selected = 3;
            answer = "renamed.txt";
            act("Rename");
            assert(d.present("ForkCloud/UI files/renamed.txt"));
            d.mk("ForkCloud/UI files/sub");
            d.put("ForkCloud/UI files/other.txt", src);
            ui.refreshFiles("");
            ui.render();
            ui.view.selected = 4;
            key(Input::Mark);
            key(Input::Down);
            key(Input::Mark);
            assert(ui.marks.size() == 2);
            act("Copy");
            ui.view.selected = 3;
            key(Input::Accept);
            act("Paste");
            assert(ui.cloud.size() == 2);
            key(Input::Back);
            assert(ui.view.selected == 3);
            key(Input::Accept);
            ui.view.selected = 3;
            key(Input::Mark);
            act("Move to trash");
            assert(ui.view.page == Page::Confirm);
            key(Input::Right);
            key(Input::Accept);
            assert(ui.cloud.size() == 1 && !d.list("ChroNova-Trash").empty());
            key(Input::Back);
            key(Input::Back);
            assert(ui.view.page == Page::Home);
            auto index = ui.view.offset + ui.view.selected - 2;
            assert(ui.cfg.cats[index].name == "UI files");
            act("Reorder");
            key(Input::Up);
            key(Input::Accept);
            ui.refresh(ui.cfg, d);
            assert(ui.cfg.cats[index - 1].name == "UI files");
            ui.newName = "UI game";
            ui.newGame = true;
            ui.newProfiles = true;
            ui.createCatalog();
            ui.render();
            key(Input::Accept);
            assert(ui.cat().game && ui.cat().profiles);
            answer = "Player 2";
            key(Input::Right);
            key(Input::Accept);
            key(Input::Down);
            key(Input::Accept);
            assert(ui.cat().active == "Player 2" && ui.cat().path.empty());
            ui.pickingPath = true;
            ui.beforeBrowser = ui.view;
            ui.chooseLocal(dest);
            ui.render();
            ui.performSync(true, "");
            assert(!ui.cat().baseline().empty() && ui.cat().path.empty());
            assert(d.present("ForkCloud/UI game/_game/profiles/Player 2/current/test.txt"));
            assert(!d.present("ForkCloud/UI game/current"));
            ui.render();
            snapshot(surface, "profile");
            assert(readSettings(file, cfg) == ReadResult::Ready);
            assert(cfg.cats.back().localPath() == dest && cfg.cats.back().active == "Player 2");
            assert(!cfg.events.empty());
            ui.profiles();
            ui.render();
            key(Input::Up);
            key(Input::Accept);
            assert(ui.cat().active.empty() && ui.cat().localPath().empty());
            key(Input::Back);
            answer = "Updated game";
            act("Rename");
            assert(ui.catName == "Updated game" && d.present("ForkCloud/Updated game/_game"));
            act("Move to trash");
            key(Input::Back);
            assert(d.present("ForkCloud/Updated game"));
            std::cout << "PASS: multi-select, COPY, trash, folder order, rename, profiles, profile sync and "
                         "reload\n";
        }
        std::cout << "PASS: settings migration, token binding, failure paths, automatic login, themes, "
                     "layout, language, retention confirmation, touch, controller, sign out\n";
    }
};
} // namespace app
int main(int argc, char** argv) {
    assert(argc == 5);
    assert(curl_global_init(CURL_GLOBAL_DEFAULT) == 0);
    assert(SDL_Init(0) == 0 && TTF_Init() == 0);
    auto surface = SDL_CreateRGBSurfaceWithFormat(0, 1280, 720, 32, SDL_PIXELFORMAT_ARGB8888);
    auto renderer = SDL_CreateSoftwareRenderer(surface);
    auto font = app::read(argv[4]);
    ui::init(renderer, font.data(), font.size());
    app::UITest::run(surface, argv[1], argv[2], argv[3]);
    ui::finish();
    SDL_DestroyRenderer(renderer);
    SDL_FreeSurface(surface);
    TTF_Quit();
    SDL_Quit();
    curl_global_cleanup();
}
