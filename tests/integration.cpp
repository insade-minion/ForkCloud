#include "../source/core.hpp"
#include <curl/curl.h>
#include <fstream>
#include <cassert>
#include <iostream>
using namespace fc;
static void write(const S& p, const S& v) {
    std::ofstream f(p, std::ios::binary);
    f << v;
    assert(f.good());
}
static S read(const S& p) {
    std::ifstream f(p, std::ios::binary);
    return S(std::istreambuf_iterator<char>(f), {});
}
static void retentionTests(Dav& d, const S& root, const S& work) {
    const S cat = "ForkCloud/Limit", dir = join(root, "limit"), file = join(dir, "saves/sub/file.cfg");
    mkdirs(join(dir, "saves/sub"));
    write(file, S("a\0b", 3));
    Sync sync(d, work, 3);
    assert(sync.publish(cat, dir));
    assert(!sync.publish(cat, dir));
    assert(sync.history(cat).empty());
    // Same size, changed bytes after a NUL in a nested file.
    write(file, S("a\0c", 3));
    assert(sync.publish(cat, dir));
    assert(sync.history(cat).size() == 1);
    assert(!sync.publish(cat, dir));
    assert(sync.history(cat).size() == 1);
    write(file, "v03");
    assert(sync.publish(cat, dir));
    mkdirs(join(dir, "empty"));
    assert(sync.publish(cat, dir));
    auto history = sync.history(cat);
    assert(history.size() == 3);
    Sync reduced(d, work, 1);
    assert(!reduced.publish(cat, dir));
    assert(reduced.history(cat).size() == 3);
    write(file, "FAIL_PUT");
    try {
        reduced.publish(cat, dir);
        assert(false);
    } catch (const Error&) {
    }
    assert(reduced.history(cat).size() == 3);
    write(file, "v04");
    S other = cat + "/backups/Save_000000000000000000000000000.zip";
    d.put(other, file);
    assert(reduced.publish(cat, dir));
    assert(reduced.history(cat).size() == 1 && d.present(other));
    assert(!reduced.publish(cat, dir));
    assert(reduced.history(cat).size() == 1);
    reduced.load(cat, dir, reduced.history(cat).front().name);
    assert(read(file) == "v03" && isDir(join(dir, "empty")));
    assert(d.list(cat + "/current/saves/sub").front().size == 3);
    assert(sync.history("ForkCloud/Game").size() == 10);
    for (int n : {0, -1, 100}) {
        try {
            Sync bad(d, work, n);
            assert(false);
        } catch (const Error&) {
        }
    }
    std::cout << "PASS: no duplicate saves, nested binary changes, safe limit reduction, independent "
                 "histories, unrelated ZIP preserved\n";
}
int main(int argc, char** argv) {
    assert(argc == 4);
    curl_global_init(CURL_GLOBAL_DEFAULT);
    S root = argv[1], save = join(root, "saves"), work = join(root, "work");
    mkdirs(save);
    mkdirs(work);
    mkdirs(join(save, "nested"));
    write(join(save, "file1.cfg"), "v0");
    write(join(save, "nested/файл #.dat"), "test");
    zipFolder(save, join(work, "x.zip"));
    unzipFolder(join(work, "x.zip"), join(root, "unzip"));
    assert(read(join(root, "unzip/nested/файл #.dat")) == "test");
    assert(!safeName("../bad"));
    Dav d(argv[2], "test", "test", argv[3]);
    d.mk("ForkCloud");
    d.mk("ForkCloud/Game");
    Sync sync(d, work);
    S cat = "ForkCloud/Game";
    sync.publish(cat, save);
    assert(sync.history(cat).empty());
    for (int i = 1; i <= 12; i++) {
        write(join(save, "file1.cfg"), "v" + std::to_string(i));
        sync.publish(cat, save);
    }
    auto h = sync.history(cat);
    assert(h.size() == 10);
    d.get(cat + "/current/file1.cfg", join(work, "latest"));
    assert(read(join(work, "latest")) == "v12");
    write(join(save, "file1.cfg"), "local-before");
    sync.load(cat, save);
    assert(read(join(save, "file1.cfg")) == "v12");
    bool retained = false;
    for (auto& e : localList(root))
        if (e.name.rfind("saves.forkcloud_previous_", 0) == 0 &&
            read(join(join(root, e.name), "file1.cfg")) == "local-before")
            retained = true;
    assert(retained);
    sync.load(cat, save, h.front().name);
    assert(read(join(save, "file1.cfg")) == "v11");
    sync.load(cat, save, h.back().name);
    assert(read(join(save, "file1.cfg")) == "v2");
    assert(read(join(save, "nested/файл #.dat")) == "test");
    write(join(save, "file1.cfg"), "FAIL_PUT");
    bool failed = false;
    try {
        sync.publish(cat, save);
    } catch (const Error&) {
        failed = true;
    }
    assert(failed);
    d.get(cat + "/current/file1.cfg", join(work, "latest"));
    assert(read(join(work, "latest")) == "v12");
    assert(sync.history(cat).size() == 10);
    write(join(work, "bad"), "x");
    d.put(cat + "/current/fail_download.cfg", join(work, "bad"));
    write(join(save, "file1.cfg"), "keep-local");
    failed = false;
    try {
        sync.load(cat, save);
    } catch (const Error&) {
        failed = true;
    }
    assert(failed && read(join(save, "file1.cfg")) == "keep-local");
    d.del(cat + "/current/fail_download.cfg");
    write(join(save, "file1.cfg"), "v2");
    d.mk("ForkCloud/Files");
    d.put("ForkCloud/Files/file1.cfg", join(save, "file1.cfg"));
    d.get("ForkCloud/Files/file1.cfg", join(work, "regular"));
    assert(read(join(work, "regular")) == "v2");
    retentionTests(d, root, work);
    curl_global_cleanup();
    std::cout << "PASS: ZIP round-trip, UTF-8 filenames, upload/download, 10 backup retention, newest/oldest "
                 "restore, local recovery, ordinary files, failed upload/download protection\n";
}
