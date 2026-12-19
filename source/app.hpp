#pragma once
#include "ui.hpp"
#include "settings.hpp"
#include <memory>
#include <map>
#include <set>

namespace app {
using namespace fc;
using namespace ui;
using Action = std::function<void()>;
enum class Page {
    Login,
    Home,
    Settings,
    New,
    Game,
    History,
    Files,
    Browser,
    Limit,
    Confirm,
    Menu,
    Choice,
    Events
};
enum class Input { Accept, Back, Context, Prev, Next, Left, Right, Up, Down, Mark, Exit };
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
    bool dropdown = false, tile = false;
    S cover{}, badge{};
    Color badgeColor = 0;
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
    View beforeSettings, beforeNew, beforeLimit, beforeChoice, beforeEvents, beforeHistory;
    std::map<S, View> sdPositions, filePositions;
    std::set<S> marks;
    std::vector<S> clipboard;
    bool cutting = false, perGame = false, newProfiles = false;
    int tab = 0, imageMode = 0;
    bool services = false;
    S choiceTitle, release;
    void checkRelease();
    std::vector<S> choices;
    std::function<void(int)> choose;
    Uint32 menuStart = 0, scrollStart = 0;
    int slide = 0;
    std::vector<Button> departing;
    Page scrollPage = Page::Home;
    int menuItem = -1;
    void picker(S title, std::vector<S> items, int current, std::function<void(int)> action,
                bool providers = false);
    void showSettings();
    void showLimit(bool custom);
    void servicePicker();
    void imagePicker(int type);
    void profiles();
    void editCat(const std::function<void(Catalog&)>& fn);
    void fileActions(const std::function<void(S, Icon, Action)>& option);
    void folderActions(const std::function<void(S, Icon, Action)>& option);
    void mark();
    void reorder(int direction);
    bool reordering = false;
    void sortFiles();
    void logEvent(const S&);
    void performSync(bool upload, S archive, S localHash = {}, S remoteHash = {});
    int keep() { return cat().limit ? cat().limit : cfg.limit; }
    S profileRoot() {
        return cat().active.empty() ? remoteCat() : join(join(remoteCat(), "_game/profiles"), cat().active);
    }
    void focusHome(int index);
    void shift(int rows);
    void paint();
    void serviceButton(int index);
    void regularTarget(const S&);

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
    explicit App(S root = "sdmc:/switch/ChroNova");
    ~App();
    void start();
    void render();
    void input(Input k);
    void touch(int x, int y, bool hold = false);
    void swipe(int rows);
    bool vibration() const { return cfg.vibrate; }
#ifdef FC_TEST
    friend struct UITest;
#endif
};
} // namespace app
