#include <switch.h>
#include <curl/curl.h>
#include <cstdio>
#include <cstdlib>
#include "app.hpp"

namespace app {
bool keyboard(const S& title, S& val, Field field) {
    SwkbdConfig k{};
    if (R_FAILED(swkbdCreate(&k, 0)))
        throw Error("Keyboard unavailable. Start hbmenu in title mode.");
    if (field == Field::Password)
        swkbdConfigMakePresetPassword(&k);
    else
        swkbdConfigMakePresetDefault(&k);
    if (field == Field::Number)
        swkbdConfigSetType(&k, SwkbdType_NumPad);
    if (field == Field::Text)
        swkbdConfigSetType(&k, SwkbdType_Normal);
    swkbdConfigSetHeaderText(&k, title.c_str());
    if (field != Field::Password)
        swkbdConfigSetInitialText(&k, val.c_str());
    swkbdConfigSetStringLenMax(&k, field == Field::Number ? 2 : field == Field::Password ? 250 : 500);
    swkbdConfigSetReturnButtonFlag(&k, false);
    char b[2048]{};
    Result r = swkbdShow(&k, b, sizeof b);
    swkbdClose(&k);
    if (R_SUCCEEDED(r))
        val = b;
    volatile char* wipe = b;
    for (size_t i = 0; i < sizeof b; i++)
        wipe[i] = 0;
    return R_SUCCEEDED(r);
}
} // namespace app

int main(int, char**) {
    Result sock = socketInitializeDefault(), pl = plInitialize(PlServiceType_User);
    PadState pad;
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);
    if (R_FAILED(sock) || R_FAILED(pl)) {
        consoleInit(nullptr);
        printf("ChroNova init failed: socket=%x font=%x\nPress - to exit\n", sock, pl);
        while (appletMainLoop()) {
            padUpdate(&pad);
            if (padGetButtonsDown(&pad) & (HidNpadButton_Minus | HidNpadButton_Plus))
                break;
            consoleUpdate(nullptr);
        }
        consoleExit(nullptr);
        return 1;
    }
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK || SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS) ||
        TTF_Init())
        return 2;
    auto win = SDL_CreateWindow("ChroNova", 0, 0, 1280, 720, SDL_WINDOW_SHOWN);
    if (!win)
        return 3;
    auto ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!ren)
        ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    if (!ren)
        return 4;
    PlFontData font{};
    if (R_FAILED(plGetSharedFontByType(&font, PlSharedFontType_Standard)))
        return 5;
    try {
        ui::init(ren, font.address, int(font.size));
    } catch (...) {
        return 6;
    }
    hidInitializeTouchScreen();
    {
        app::App client;
        fc::cancelRequested = [&pad] {
            padUpdate(&pad);
            return (padGetButtonsDown(&pad) & HidNpadButton_B) != 0;
        };
        client.start();
        int startX = 0, startY = 0, lastY = 0;
        bool dragged = false;
        Uint32 repeatAt = 0, touchStart = 0;
        u64 held = 0;
        bool touched = false;
        using app::Input;
        while (appletMainLoop() && !client.quit) {
            if (client.dirty)
                client.render();
            SDL_Event e;
            while (SDL_PollEvent(&e))
                if (e.type == SDL_QUIT)
                    client.quit = true;
            padUpdate(&pad);
            u64 k = padGetButtonsDown(&pad);
            const u64 dirs =
                HidNpadButton_AnyLeft | HidNpadButton_AnyRight | HidNpadButton_AnyUp | HidNpadButton_AnyDown;
            u64 motion = padGetButtons(&pad) & dirs;
            Uint32 tick = SDL_GetTicks();
            if (held != motion || (k & ~dirs)) {
                held = motion;
                repeatAt = tick + 325;
            } else if (held && SDL_TICKS_PASSED(tick, repeatAt)) {
                k |= held;
                repeatAt = tick + 103;
            }
            HidTouchScreenState ts{};
            bool now = hidGetTouchScreenStates(&ts, 1) > 0 && ts.count > 0;
            if (k & (HidNpadButton_Minus | HidNpadButton_Plus))
                break;
            if (k & HidNpadButton_B)
                client.input(Input::Back);
            else if (k & HidNpadButton_A)
                client.input(Input::Accept);
            else if (k & HidNpadButton_X)
                client.input(Input::Context);
            else if (k & HidNpadButton_Y)
                client.input(Input::Mark);
            else if (k & HidNpadButton_AnyUp)
                client.input(Input::Up);
            else if (k & HidNpadButton_AnyDown)
                client.input(Input::Down);
            else if (k & HidNpadButton_AnyLeft)
                client.input(Input::Left);
            else if (k & HidNpadButton_AnyRight)
                client.input(Input::Right);
            else if (k & HidNpadButton_L)
                client.input(Input::Prev);
            else if (k & HidNpadButton_R)
                client.input(Input::Next);
            else if (now) {
                int x = ts.touches[0].x, y = ts.touches[0].y;
                if (!touched) {
                    touchStart = tick;
                    startX = x;
                    startY = lastY = y;
                    dragged = false;
                } else {
                    if (std::abs(x - startX) > 14 || std::abs(y - startY) > 14)
                        dragged = true;
                    if (std::abs(y - lastY) >= 54) {
                        client.swipe(y < lastY ? 1 : -1);
                        lastY = y;
                    }
                }
            } else if (touched && !dragged)
                client.touch(startX, startY, tick - touchStart >= 480);
            if (k && now)
                dragged = true;
            touched = now;
            if (client.vibration() && (k & HidNpadButton_A)) {
                HidVibrationDeviceHandle handles[2]{};
                auto id = padIsHandheld(&pad) ? HidNpadIdType_Handheld : HidNpadIdType_No1;
                auto style = padIsHandheld(&pad) ? HidNpadStyleTag_NpadHandheld : HidNpadStyleTag_NpadJoyDual;
                if ((padGetStyleSet(&pad) & style) &&
                    R_SUCCEEDED(hidInitializeVibrationDevices(handles, 2, id, style))) {
                    HidVibrationValue pulse{0.12f, 160.f, 0.12f, 320.f}, stop{0, 160.f, 0, 320.f};
                    for (auto h : handles)
                        hidSendVibrationValue(h, &pulse);
                    svcSleepThread(18000000);
                    for (auto h : handles)
                        hidSendVibrationValue(h, &stop);
                }
            }
            svcSleepThread(16000000);
        }
    }
    fc::cancelRequested = {};
    ui::finish();
    TTF_Quit();
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    curl_global_cleanup();
    plExit();
    socketExit();
    return 0;
}
