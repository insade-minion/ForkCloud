#include "ui.hpp"
#include <png.h>
#include <cstdio>
#include <jpeglib.h>
#include <csetjmp>
#include <list>
#include <algorithm>
#include <sys/stat.h>

namespace ui {
namespace {
constexpr unsigned MaxPixels = 12 * 1024 * 1024;
bool valid(unsigned w, unsigned h) {
    return w && h && w <= 8192 && h <= 8192 && w <= MaxPixels / h;
}
struct Decoder {
    jpeg_error_mgr errors;
    jmp_buf trap;
    jpeg_decompress_struct jpeg{};
    SDL_Surface* surface = nullptr;
    ~Decoder() {
        jpeg_destroy_decompress(&jpeg);
        if (surface)
            SDL_FreeSurface(surface);
    }
    static void failed(j_common_ptr c) { longjmp(reinterpret_cast<Decoder*>(c->err)->trap, 1); }
    SDL_Surface* read(FILE* file) {
        jpeg.err = jpeg_std_error(&errors);
        errors.error_exit = failed;
        if (setjmp(trap))
            return nullptr;
        jpeg_create_decompress(&jpeg);
        jpeg_stdio_src(&jpeg, file);
        if (jpeg_read_header(&jpeg, TRUE) != JPEG_HEADER_OK || !valid(jpeg.image_width, jpeg.image_height))
            return nullptr;
        jpeg.out_color_space = JCS_RGB;
        jpeg_start_decompress(&jpeg);
        surface = SDL_CreateRGBSurfaceWithFormat(0, jpeg.output_width, jpeg.output_height, 24,
                                                 SDL_PIXELFORMAT_RGB24);
        if (!surface)
            return nullptr;
        while (jpeg.output_scanline < jpeg.output_height) {
            JSAMPROW line = static_cast<JSAMPROW>(surface->pixels) + jpeg.output_scanline * surface->pitch;
            if (jpeg_read_scanlines(&jpeg, &line, 1) != 1)
                return nullptr;
        }
        if (!jpeg_finish_decompress(&jpeg))
            return nullptr;
        auto out = surface;
        surface = nullptr;
        return out;
    }
};
SDL_Surface* readImage(const S& path) {
    struct stat s{};
    if (stat(path.c_str(), &s) || !S_ISREG(s.st_mode) || s.st_size > 16 * 1024 * 1024)
        return nullptr;
    auto f = fopen(path.c_str(), "rb");
    if (!f)
        return nullptr;
    SDL_Surface* out = nullptr;
    if (fgetc(f) == 0xff) {
        rewind(f);
        Decoder decoder;
        out = decoder.read(f);
    } else {
        rewind(f);
        png_image p{};
        p.version = PNG_IMAGE_VERSION;
        if (png_image_begin_read_from_stdio(&p, f) && valid(p.width, p.height)) {
            p.format = PNG_FORMAT_RGBA;
            out = SDL_CreateRGBSurfaceWithFormat(0, p.width, p.height, 32, SDL_PIXELFORMAT_RGBA32);
            if (out && !png_image_finish_read(&p, nullptr, out->pixels, out->pitch, nullptr)) {
                SDL_FreeSurface(out);
                out = nullptr;
            }
        }
        png_image_free(&p);
    }
    fclose(f);
    return out;
}
struct Cached {
    S path;
    int w, h;
    SDL_Texture* texture;
};
std::list<Cached> cache;
} // namespace
void clearImages() {
    for (auto& c : cache)
        if (c.texture)
            SDL_DestroyTexture(c.texture);
    cache.clear();
}
bool picture(const S& path, SDL_Rect r) {
    if (path.empty())
        return false;
    auto it = std::find_if(cache.begin(), cache.end(),
                           [&](auto& c) { return c.path == path && c.w == r.w && c.h == r.h; });
    if (it != cache.end())
        cache.splice(cache.begin(), cache, it);
    else {
        SDL_Texture* texture = nullptr;
        if (auto src = readImage(path)) {
            SDL_Rect crop{0, 0, src->w, src->h};
            if (src->w * r.h > src->h * r.w)
                crop.w = std::max(1, src->h * r.w / r.h);
            else
                crop.h = std::max(1, src->w * r.h / r.w);
            crop.x = (src->w - crop.w) / 2;
            crop.y = (src->h - crop.h) / 2;
            auto scaled = SDL_CreateRGBSurfaceWithFormat(0, r.w, r.h, 32, SDL_PIXELFORMAT_RGBA32);
            if (scaled) {
                SDL_SetSurfaceBlendMode(src, SDL_BLENDMODE_NONE);
                if (!SDL_BlitScaled(src, &crop, scaled, nullptr)) {
                    texture = SDL_CreateTextureFromSurface(renderer, scaled);
                    if (texture)
                        SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
                }
                SDL_FreeSurface(scaled);
            }
            SDL_FreeSurface(src);
        }
        cache.push_front({path, r.w, r.h, texture});
        if (cache.size() > 24) {
            if (cache.back().texture)
                SDL_DestroyTexture(cache.back().texture);
            cache.pop_back();
        }
    }
    auto tex = cache.front().texture;
    return tex && !SDL_RenderCopy(renderer, tex, nullptr, &r);
}
} // namespace ui
