#include "../include/plugins.h"
#include "../include/common.h"
#include "../include/models.h"
#include <windows.h>
#include <mutex>
#include <vector>
#include <map>
#include <cstdlib>
#include <cstring>

namespace plugins {

// ---------------- 内部状态 ----------------
namespace {

struct Funcs {
    int  (*abi)() = nullptr;
    int  (*init)(OIPluginHost*) = nullptr;
    char* (*handle)(const char*, const char*, const char*, const char*, const char**) = nullptr;
    void (*freeMem)(char*) = nullptr;
    void (*shutdown)() = nullptr;
};

struct Entry {
    PluginInfo info;
    HMODULE module = nullptr;
    Funcs fn;
};

std::mutex g_tableMutex;
std::map<std::string, Entry> g_table;
bool g_inited = false;

std::mutex g_kvMutex;
std::map<std::string, std::map<std::string, std::string> > g_kv;
std::map<std::string, bool> g_kvLoaded;

// 插件之间的事件订阅：event -> [(pluginId, fn)]
std::mutex g_evMutex;
std::map<std::string, std::vector<std::pair<std::string, OIPluginEventFn> > > g_subs;

// 当前请求上下文（每个线程独立）
thread_local std::string tl_userId;
thread_local std::string tl_userName;
thread_local bool tl_admin = false;
thread_local std::string tl_pid;
thread_local bool tl_inRequest = false;

// 宿主返回给插件的临时字符串（分槽避免互相覆盖）
thread_local std::string tl_r1, tl_r2, tl_r3, tl_r4, tl_r5, tl_r6, tl_r7;

std::string pluginsDir() { return "./plugins/"; }
std::string dataDir() { return "./data/plugins/"; }
std::string stateFile() { return "./data/plugins.json"; }

void appendLog(const std::string& msg) {
    common::createDirectory(dataDir());
    std::string line = common::getTimeStr() + " " + msg + "\n";
    FILE* fp = fopen("./data/plugins/plugins.log", "ab");
    if (!fp) return;
    fwrite(line.data(), 1, line.size(), fp);
    fclose(fp);
}

// ---------- 启用状态 ----------
std::map<std::string, bool> loadState() {
    std::map<std::string, bool> st;
    std::string content = common::readFile(stateFile());
    if (content.empty()) return st;
    std::vector<std::string> lines = common::split(content, '\n');
    for (size_t i = 0; i < lines.size(); i++) {
        if (common::trim(lines[i]).empty()) continue;
        std::map<std::string, std::string> o = common::jsonParseObject(lines[i]);
        if (!o.count("id")) continue;
        st[o["id"]] = (o.count("enabled") && (o["enabled"] == "1" || o["enabled"] == "true"));
    }
    return st;
}

void saveState(const std::map<std::string, bool>& st) {
    std::string out;
    for (auto& kv : st) {
        out += "{\"id\":\"" + common::jsonEscape(kv.first) + "\",\"enabled\":\"" +
               (kv.second ? "1" : "0") + "\"}\n";
    }
    common::createDirectory("./data");
    common::writeFile(stateFile(), out);
}

// ---------- 插件 KV ----------
void loadKvLocked(const std::string& id) {
    if (g_kvLoaded.count(id)) return;
    g_kvLoaded[id] = true;
    std::string content = common::readFile(dataDir() + id + ".json");
    if (content.empty()) return;
    std::vector<std::string> lines = common::split(content, '\n');
    for (size_t i = 0; i < lines.size(); i++) {
        if (common::trim(lines[i]).empty()) continue;
        std::map<std::string, std::string> o = common::jsonParseObject(lines[i]);
        if (o.count("k") && o.count("v")) g_kv[id][o["k"]] = o["v"];
    }
}

void saveKvLocked(const std::string& id) {
    common::createDirectory(dataDir());
    std::string out;
    for (auto& kv : g_kv[id])
        out += "{\"k\":\"" + common::jsonEscape(kv.first) + "\",\"v\":\"" + common::jsonEscape(kv.second) + "\"}\n";
    common::writeFile(dataDir() + id + ".json", out);
}

// ---------- 宿主提供给插件的函数 ----------
const char* OI_PLUGIN_CALL host_user_id() { return tl_userId.c_str(); }
const char* OI_PLUGIN_CALL host_user_name() { return tl_userName.c_str(); }
int OI_PLUGIN_CALL host_is_admin() { return tl_admin ? 1 : 0; }
const char* OI_PLUGIN_CALL host_plugin_id() { return tl_pid.c_str(); }

const char* OI_PLUGIN_CALL host_kv_get(const char* key) {
    if (!key) return "";
    std::lock_guard<std::mutex> lk(g_kvMutex);
    loadKvLocked(tl_pid);
    auto it = g_kv[tl_pid].find(key);
    return it == g_kv[tl_pid].end() ? "" : it->second.c_str();
}

void OI_PLUGIN_CALL host_kv_set(const char* key, const char* value) {
    if (!key) return;
    std::lock_guard<std::mutex> lk(g_kvMutex);
    loadKvLocked(tl_pid);
    g_kv[tl_pid][key] = value ? value : "";
    saveKvLocked(tl_pid);
}

void OI_PLUGIN_CALL host_kv_del(const char* key) {
    if (!key) return;
    std::lock_guard<std::mutex> lk(g_kvMutex);
    loadKvLocked(tl_pid);
    g_kv[tl_pid].erase(key);
    saveKvLocked(tl_pid);
}

void OI_PLUGIN_CALL host_log(const char* msg) { appendLog("[" + tl_pid + "] " + (msg ? msg : "")); }
long long OI_PLUGIN_CALL host_now() { return (long long)time(NULL); }

long long OI_PLUGIN_CALL host_coins_balance() {
    if (tl_userId.empty()) return -1;
    User* u = DataStore::instance().findUserById(tl_userId);
    return u ? u->gold : -1;
}

long long OI_PLUGIN_CALL host_coins_add(long long amount, const char* reason) {
    if (tl_userId.empty()) return -1;
    User* u = DataStore::instance().findUserById(tl_userId);
    if (!u) return -1;
    u->gold += amount;
    if (u->gold < 0) u->gold = 0;
    DataStore::instance().saveUsers();
    appendLog("[" + tl_pid + "] coins " + (amount >= 0 ? "+" : "") + std::to_string(amount) +
              " -> " + tl_userName + " (" + (reason ? reason : "") + ")");
    return u->gold;
}

int OI_PLUGIN_CALL host_subscribe(const char* event, OIPluginEventFn fn) {
    if (!event || !fn) return -1;
    std::lock_guard<std::mutex> lk(g_evMutex);
    g_subs[event].push_back(std::make_pair(tl_pid, fn));
    return 0;
}

int OI_PLUGIN_CALL host_emit(const char* event, const char* payload) {
    if (!event) return -1;
    emit(event, payload ? payload : "");
    return 0;
}

const char* OI_PLUGIN_CALL host_html_escape(const char* s) { tl_r1 = common::htmlEscape(s ? s : ""); return tl_r1.c_str(); }
const char* OI_PLUGIN_CALL host_url_decode(const char* s) { tl_r2 = common::urlDecode(s ? s : ""); return tl_r2.c_str(); }
const char* OI_PLUGIN_CALL host_url_encode(const char* s) { tl_r3 = common::urlEncode(s ? s : ""); return tl_r3.c_str(); }

const char* OI_PLUGIN_CALL host_form_value(const char* body, const char* key) {
    tl_r4.clear();
    if (!body || !key) return tl_r4.c_str();
    std::string b = body, k = key;
    size_t p = 0;
    while (p < b.size()) {
        size_t amp = b.find('&', p);
        if (amp == std::string::npos) amp = b.size();
        std::string item = b.substr(p, amp - p);
        size_t eq = item.find('=');
        if (eq != std::string::npos) {
            if (common::urlDecode(item.substr(0, eq)) == k) {
                tl_r4 = common::urlDecode(item.substr(eq + 1));
                return tl_r4.c_str();
            }
        }
        p = amp + 1;
    }
    return tl_r4.c_str();
}

// ---------- ABI 2：人与人 ----------
const char* OI_PLUGIN_CALL host_users_json() {
    std::string out = "[";
    std::vector<User>& us = DataStore::instance().users;
    bool first = true;
    int n = 0;
    for (size_t i = 0; i < us.size() && n < 300; i++) {
        if (!first) out += ",";
        first = false;
        out += "{\"id\":\"" + common::jsonEscape(us[i].id) + "\",\"name\":\"" +
               common::jsonEscape(us[i].username) + "\",\"rating\":\"" +
               std::to_string(us[i].rating) + "\"}";
        n++;
    }
    out += "]";
    tl_r5 = out;
    return tl_r5.c_str();
}

const char* OI_PLUGIN_CALL host_user_name_by_id(const char* id) {
    tl_r6.clear();
    if (!id || !*id) return tl_r6.c_str();
    User* u = DataStore::instance().findUserById(id);
    if (u) tl_r6 = u->username;
    return tl_r6.c_str();
}

int OI_PLUGIN_CALL host_notify(const char* userId, const char* text, const char* link) {
    if (!userId || !*userId || !text) return -1;
    User* u = DataStore::instance().findUserById(userId);
    if (!u) return -1;
    Message m;
    m.id = common::genId();
    m.fromId = "system";
    m.toId = u->id;
    m.content = std::string(text);
    if (link && *link) m.content += "（打开：" + std::string(link) + "）";
    m.sendTime = common::getTimeStr();
    m.read = false;
    DataStore::instance().messages.push_back(m);
    DataStore::instance().saveMessages();
    return 0;
}

const char* OI_PLUGIN_CALL host_kv_get_other(const char* pluginId, const char* key) {    tl_r7.clear();
    if (!pluginId || !key) return tl_r7.c_str();
    std::string pid = pluginId;
    bool ok = !pid.empty() && pid.size() < 64;
    for (size_t i = 0; i < pid.size() && ok; i++) {
        char ch = pid[i];
        if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
              (ch >= '0' && ch <= '9') || ch == '-' || ch == '_')) ok = false;
    }
    if (!ok) return tl_r7.c_str();
    std::lock_guard<std::mutex> lk(g_kvMutex);
    loadKvLocked(pid);
    auto it = g_kv[pid].find(key);
    if (it != g_kv[pid].end()) tl_r7 = it->second;
    return tl_r7.c_str();
}

long long OI_PLUGIN_CALL host_coins_add_to(const char* userId, long long amount, const char* reason) {
    if (!userId || !*userId) return -1;
    User* u = DataStore::instance().findUserById(userId);
    if (!u) return -1;
    u->gold += amount;
    if (u->gold < 0) u->gold = 0;
    DataStore::instance().saveUsers();
    appendLog("[" + tl_pid + "] coins " + (amount >= 0 ? "+" : "") + std::to_string(amount) +
              " -> " + u->username + " (" + (reason ? reason : "") + ")");
    return u->gold;
}

OIPluginHost& makeHost() {    // 必须是进程级生命周期：插件会保存这个指针，栈上的结构体会悬空
    static OIPluginHost h;
    static bool inited = false;
    if (inited) return h;
    inited = true;
    memset(&h, 0, sizeof(h));
    h.abi = OI_PLUGIN_ABI;
    h.user_id = host_user_id;
    h.user_name = host_user_name;
    h.user_is_admin = host_is_admin;
    h.plugin_id = host_plugin_id;
    h.kv_get = host_kv_get;
    h.kv_set = host_kv_set;
    h.kv_del = host_kv_del;
    h.log = host_log;
    h.now = host_now;
    h.coins_balance = host_coins_balance;
    h.coins_add = host_coins_add;
    h.subscribe = host_subscribe;
    h.emit = host_emit;
    h.html_escape = host_html_escape;
    h.url_decode = host_url_decode;
    h.url_encode = host_url_encode;
    h.form_value = host_form_value;
    h.users_json = host_users_json;
    h.user_name_by_id = host_user_name_by_id;
    h.notify = host_notify;
    h.kv_get_other = host_kv_get_other;
    h.coins_add_to = host_coins_add_to;
    return h;
}

// ---------- 装载 / 卸载 ----------
bool loadEntry(Entry& e) {
    e.info.lastError.clear();
    std::string dllPath = e.info.dir + "/" + (e.info.dll.empty() ? "plugin.dll" : e.info.dll);
    if (!common::fileExists(dllPath)) {
        e.info.lastError = "找不到插件文件 " + dllPath;
        return false;
    }
    HMODULE h = LoadLibraryA(dllPath.c_str());
    if (!h) {
        e.info.lastError = "LoadLibrary 失败（错误码 " + std::to_string((long long)GetLastError()) + "）";
        return false;
    }
    e.fn.abi = (int(*)())GetProcAddress(h, "oi_plugin_abi");
    e.fn.init = (int(*)(OIPluginHost*))GetProcAddress(h, "oi_plugin_init");
    e.fn.handle = (char*(*)(const char*, const char*, const char*, const char*, const char**))GetProcAddress(h, "oi_plugin_handle");
    e.fn.freeMem = (void(*)(char*))GetProcAddress(h, "oi_plugin_free");
    e.fn.shutdown = (void(*)(void))GetProcAddress(h, "oi_plugin_shutdown");
    if (!e.fn.abi || !e.fn.init || !e.fn.handle) {
        FreeLibrary(h);
        e.info.lastError = "缺少导出函数（需要 oi_plugin_abi / oi_plugin_init / oi_plugin_handle）";
        return false;
    }
    int abi = e.fn.abi();
    if (abi != OI_PLUGIN_ABI) {
        FreeLibrary(h);
        e.info.lastError = "ABI 不匹配：插件 " + std::to_string(abi) + "，宿主 " + std::to_string((long long)OI_PLUGIN_ABI);
        return false;
    }
    OIPluginHost& host = makeHost();
    tl_pid = e.info.id;
    tl_userId.clear(); tl_userName.clear(); tl_admin = false;
    int rc = e.fn.init(&host);
    if (rc != 0) {
        FreeLibrary(h);
        e.info.lastError = "oi_plugin_init 返回 " + std::to_string(rc);
        return false;
    }
    e.module = h;
    e.info.loaded = true;
    appendLog("loaded " + e.info.id + " v" + e.info.version);
    return true;
}

void unloadEntry(Entry& e) {
    if (e.module) {
        if (e.fn.shutdown) { tl_pid = e.info.id; e.fn.shutdown(); }
        FreeLibrary(e.module);
        e.module = nullptr;
        appendLog("unloaded " + e.info.id);
    }
    e.info.loaded = false;
    // 清掉该插件的事件订阅，避免悬空函数指针
    std::lock_guard<std::mutex> lk(g_evMutex);
    for (auto it = g_subs.begin(); it != g_subs.end();) {
        auto& v = it->second;
        for (size_t i = 0; i < v.size();) {
            if (v[i].first == e.info.id) v.erase(v.begin() + i);
            else i++;
        }
        if (v.empty()) it = g_subs.erase(it);
        else ++it;
    }
}

std::string jget(const std::map<std::string, std::string>& o, const char* k, const std::string& def = "") {
    auto it = o.find(k);
    return it == o.end() ? def : it->second;
}

bool scanOne(const std::string& id, const std::map<std::string, bool>& st) {
    std::string dir = pluginsDir() + id;
    std::string mf = dir + "/plugin.json";
    if (!common::fileExists(mf)) return false;
    std::map<std::string, std::string> m = common::jsonParseObject(common::readFile(mf));
    if (m.empty()) return false;
    Entry e;
    e.info.id = jget(m, "id", id);
    if (e.info.id.empty()) e.info.id = id;
    e.info.name = jget(m, "name", e.info.id);
    e.info.version = jget(m, "version", "0.0.0");
    e.info.author = jget(m, "author", "");
    e.info.description = jget(m, "description", "");
    e.info.icon = jget(m, "icon", "🔌");
    e.info.navTitle = jget(m, "nav_title", "");
    e.info.navPath = jget(m, "nav_path", "/plugin/" + e.info.id);
    e.info.navGroup = jget(m, "nav_group", "tools");
    e.info.dll = jget(m, "dll", "plugin.dll");
    e.info.abi = common::stringToInt(jget(m, "abi", "1"));
    e.info.dir = dir;
    auto sit = st.find(e.info.id);
    bool def = (jget(m, "default_enabled", "0") == "1" || jget(m, "default_enabled", "0") == "true");
    e.info.enabled = (sit != st.end()) ? sit->second : def;
    g_table[e.info.id] = e;
    return true;
}

} // namespace

// ---------------- 对外接口 ----------------

void log(const std::string& msg) { appendLog(msg); }

void init() {
    std::lock_guard<std::mutex> lk(g_tableMutex);
    if (g_inited) {
        // 已经初始化过：只补齐新增的插件目录
    }
    g_inited = true;
    std::map<std::string, bool> st = loadState();
    common::createDirectory("./plugins");
    common::createDirectory(dataDir());

    std::string pattern = pluginsDir() + "*";
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern.c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            std::string id = fd.cFileName;
            if (id == "." || id == "..") continue;
            if (g_table.count(id)) continue;
            scanOne(id, st);
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }

    for (auto& kv : g_table) {
        Entry& e = kv.second;
        if (!e.info.enabled) continue;
        if (e.info.loaded) continue;
        if (!loadEntry(e)) appendLog("load failed " + e.info.id + ": " + e.info.lastError);
    }
}

void reloadAll() {
    std::lock_guard<std::mutex> lk(g_tableMutex);
    std::map<std::string, bool> st = loadState();
    for (auto& kv : g_table) unloadEntry(kv.second);
    if (g_table.size() == 0) { /* 首次 */ }
    std::map<std::string, Entry> keep = g_table;
    for (auto& kv : keep) {
        Entry& e = kv.second;
        e.module = nullptr;
        e.info.loaded = false;
        auto sit = st.find(e.info.id);
        if (sit != st.end()) e.info.enabled = sit->second;
        if (e.info.enabled && !loadEntry(e))
            appendLog("reload failed " + e.info.id + ": " + e.info.lastError);
    }
}

std::vector<PluginInfo> list() {
    std::lock_guard<std::mutex> lk(g_tableMutex);
    std::vector<PluginInfo> out;
    for (auto& kv : g_table) out.push_back(kv.second.info);
    std::sort(out.begin(), out.end(), [](const PluginInfo& a, const PluginInfo& b) { return a.id < b.id; });
    return out;
}

PluginInfo* find(const std::string& id) {
    std::lock_guard<std::mutex> lk(g_tableMutex);
    auto it = g_table.find(id);
    return it == g_table.end() ? nullptr : &it->second.info;
}

bool setEnabled(const std::string& id, bool enabled) {
    {
        std::lock_guard<std::mutex> lk(g_tableMutex);
        auto it = g_table.find(id);
        if (it == g_table.end()) return false;
        Entry& e = it->second;
        e.info.enabled = enabled;
        if (!enabled) unloadEntry(e);
        else if (!e.info.loaded && !loadEntry(e)) {
            appendLog("enable failed " + id + ": " + e.info.lastError);
            return false;
        }
    }
    std::map<std::string, bool> st = loadState();
    st[id] = enabled;
    saveState(st);
    return true;
}

bool reload(const std::string& id) {
    {
        std::lock_guard<std::mutex> lk(g_tableMutex);
        auto it = g_table.find(id);
        if (it == g_table.end()) return false;
        Entry& e = it->second;
        if (e.module) unloadEntry(e);
        if (!e.info.enabled) return true;
        if (!loadEntry(e)) return false;
    }
    return true;
}

std::vector<NavItem> navItems() {
    std::vector<PluginInfo> ps = list();
    std::vector<NavItem> out;
    for (size_t i = 0; i < ps.size(); i++) {
        if (!ps[i].enabled || !ps[i].loaded || ps[i].navTitle.empty()) continue;
        NavItem n;
        n.title = ps[i].navTitle;
        n.path = ps[i].navPath.empty() ? ("/plugin/" + ps[i].id) : ps[i].navPath;
        n.icon = ps[i].icon;
        n.group = ps[i].navGroup;
        out.push_back(n);
    }
    return out;
}

void emit(const std::string& event, const std::string& payload) {
    std::vector<std::pair<std::string, OIPluginEventFn> > subs;
    {
        std::lock_guard<std::mutex> lk(g_evMutex);
        auto it = g_subs.find(event);
        if (it != g_subs.end()) subs = it->second;
    }
    for (size_t i = 0; i < subs.size(); i++) {
        // 切到订阅者上下文，保证它读到的 plugin_id 是自己
        std::string savedPid = tl_pid;
        tl_pid = subs[i].first;
        if (subs[i].second) subs[i].second(event.c_str(), payload.c_str());
        tl_pid = savedPid;
    }
}

bool dispatch(const std::string& method, const std::string& path,
              const std::string& body, User* user,
              std::string& out, bool& rawJson, std::string& outTitle) {
    rawJson = false;
    std::string pure = path;
    std::string query;
    size_t q = pure.find('?');
    if (q != std::string::npos) { query = pure.substr(q + 1); pure = pure.substr(0, q); }
    if (pure.compare(0, 8, "/plugin/") != 0) return false;

    std::string rest = pure.substr(8);
    std::string id = rest, sub;
    size_t sl = rest.find('/');
    if (sl != std::string::npos) { id = rest.substr(0, sl); sub = rest.substr(sl + 1); }
    if (id.empty()) return false;

    HMODULE mod = nullptr;
    Funcs fn;
    std::string name;
    {
        std::lock_guard<std::mutex> lk(g_tableMutex);
        auto it = g_table.find(id);
        if (it == g_table.end()) return false;
        Entry& e = it->second;
        if (!e.info.enabled) { outTitle = "插件未启用"; out = "该插件已被管理员停用。"; return true; }
        if (!e.info.loaded && !loadEntry(e)) {
            outTitle = "插件加载失败";
            out = "<div class='alert alert-error'>插件 <b>" + common::htmlEscape(id) + "</b> 加载失败：" +
                  common::htmlEscape(e.info.lastError) + "</div>";
            return true;
        }
        mod = e.module;
        fn = e.fn;
        name = e.info.name;
    }
    if (!mod || !fn.handle) return false;

    std::string savedPid = tl_pid, savedUid = tl_userId, savedUname = tl_userName;
    bool savedAdmin = tl_admin;
    tl_pid = id;
    tl_userId = user ? user->id : "";
    tl_userName = user ? user->username : "";
    tl_admin = user && user->role == ROLE_ADMIN;

    const char* ct = "text/html; charset=utf-8";
    char* res = fn.handle(method.c_str(), sub.c_str(), query.c_str(), body.c_str(), &ct);
    outTitle = name;
    if (res) {
        out = res;
        if (fn.freeMem) fn.freeMem(res);
        if (ct && std::string(ct).find("json") != std::string::npos) rawJson = true;
    } else {
        out = "<div class='alert alert-info'>插件没有返回内容。</div>";
    }

    tl_pid = savedPid; tl_userId = savedUid; tl_userName = savedUname; tl_admin = savedAdmin;
    return true;
}

} // namespace plugins
