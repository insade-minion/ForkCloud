#include "core.hpp"
#include <curl/curl.h>
#include <libxml/parser.h>
#include <libxml/tree.h>
#include <minizip/zip.h>
#include <minizip/unzip.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <cerrno>
#include <memory>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cstdint>
#include <cstdlib>
namespace fc {
std::function<void(int64_t, int64_t)> transfer;
std::function<bool()> cancelRequested;
std::function<void(const S&)> progress = [](const S&) {};
S join(const S& a, const S& b) {
    return a.empty() ? b : a.back() == '/' ? a + b : a + "/" + b;
}
bool safeName(const S& n) {
    return !n.empty() && n != "." && n != ".." && n.size() < 240 && n.back() != '.' && n.back() != ' ' &&
           n.find_first_of("/\\:\"<>|?*") == S::npos &&
           std::none_of(n.begin(), n.end(), [](unsigned char c) { return c < 32 || c == 127; });
}
bool exists(const S& p) {
    struct stat s{};
    return stat(p.c_str(), &s) == 0;
}
bool isDir(const S& p) {
    struct stat s{};
    return stat(p.c_str(), &s) == 0 && S_ISDIR(s.st_mode);
}
void mkdirs(const S& p) {
    if (p.empty() || isDir(p))
        return;
    auto i = p.find_last_of('/');
    if (i != S::npos && i > 0 && p.substr(0, i) != "sdmc:")
        mkdirs(p.substr(0, i));
    if (mkdir(p.c_str(), 0777) && !isDir(p))
        throw Error("Cannot create: " + p);
}
std::vector<Entry> localList(const S& p) {
    DIR* raw = opendir(p.c_str());
    if (!raw)
        throw Error("Cannot open: " + p);
    std::unique_ptr<DIR, int (*)(DIR*)> dir(raw, closedir);
    std::vector<Entry> out;
    for (;;) {
        errno = 0;
        auto* e = readdir(raw);
        if (!e) {
#ifdef __SWITCH__
            if (errno == ENOENT)
                break; // libnx uses ENOENT at the end of a directory.
#endif
            if (errno)
                throw Error("SD directory read failed");
            break;
        }
        S n = e->d_name;
        if (n == "." || n == "..")
            continue;
        if (!safeName(n))
            throw Error("Unsupported name: " + n);
        struct stat st{};
        if (stat(join(p, n).c_str(), &st))
            throw Error("Cannot stat: " + n);
        if (!S_ISREG(st.st_mode) && !S_ISDIR(st.st_mode))
            throw Error("Unsupported file: " + n);
        out.push_back({n, S_ISDIR(st.st_mode), static_cast<int64_t>(st.st_size)});
    }
    std::sort(out.begin(), out.end(),
              [](auto& a, auto& b) { return a.dir != b.dir ? a.dir > b.dir : a.name < b.name; });
    return out;
}
void removeTree(const S& p) {
    if (!exists(p))
        return;
    if (isDir(p)) {
        for (auto& e : localList(p))
            removeTree(join(p, e.name));
        if (rmdir(p.c_str()))
            throw Error("Cannot remove: " + p);
    } else if (std::remove(p.c_str()))
        throw Error("Cannot remove: " + p);
}
S stamp() {
    time_t t = time(nullptr);
    struct tm tm{};
    gmtime_r(&t, &tm);
    char b[40];
    strftime(b, sizeof b, "%Y-%m-%d_%H-%M-%S", &tm);
    return b;
}
S uniqueId() {
    static unsigned seq = 0;
    char b[20];
    std::snprintf(b, sizeof b, "%08u", ++seq);
    return stamp() + "_" + b;
}
void validateGamePath(const S& p) {
    if (p.empty() || p.back() == '/' || p.find("//") != S::npos)
        throw Error("Choose a dedicated save folder");
    auto pos = p.find_last_of('/');
    if (pos == S::npos || !safeName(p.substr(pos + 1)))
        throw Error("Choose a dedicated save folder");
#ifdef __SWITCH__
    if (p.rfind("sdmc:/", 0) != 0 || p.find('/', 6) == S::npos)
        throw Error("Choose a dedicated subfolder on SD");
    S low = p;
    for (char& c : low)
        if (c >= 'A' && c <= 'Z')
            c += 32;
    for (S bad : {"sdmc:/nintendo", "sdmc:/atmosphere", "sdmc:/bootloader", "sdmc:/emuMMC",
                  "sdmc:/switch/chronova", "sdmc:/switch/forkcloud", "sdmc:/switch"}) {
        for (char& c : bad)
            if (c >= 'A' && c <= 'Z')
                c += 32;
        if (low == bad || (bad != "sdmc:/switch" && low.rfind(bad + "/", 0) == 0))
            throw Error("Protected folder");
    }
    size_t a = 6;
    while (a < p.size()) {
        auto b = p.find('/', a);
        if (!safeName(p.substr(a, b == S::npos ? b : b - a)))
            throw Error("Invalid path");
        if (b == S::npos)
            break;
        a = b + 1;
    }
#endif
}
static void zipWalk(zipFile z, const S& root, const S& rel) {
    for (auto& e : localList(join(root, rel))) {
        S n = rel.empty() ? e.name : join(rel, e.name);
        S name = e.dir ? n + "/" : n;
        zip_fileinfo info{};
        if (zipOpenNewFileInZip64(z, name.c_str(), &info, nullptr, 0, nullptr, 0, nullptr,
                                  e.dir ? 0 : Z_DEFLATED, e.dir ? 0 : Z_DEFAULT_COMPRESSION, 1) != ZIP_OK)
            throw Error("ZIP entry failed");
        if (!e.dir) {
            std::unique_ptr<FILE, int (*)(FILE*)> f(fopen(join(root, n).c_str(), "rb"), fclose);
            if (!f)
                throw Error("Cannot read " + n);
            char b[65536];
            size_t k;
            while ((k = fread(b, 1, sizeof b, f.get())))
                if (zipWriteInFileInZip(z, b, k) != ZIP_OK)
                    throw Error("ZIP write failed");
            if (ferror(f.get()))
                throw Error("SD read failed");
        }
        if (zipCloseFileInZip(z) != ZIP_OK)
            throw Error("ZIP close entry failed");
        if (e.dir)
            zipWalk(z, root, n);
    }
}
void zipFolder(const S& src, const S& out) {
    zipFile z = zipOpen64(out.c_str(), APPEND_STATUS_CREATE);
    if (!z)
        throw Error("Cannot create ZIP");
    try {
        zipWalk(z, src, "");
    } catch (...) {
        zipClose(z, nullptr);
        std::remove(out.c_str());
        throw;
    }
    if (zipClose(z, nullptr) != ZIP_OK)
        throw Error("ZIP close failed");
}
static bool safeRel(const S& n) {
    if (n.empty() || n.front() == '/')
        return false;
    size_t a = 0;
    while (a < n.size()) {
        auto b = n.find('/', a);
        if (!safeName(n.substr(a, b == S::npos ? b : b - a)))
            return false;
        if (b == S::npos)
            break;
        a = b + 1;
    }
    return true;
}
void unzipFolder(const S& in, const S& dst) {
    unzFile z = unzOpen64(in.c_str());
    if (!z)
        throw Error("Invalid ZIP");
    try {
        mkdirs(dst);
        int r = unzGoToFirstFile(z);
        uint64_t total = 0;
        unsigned count = 0;
        while (r == UNZ_OK) {
            unz_file_info64 i{};
            char name[4096]{};
            if (unzGetCurrentFileInfo64(z, &i, name, sizeof name, nullptr, 0, nullptr, 0) != UNZ_OK ||
                i.size_filename >= sizeof name || std::strlen(name) != i.size_filename)
                throw Error("Invalid ZIP name");
            S n = name;
            if (!safeRel(n) || ++count > 10000 || i.uncompressed_size > 1073741824ULL ||
                total > 1073741824ULL - i.uncompressed_size)
                throw Error("Unsafe ZIP or exceeds 1 GiB");
            total += i.uncompressed_size;
            S p = join(dst, n);
            if (n.back() == '/')
                mkdirs(p);
            else {
                if (exists(p))
                    throw Error("Duplicate ZIP entry");
                mkdirs(p.substr(0, p.find_last_of('/')));
                requireSpace(dst, i.uncompressed_size);
                if (unzOpenCurrentFile(z) != UNZ_OK)
                    throw Error("Cannot open ZIP entry");
                FILE* f = fopen(p.c_str(), "wb");
                if (!f) {
                    unzCloseCurrentFile(z);
                    throw Error("Cannot write SD");
                }
                char b[65536];
                int k;
                bool ok = true;
                while ((k = unzReadCurrentFile(z, b, sizeof b)) > 0) {
                    if (fwrite(b, 1, k, f) != (size_t)k) {
                        ok = false;
                        break;
                    }
                }
                if (fclose(f))
                    ok = false;
                int close = unzCloseCurrentFile(z);
                if (!ok || k < 0 || close != UNZ_OK)
                    throw Error("ZIP CRC or SD write error");
            }
            r = unzGoToNextFile(z);
        }
        if (r != UNZ_END_OF_LIST_OF_FILE)
            throw Error("ZIP listing error");
    } catch (...) {
        unzClose(z);
        throw;
    }
    unzClose(z);
}
static size_t stringWrite(char* ptr, size_t a, size_t b, void* v) {
    auto& s = *static_cast<S*>(v);
    size_t n = a * b;
    if (n > 16 * 1024 * 1024 || s.size() > 16 * 1024 * 1024 - n)
        return 0;
    try {
        s.append(ptr, n);
        return n;
    } catch (...) {
        return 0;
    }
}
static size_t fileWrite(char* p, size_t a, size_t b, void* v) {
    return fwrite(p, 1, a * b, static_cast<FILE*>(v));
}
static size_t fileRead(char* p, size_t a, size_t b, void* v) {
    auto f = static_cast<FILE*>(v);
    size_t n = fread(p, 1, a * b, f);
    return ferror(f) ? CURL_READFUNC_ABORT : n;
}
static int tick(void* cancellable, curl_off_t dt, curl_off_t dn, curl_off_t ut, curl_off_t un) {
    if (cancellable && cancelRequested && cancelRequested())
        return 1;
    if (transfer && (un || dn)) {
        try {
            transfer(un ? un : dn, un ? ut : dt);
        } catch (...) {
            return 1;
        }
    }
    return 0;
}
Dav::Dav(S b, S u, S p, S cert)
    : base(std::move(b)), user(std::move(u)), pass(std::move(p)), ca(std::move(cert)) {
    while (!base.empty() && base.back() == '/')
        base.pop_back();
    if (base.rfind("https://", 0) != 0 || base.find_first_of("?#\r\n") != S::npos)
        throw Error("HTTPS WebDAV URL required");
}
S Dav::url(const S& path) const {
    S out = base;
    size_t a = 0;
    while (a < path.size()) {
        auto b = path.find('/', a);
        S part = path.substr(a, b == S::npos ? b : b - a);
        if (!safeName(part))
            throw Error("Invalid remote path: " + part);
        char* enc = curl_easy_escape(nullptr, part.c_str(), part.size());
        if (!enc)
            throw Error("URL encode failed");
        out += "/";
        out += enc;
        curl_free(enc);
        if (b == S::npos)
            break;
        a = b + 1;
    }
    return out;
}
long Dav::request(const S& method, const S& path, S* response, const S& file, const S& dest, bool allow404,
                  int64_t resume, const S& etag) {
    progress(method + " " + path);
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> c(curl_easy_init(), curl_easy_cleanup);
    if (!c)
        throw Error("curl init failed");
    auto h = c.get();
    S u = url(path);
    S body;
    char err[CURL_ERROR_SIZE]{};
    curl_easy_setopt(h, CURLOPT_URL, u.c_str());
    curl_easy_setopt(h, CURLOPT_USERNAME, user.c_str());
    curl_easy_setopt(h, CURLOPT_PASSWORD, pass.c_str());
    curl_easy_setopt(h, CURLOPT_HTTPAUTH, (long)CURLAUTH_BASIC);
    curl_easy_setopt(h, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(h, CURLOPT_SSL_VERIFYHOST, 2L);
    if (!ca.empty())
        curl_easy_setopt(h, CURLOPT_CAINFO, ca.c_str());
    curl_easy_setopt(h, CURLOPT_CONNECTTIMEOUT, 20L);
    curl_easy_setopt(h, CURLOPT_LOW_SPEED_LIMIT, 64L);
    curl_easy_setopt(h, CURLOPT_LOW_SPEED_TIME, 45L);
    curl_easy_setopt(h, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(h, CURLOPT_ERRORBUFFER, err);
    curl_easy_setopt(h, CURLOPT_CUSTOMREQUEST, method.c_str());
    curl_easy_setopt(h, CURLOPT_WRITEFUNCTION, stringWrite);
    curl_easy_setopt(h, CURLOPT_WRITEDATA, response ? response : &body);
    curl_easy_setopt(h, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(h, CURLOPT_XFERINFOFUNCTION, tick);
    if (method == "GET" || method == "PUT")
        curl_easy_setopt(h, CURLOPT_XFERINFODATA, h);
    curl_slist* raw = nullptr;
    auto header = [&](const S& s) {
        auto p = curl_slist_append(raw, s.c_str());
        if (!p) {
            curl_slist_free_all(raw);
            raw = nullptr;
            throw Error("HTTP header allocation failed");
        }
        raw = p;
    };
    const char* xml = "<?xml version=\"1.0\"?><d:propfind "
                      "xmlns:d=\"DAV:\"><d:prop><d:resourcetype/><d:getcontentlength/><d:getetag/"
                      "><d:quota-used-bytes/><d:quota-available-bytes/></d:prop></d:propfind>";
    if (method == "PROPFIND") {
        header(response ? "Depth: 1" : "Depth: 0");
        header("Content-Type: application/xml");
        curl_easy_setopt(h, CURLOPT_POSTFIELDS, xml);
        curl_easy_setopt(h, CURLOPT_POSTFIELDSIZE, (long)strlen(xml));
    }
    if (method == "GET" && !etag.empty()) {
        if (etag.size() > 512 || etag.front() != '"' || etag.back() != '"' ||
            etag.find_first_of("\r\n") != S::npos)
            throw Error("Invalid ETag");
        header("If-Match: " + etag);
        if (resume)
            curl_easy_setopt(h, CURLOPT_RESUME_FROM_LARGE, (curl_off_t)resume);
    }
    if (method == "MOVE" || method == "COPY") {
        header("Destination: " + url(dest));
        header("Overwrite: F");
    }
    if (method == "PUT")
        header("Expect:");
    std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers(raw, curl_slist_free_all);
    if (raw)
        curl_easy_setopt(h, CURLOPT_HTTPHEADER, raw);
    std::unique_ptr<FILE, int (*)(FILE*)> f(nullptr, fclose);
    if (method == "PUT") {
        f.reset(fopen(file.c_str(), "rb"));
        struct stat st{};
        if (!f || stat(file.c_str(), &st) || !S_ISREG(st.st_mode))
            throw Error("Cannot read " + file);
        curl_easy_setopt(h, CURLOPT_UPLOAD, 1L);
        curl_easy_setopt(h, CURLOPT_READFUNCTION, fileRead);
        curl_easy_setopt(h, CURLOPT_READDATA, f.get());
        curl_easy_setopt(h, CURLOPT_INFILESIZE_LARGE, (curl_off_t)st.st_size);
    }
    if (method == "GET") {
        f.reset(fopen(file.c_str(), resume ? "ab" : "wb"));
        if (!f)
            throw Error("Cannot write " + file);
        curl_easy_setopt(h, CURLOPT_WRITEFUNCTION, fileWrite);
        curl_easy_setopt(h, CURLOPT_WRITEDATA, f.get());
    }
    auto rc = curl_easy_perform(h);
    long status = 0;
    curl_easy_getinfo(h, CURLINFO_RESPONSE_CODE, &status);
    bool io = true;
    if (f) {
        auto ptr = f.release();
        io = fclose(ptr) == 0;
    } // A multi-status MOVE/DELETE can hide a partial failure. Never treat it as committed.
    bool success = method == "PROPFIND" ? status == 207
                   : method == "GET"    ? status == (resume ? 206 : 200)
                                        : status == 200 || status == 201 || status == 204;
    if (rc != CURLE_OK || !io || (!success && !(allow404 && status == 404))) {
        if (method == "GET" &&
            (etag.empty() || !io || !success ||
             (rc != CURLE_PARTIAL_FILE && rc != CURLE_OPERATION_TIMEDOUT && rc != CURLE_RECV_ERROR)))
            std::remove(file.c_str());
        if (rc == CURLE_ABORTED_BY_CALLBACK)
            throw Error("Transfer cancelled");
        throw Error(rc != CURLE_OK ? S("Network: ") + (err[0] ? err : curl_easy_strerror(rc))
                    : !io          ? "SD write error"
                                   : "HTTP " + std::to_string(status) + " " + method);
    }
    return status;
}
static bool tag(xmlNode* n, const char* s) {
    return n && n->type == XML_ELEMENT_NODE && xmlStrEqual(n->name, BAD_CAST s) && n->ns &&
           xmlStrEqual(n->ns->href, BAD_CAST "DAV:");
}
static xmlNode* child(xmlNode* n, const char* s) {
    for (auto x = n ? n->children : nullptr; x; x = x->next)
        if (tag(x, s))
            return x;
    return nullptr;
}
static S content(xmlNode* n) {
    if (!n)
        return {};
    auto p = xmlNodeGetContent(n);
    S s = p ? (char*)p : "";
    xmlFree(p);
    return s;
}
static S decode(S s) {
    int len = 0;
    char* p = curl_easy_unescape(nullptr, s.c_str(), s.size(), &len);
    if (!p)
        throw Error("Bad WebDAV URL");
    S out(p, len);
    curl_free(p);
    return out;
}
static S pathOnly(S s) {
    auto pos = s.find("://");
    if (pos != S::npos) {
        pos = s.find('/', pos + 3);
        s = pos == S::npos ? "/" : s.substr(pos);
    }
    while (s.size() > 1 && s.back() == '/')
        s.pop_back();
    return s;
}
std::vector<Entry> Dav::list(const S& path) {
    S body;
    request("PROPFIND", path, &body);
    if (body.find("<!DOCTYPE") != S::npos || body.find("<!ENTITY") != S::npos)
        throw Error("Unsafe WebDAV XML");
    std::unique_ptr<xmlDoc, decltype(&xmlFreeDoc)> doc(
        xmlReadMemory(body.data(), body.size(), nullptr, nullptr,
                      XML_PARSE_NONET | XML_PARSE_NOERROR | XML_PARSE_NOWARNING),
        xmlFreeDoc);
    if (!doc || doc->intSubset || doc->extSubset || !tag(xmlDocGetRootElement(doc.get()), "multistatus"))
        throw Error("Invalid WebDAV XML");
    S parent = decode(pathOnly(url(path)));
    std::vector<Entry> out;
    bool self = false;
    for (auto x = xmlDocGetRootElement(doc.get())->children; x; x = x->next) {
        if (!tag(x, "response"))
            continue;
        S h = decode(pathOnly(content(child(x, "href"))));
        if (h == parent) {
            if (path == "ForkCloud") {
                used = available = -1;
                for (auto p = x->children; p; p = p->next)
                    if (tag(p, "propstat") && content(child(p, "status")).find(" 200 ") != S::npos) {
                        auto quota = [&](const char* name, int64_t& dst) {
                            S v = content(child(child(p, "prop"), name));
                            if (!v.empty() && v.find_first_not_of("0123456789") == S::npos) {
                                errno = 0;
                                auto value = std::strtoll(v.c_str(), nullptr, 10);
                                if (!errno)
                                    dst = value;
                            }
                        };
                        quota("quota-used-bytes", used);
                        quota("quota-available-bytes", available);
                    }
            }
            self = true;
            continue;
        }
        S prefix = parent == "/" ? "/" : parent + "/";
        if (h.rfind(prefix, 0) != 0)
            throw Error("Unexpected WebDAV path");
        S n = h.substr(prefix.size());
        if (!safeName(n))
            throw Error("Unsupported remote name: " + n);
        int64_t size = -1;
        S etag;
        bool found = false, dir = false;
        for (auto p = x->children; p; p = p->next)
            if (tag(p, "propstat") && content(child(p, "status")).find(" 200 ") != S::npos) {
                S id = content(child(child(p, "prop"), "getetag"));
                if (id.size() >= 2 && id.size() <= 512 && id.front() == '"' && id.back() == '"' &&
                    id.find_first_of("\r\n") == S::npos)
                    etag = id;
                auto rt = child(child(p, "prop"), "resourcetype");
                S value = content(child(child(p, "prop"), "getcontentlength"));
                if (!value.empty() && value.find_first_not_of("0123456789") == S::npos) {
                    errno = 0;
                    long long bytes = std::strtoll(value.c_str(), nullptr, 10);
                    if (!errno)
                        size = bytes;
                }
                if (rt) {
                    found = true;
                    dir = child(rt, "collection") != nullptr;
                }
            }
        if (!found)
            throw Error("Missing WebDAV properties");
        if (std::any_of(out.begin(), out.end(), [&](auto& e) { return e.name == n; }))
            throw Error("Duplicate WebDAV name");
        out.push_back({n, dir, size, etag});
    }
    if (!self)
        throw Error("WebDAV response missing folder");
    std::sort(out.begin(), out.end(),
              [](auto& a, auto& b) { return a.dir != b.dir ? a.dir > b.dir : a.name < b.name; });
    return out;
}
bool Dav::present(const S& p) {
    return request("PROPFIND", p, nullptr, {}, {}, true) != 404;
}
void Dav::mk(const S& p) {
    if (!present(p))
        request("MKCOL", p);
}
void Dav::createDirectory(const S& p) {
    request("MKCOL", p);
}
void Dav::del(const S& p) {
    request("DELETE", p, nullptr, {}, {}, true);
}
void Dav::move(const S& p, const S& dst) {
    request("MOVE", p, nullptr, {}, dst);
}
void Dav::copy(const S& p, const S& dst) {
    request("COPY", p, nullptr, {}, dst);
}
void Dav::getFile(const S& p, const S& path, const Entry& entry) {
    // Resume only an interrupted GET with a strong ETag and a known length.
    bool retry = !entry.etag.empty() && entry.size > 0;
    for (int attempt = 0;; ++attempt) {
        struct stat st{};
        auto offset = attempt && stat(path.c_str(), &st) == 0 ? st.st_size : 0;
        if (offset >= entry.size)
            offset = 0;
        try {
            request("GET", p, nullptr, path, {}, false, offset, retry ? entry.etag : S{});
            if (entry.size >= 0 && (stat(path.c_str(), &st) || st.st_size != entry.size))
                throw Error("Download size mismatch");
            return;
        } catch (const Error& ex) {
            if (!attempt && retry && S(ex.what()).rfind("Network:", 0) == 0 && exists(path))
                continue;
            std::remove(path.c_str());
            throw;
        }
    }
}
void Dav::put(const S& p, const S& f) {
    request("PUT", p, nullptr, f);
}
void Dav::get(const S& p, const S& f) {
    request("GET", p, nullptr, f);
}
void Dav::downloadTree(const S& p, const S& local) {
    mkdirs(local);
    for (auto& e : list(p)) {
        auto r = join(p, e.name), l = join(local, e.name);
        if (exists(l))
            throw Error("Duplicate local name: " + e.name);
        if (e.dir)
            downloadTree(r, l);
        else {
            requireSpace(local, e.size);
            getFile(r, l, e);
            struct stat st{};
            if (e.size >= 0 && (stat(l.c_str(), &st) || st.st_size != e.size))
                throw Error("Download size mismatch: " + e.name);
        }
    }
}
void Dav::uploadTree(const S& p, const S& local, const S& prior, const S& old) {
    mk(p);
    for (auto& e : localList(local)) {
        auto r = join(p, e.name), l = join(local, e.name);
        S was = old.empty() ? S{} : join(old, e.name), from = prior.empty() ? S{} : join(prior, e.name);
        if (e.dir)
            uploadTree(r, l, from, was);
        else {
            if (!was.empty() && exists(was) && !isDir(was) && fileHash(was) == fileHash(l)) {
                try {
                    copy(from, r);
                    continue;
                } catch (const Error& ex) {
                    S why = ex.what();
                    if (why.rfind("HTTP 405", 0) && why.rfind("HTTP 501", 0))
                        throw;
                }
            }
            put(r, l);
        }
    }
}
static bool archiveName(const S& n) {
    // Accept the original UTC timestamp with or without the application's sequence.
    if ((n.size() != 28 && n.size() != 37) || n.substr(n.size() - 4) != ".zip")
        return false;
    const char* pattern = "Save_0000-00-00_00-00-00_00000000";
    for (size_t i = 0; i < n.size() - 4; ++i) {
        if (pattern[i] == '0' ? (n[i] < '0' || n[i] > '9') : n[i] != pattern[i])
            return false;
    }
    return true;
}
std::vector<Entry> Sync::history(const S& cat) {
    S p = join(cat, "backups");
    d.mk(p);
    auto es = d.list(p);
    es.erase(std::remove_if(es.begin(), es.end(), [](auto& e) { return e.dir || !archiveName(e.name); }),
             es.end());
    std::sort(es.begin(), es.end(), [](auto& a, auto& b) { return a.name > b.name; });
    return es;
}
void Sync::trim(const S& cat) {
    auto es = history(cat);
    for (size_t i = static_cast<size_t>(limit); i < es.size(); i++)
        d.del(join(join(cat, "backups"), es[i].name));
}
void Sync::recover(const S& cat) {
    S cur = join(cat, "current"), old = join(cat, "_previous");
    if (d.present(old)) {
        if (!d.present(cur))
            d.move(old, cur);
        else
            throw Error("Cloud has current + _previous. Inspect both in Koofr before deleting _previous.");
    }
}
void Sync::check(const S& local, const S& cloud) {
    if (!approvedLocal.empty()) {
        if (local != approvedLocal || cloud != approvedCloud)
            throw Error("Saves changed again. Try again.");
    } else if (!baseline.empty() && local != cloud && local != baseline && cloud != baseline)
        throw Conflict(local, cloud);
}
static bool containsFile(const S& path) {
    for (const auto& e : localList(path))
        if (!e.dir || containsFile(join(path, e.name)))
            return true;
    return false;
}

bool Sync::publish(const S& cat, const S& path) {
    validateGamePath(path);
    if (!isDir(path) || !containsFile(path))
        throw Error("Local folder is empty or missing");
    d.mk(cat);
    d.mk(join(cat, "backups"));
    recover(cat);
    const S cur = join(cat, "current"), prev = join(cat, "_previous");
    const bool had = d.present(cur);
    S tmp;
    do {
        tmp = join(work, "job_" + uniqueId());
    } while (exists(tmp));
    mkdirs(tmp);
    S next, part;
    bool ownsStage = false;
    try {
        const S old = join(tmp, "old"), zip = join(tmp, "backup.zip");
        result = treeHash(path);
        if (had)
            d.downloadTree(cur, old);
        S previous = treeHash(old);
        check(result, previous);
        if (had) {
            if (previous == result) {
                removeTree(tmp);
                return false; // No replacement, duplicate ZIP, or history pruning.
            }
        }
        do {
            next = join(cat, "_incoming_" + uniqueId());
        } while (d.present(next));
        d.createDirectory(next);
        ownsStage = true;
        d.uploadTree(next, path, smart && had ? cur : S{}, smart && had ? old : S{});
        const S verified = join(tmp, "verified");
        d.downloadTree(next, verified);
        if (treeHash(verified) != result || treeHash(path) != result)
            throw Error("SHA-256 mismatch before publish");
        removeTree(verified);
        if (had) {
            if (containsFile(old)) {
                zipFolder(old, zip);
                S backup;
                do {
                    backup = join(join(cat, "backups"), "Save_" + uniqueId() + ".zip");
                } while (d.present(backup) || d.present(backup + ".part"));
                part = backup + ".part";
                d.put(part, zip);
                S checkZip = join(tmp, "verify.zip");
                d.get(backup + ".part", checkZip);
                if (fileHash(zip) != fileHash(checkZip))
                    throw Error("Backup SHA-256 mismatch");
                // Promote the archive only after the conflict recheck below.
            }
            // Catch edits made by a second device while preparing the replacement.
            d.downloadTree(cur, verified);
            if (treeHash(verified) != previous)
                throw Error("Cloud changed during upload");
            if (!part.empty()) {
                d.move(part, part.substr(0, part.size() - 5));
                part.clear();
            }
            d.move(cur, prev);
        }
        try {
            // A lost response from MOVE is ambiguous. Never clean up an uncertain commit.
            ownsStage = false;
            d.move(next, cur);
        } catch (...) {
            if (had) {
                try {
                    if (!d.present(cur) && d.present(prev))
                        d.move(prev, cur);
                } catch (...) {
                } // Leave _previous intact for recover().
            }
            throw;
        }
        if (had)
            d.del(prev);
        trim(cat);
        removeTree(tmp);
        return true;
    } catch (...) {
        if (ownsStage) {
            try {
                d.del(next);
            } catch (...) {
            }
        }
        if (!part.empty()) {
            try {
                d.del(part);
            } catch (...) {
            }
        }
        try {
            removeTree(tmp);
        } catch (...) {
        }
        throw;
    }
}
void Sync::replaceLocal(const S& stage, const S& path) {
    S old = path + ".forkcloud_previous_" + uniqueId();
    while (exists(old))
        old = path + ".forkcloud_previous_" + uniqueId();
    bool had = exists(path);
    if (had && !isDir(path))
        throw Error("Destination is not a folder");
    if (had && rename(path.c_str(), old.c_str()))
        throw Error("Cannot move local saves; close the game");
    if (rename(stage.c_str(), path.c_str())) {
        if (had && rename(old.c_str(), path.c_str()))
            throw Error("Restore failed; original is at " + old);
        throw Error("Cannot install downloaded folder");
    } // retain original deliberately
}
void Sync::load(const S& cat, const S& path, const S& archive) {
    validateGamePath(path);
    recover(cat);
    S initial = treeHash(path);
    S stage = path + ".forkcloud_incoming_" + uniqueId();
    while (exists(stage))
        stage = path + ".forkcloud_incoming_" + uniqueId();
    S zip = join(work, "restore_" + uniqueId() + ".zip");
    while (exists(zip))
        zip = join(work, "restore_" + uniqueId() + ".zip");
    try {
        if (archive.empty())
            d.downloadTree(join(cat, "current"), stage);
        else {
            if (!archiveName(archive))
                throw Error("Invalid backup name");
            d.get(join(join(cat, "backups"), archive), zip);
            unzipFolder(zip, stage);
        }
        if (!containsFile(stage))
            throw Error("Cloud save is empty");
        result = treeHash(stage);
        if (treeHash(path) != initial)
            throw Error("Local saves changed. Close the game.");
        if (archive.empty())
            check(initial, result);
        if (initial == result)
            removeTree(stage);
        else
            replaceLocal(stage, path);
        std::remove(zip.c_str());
    } catch (...) {
        std::remove(zip.c_str());
        try {
            removeTree(stage);
        } catch (...) {
        }
        throw;
    }
}
} // namespace fc
