#pragma once
#include "core.hpp"
#include <SDL.h>
#include <SDL_ttf.h>

namespace ui {
using fc::S;
using Color = unsigned;
struct Theme {
    Color bg, panel, well, line, ink, muted, accent, mint, gold, upload, download, alert;
};
extern const Theme themes[];
extern Theme t;
enum Icon {
    None,
    Cloud,
    Upload,
    Download,
    Folder,
    NewFolder,
    Game,
    History,
    Gear,
    Reload,
    Back,
    Next,
    Left,
    Right,
    Up,
    Down,
    Check,
    Plus,
    Minus,
    More,
    File,
    Picture,
    Music,
    Code,
    Archive,
    Grid,
    List,
    Sun,
    Earth,
    Key,
    Person,
    Clock,
    Info,
    Close,
    Pencil,
    Trash,
    Nova,
    Drive,
    Mega,
    Dropbox,
    KoofrIcon,
    Exit
};
enum Font { Small, Body, Label, Heading };
void init(SDL_Renderer*, const void* data, int bytes);
extern SDL_Renderer* renderer;
void finish();
void clearImages();
bool picture(const S& path, SDL_Rect);

void box(SDL_Rect r, Color c, int radius = 0, int alpha = 255);
void icon(Icon kind, int x, int y, int size, Color c);
void text(int x, int y, const S& value, Color color, Font f = Body, int width = 1150, int align = 0);
int measure(const S&, Font f);
void present();
void clear();
} // namespace ui
