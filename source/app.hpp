#pragma once
#include "ui.hpp"
#include "settings.hpp"
#include <memory>

namespace app {
using namespace fc;
using namespace ui;
using Action = std::function<void()>;
enum class Page { Login, Home, Settings, New, Game, History, Files, Browser, Limit, Confirm, Menu };
enum class Input { Accept, Back, Context, Prev, Next, Left, Right, Up, Down, Exit };
enum class Field { Text, Password, Number };
bool keyboard(const S& title, S& val, Field field = Field::Text);
struct View {
    Page page = Page::Login;
    int selected = 0, offset = 0;
};
struct Button {
    SDL_Rect r;
    S label, sub;
    Icon glyph;
    Action action;
    Color fill, tint;
    bool arrow;
};
class App {
    Config cfg;
    Account draft;
    std::unique_ptr<Dav> dav;
    S root, file, work, ca;
    const S remote = "ForkCloud";
    View view, parentView, beforeMenu, beforeConfirm, beforeBrowser, beforeLogin;
    std::vector<Button> buttons;
    std::vector<std::pair<SDL_Rect, Action>> targets;
    int capacity = 0, total = 0, first = 0, columns = 1, proposed = DefaultLimit;
    S status, prompt, detail, note, catName, cloudSub, browser, newName;
    bool error = false, newGame = true, pickingPath = false, signingIn = false;
    Action pending;
    std::vector<Entry> local, cloud, archives;
    S ru(const char* r, const char* e) const { return cfg.russian ? r : e; }
    void go(Page page, int focus = 0) { view = {page, focus, 0}; }
    void message(const S& s, bool failed = false) {
        status = s;
        error = failed;
    }
    void save();
    void change(const std::function<void(Config&)>& edit);
    void confirm(S question, S info, Action f, S more = {});
    void showLogin();
    void connectAccount();
    void forget();
    void refresh(Config& config, Dav& client);
    Catalog& cat();
    S remoteCat() const { return join(remote, catName); }
    S remoteFiles() const { return cloudSub.empty() ? remoteCat() : join(remoteCat(), cloudSub); }
    void openCat(const S& name);
    void refreshFiles(S sub);
    void openBrowser(bool path);
    void navigateSD(const S& path);
    void chooseLocal(S path);
    void downloadFile(Entry e);
    void syncGame(bool upload, S archive = {});
    void openHistory();
    void createCatalog();
    void back();
    void move(int horizontal, int vertical);
    void scroll(int by);
    void menu();
    void add(SDL_Rect r, S title, S sub, Icon i, Action action, Color fill = 0, Color tint = 0,
             bool arrow = false);
    void row(int y, S title, S sub, Icon i, Action f, Color tint = 0);
    void list(const std::vector<Entry>& items, int y, int count, std::function<void(Entry)> fn, S empty);
    void paginate(int size, int count, int cols = 1);
    void frame();
    void build();
    void home();
    void settings();
    void game();
    void login();
    void context();
    void footer();
    void drawButton(const Button& b, bool focused);
    void busy();
    S operation;
    Uint32 lastDraw = 0;
    int64_t done = 0, length = 0;
    void run(Action f);

  public:
    bool quit = false, dirty = true;
    explicit App(S root = "sdmc:/switch/ForkCloud");
    ~App();
    void start();
    void render();
    void input(Input k);
    void touch(int x, int y);
#ifdef FC_TEST
    friend struct UITest;
#endif
};
} // namespace app
