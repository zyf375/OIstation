// ============================================================
// 插件示例：书架（bookshelf）
// 演示：插件 KV 存储、页面渲染、事件发布/订阅、与主站联动
// ============================================================
#include "../include/plugin_api.h"
#include <string>
#include <vector>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <ctime>

static OIPluginHost* H = nullptr;

// ---------- 小工具 ----------
static std::string esc(const std::string& s) { return H->html_escape(s.c_str()); }
static std::string kvGet(const std::string& k) { return H->kv_get(k.c_str()); }
static void kvSet(const std::string& k, const std::string& v) { H->kv_set(k.c_str(), v.c_str()); }
static std::string uid() { return H->user_id(); }

// 字段里不允许出现分隔符，避免串行化错位
static std::string clean(std::string s) {
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '|' || s[i] == '\n' || s[i] == '\r' || s[i] == '\t') s[i] = ' ';
    }
    while (!s.empty() && s[0] == ' ') s.erase(0, 1);
    while (!s.empty() && s.back() == ' ') s.pop_back();
    if (s.size() > 500) s = s.substr(0, 500);
    return s;
}

static std::vector<std::string> splitBar(const std::string& s, char sep) {
    std::vector<std::string> out;
    std::string cur;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == sep) { out.push_back(cur); cur.clear(); }
        else cur += s[i];
    }
    out.push_back(cur);
    return out;
}

struct Book {
    std::string title, author, total, read, status, note, pid, drive, time;
};

static std::vector<Book> loadBooks() {
    std::vector<Book> out;
    std::string raw = kvGet("books:" + uid());
    std::vector<std::string> lines = splitBar(raw, '\n');
    for (size_t i = 0; i < lines.size(); i++) {
        if (lines[i].empty()) continue;
        std::vector<std::string> f = splitBar(lines[i], '|');
        if (f.size() < 9) continue;
        Book b;
        b.title = f[0]; b.author = f[1]; b.total = f[2]; b.read = f[3]; b.status = f[4];
        b.note = f[5]; b.pid = f[6]; b.drive = f[7]; b.time = f[8];
        out.push_back(b);
    }
    return out;
}

static void saveBooks(const std::vector<Book>& books) {
    std::string raw;
    for (size_t i = 0; i < books.size(); i++) {
        raw += books[i].title + "|" + books[i].author + "|" + books[i].total + "|" + books[i].read + "|" +
               books[i].status + "|" + books[i].note + "|" + books[i].pid + "|" + books[i].drive + "|" +
               books[i].time + "\n";
    }
    kvSet("books:" + uid(), raw);
}

static std::string nowStr() {
    time_t t = (time_t)H->now();
    struct tm* lt = localtime(&t);
    char buf[32];
    snprintf(buf, sizeof(buf), "%04d-%02d-%02d", lt->tm_year + 1900, lt->tm_mon + 1, lt->tm_mday);
    return buf;
}

static std::string pct(int read, int total) {
    if (total <= 0) return "0";
    int p = read * 100 / total;
    if (p < 0) p = 0;
    if (p > 100) p = 100;
    return std::to_string(p);
}

// ---------- 页面 ----------
static std::string renderPage(const std::string& flash) {
    std::vector<Book> books = loadBooks();
    std::string h;
    h += "<style>"
         ".bs-wrap{display:flex;flex-direction:column;gap:14px}"
         ".bs-form{display:grid;grid-template-columns:repeat(auto-fit,minmax(150px,1fr));gap:10px}"
         ".bs-bar{height:6px;border-radius:99px;background:var(--border-soft);overflow:hidden}"
         ".bs-bar i{display:block;height:100%;background:linear-gradient(90deg,#4a9be0,#2f7fc0)}"
         ".bs-item{padding:12px 14px;border:1px solid var(--border-soft);border-radius:12px;margin-bottom:10px;background:var(--surface)}"
         ".bs-title{font-weight:700;color:var(--text-strong);font-size:15px}"
         ".bs-meta{font-size:12px;color:var(--muted);margin-top:2px}"
         ".bs-note{font-size:13px;color:var(--text);margin-top:6px;white-space:pre-wrap}"
         "</style>";

    h += "<div class='bs-wrap'>";
    if (!flash.empty()) h += "<div class='alert alert-success'>" + esc(flash) + "</div>";

    h += "<div class='card'><h3 style='margin-top:0;'>📚 我的书架</h3>"
         "<div class='card-meta'>记录在读的书，进度与笔记自动保存；可关联题目和云盘，读完会计入统计。</div>"
         "<form method='POST' action='/plugin/bookshelf' class='bs-form' style='margin-top:12px;'>"
         "<input type='hidden' name='action' value='add'/>"
         "<div class='form-group' style='margin:0;'><label>书名</label><input name='title' required placeholder='算法导论'/></div>"
         "<div class='form-group' style='margin:0;'><label>作者</label><input name='author' placeholder='CLRS'/></div>"
         "<div class='form-group' style='margin:0;'><label>总页数</label><input name='total' type='number' min='0' value='0'/></div>"
         "<div class='form-group' style='margin:0;'><label>关联题目 ID</label><input name='pid' placeholder='1001'/></div>"
         "<div class='form-group' style='margin:0;'><label>关联云盘路径</label><input name='drive' placeholder='books/clrs.pdf'/></div>"
         "<div class='form-group' style='margin:0;grid-column:1/-1;'><label>笔记</label>"
         "<input name='note' placeholder='想记下的一句话'/></div>"
         "<div style='grid-column:1/-1;'><button class='btn' type='submit'>＋ 加入书架</button></div>"
         "</form></div>";

    int finished = 0;
    for (size_t i = 0; i < books.size(); i++) if (books[i].status == "1") finished++;

    h += "<div class='card'><h3 style='margin-top:0;'>书单（" + std::to_string(books.size()) +
         " 本，读完 " + std::to_string(finished) + " 本）</h3>";
    if (books.empty()) {
        h += "<div class='empty-state'>书架还是空的，添加第一本书吧。</div>";
    }
    for (size_t i = 0; i < books.size(); i++) {
        const Book& b = books[i];
        int total = atoi(b.total.c_str()), read = atoi(b.read.c_str());
        std::string bar = pct(read, total);
        h += "<div class='bs-item'><div style='display:flex;gap:10px;align-items:baseline;flex-wrap:wrap;'>"
             "<span class='bs-title'>" + esc(b.title) + "</span>"
             "<span class='bs-meta'>" + esc(b.author) + "</span>"
             "<span class='bs-meta' style='margin-left:auto;'>" + bar + "%</span></div>"
             "<div class='bs-bar' style='margin:8px 0;'><i style='width:" + bar + "%'></i></div>"
             "<div class='bs-meta'>" + (b.status == "1" ? "✅ 已读完" : "📖 在读") +
             " · " + std::to_string(read) + "/" + std::to_string(total) + " 页 · " + esc(b.time);
        if (!b.pid.empty()) h += " · <a href='/problem/" + esc(b.pid) + "'>题目 " + esc(b.pid) + "</a>";
        if (!b.drive.empty()) h += " · <a href='/drive/folder/" + esc(b.drive) + "'>云盘文件</a>";
        h += "</div>";
        if (!b.note.empty()) h += "<div class='bs-note'>💬 " + esc(b.note) + "</div>";
        h += "<div style='display:flex;gap:6px;flex-wrap:wrap;margin-top:8px;'>"
             "<form method='POST' action='/plugin/bookshelf' style='display:flex;gap:4px;align-items:center;'>"
             "<input type='hidden' name='action' value='progress'/><input type='hidden' name='idx' value='" + std::to_string(i) + "'/>"
             "<input name='read' type='number' min='0' value='" + std::to_string(read) + "' style='width:100px;'/>"
             "<button class='btn btn-sm' type='submit'>更新进度</button></form>";
        if (b.status != "1")
            h += "<form method='POST' action='/plugin/bookshelf' style='display:inline;'>"
                 "<input type='hidden' name='action' value='finish'/><input type='hidden' name='idx' value='" + std::to_string(i) + "'/>"
                 "<button class='btn btn-sm btn-outline' type='submit'>标记读完</button></form>";
        h += "<form method='POST' action='/plugin/bookshelf' style='display:inline;'>"
             "<input type='hidden' name='action' value='delete'/><input type='hidden' name='idx' value='" + std::to_string(i) + "'/>"
             "<button class='btn btn-sm btn-danger' type='submit' onclick=\"return confirm('确定移出书架？')\">移出</button></form>"
             "</div></div>";
    }
    h += "</div>";

    // 联动：显示其他插件推送过来的最近对局
    std::string last = kvGet("lastgame:" + uid());
    if (!last.empty()) {
        h += "<div class='card'><h3 style='margin-top:0;'>🔗 来自其他插件</h3>"
             "<div class='card-meta' style='white-space:pre-wrap;'>" + esc(last) + "</div></div>";
    }
    h += "</div>";
    return h;
}

// ---------- 事件订阅：棋类插件结束时推送过来 ----------
static void onGameFinished(const char* event, const char* payload) {
    std::string e = event ? event : "";
    std::string p = payload ? payload : "";
    if (e.empty()) return;
    std::string line;
    if (e == "gomoku.finished") line = "五子棋：" + p;
    else if (e == "go.finished") line = "围棋：" + p;
    else line = e + "：" + p;
    // 事件发生在「发起方」的用户上下文里，userId 仍是当前用户
    kvSet("lastgame:" + uid(), line);
}

// ---------- 入口 ----------
static char* makeOut(const std::string& s, const char** ct) {
    *ct = "text/html; charset=utf-8";
    char* p = (char*)malloc(s.size() + 1);
    if (!p) return nullptr;
    memcpy(p, s.data(), s.size());
    p[s.size()] = 0;
    return p;
}

OI_PLUGIN_EXPORT int OI_PLUGIN_CALL oi_plugin_abi(void) { return OI_PLUGIN_ABI; }

OI_PLUGIN_EXPORT int OI_PLUGIN_CALL oi_plugin_init(OIPluginHost* host) {
    if (!host || host->abi != OI_PLUGIN_ABI) return -1;
    H = host;
    H->subscribe("gomoku.finished", onGameFinished);
    H->subscribe("go.finished", onGameFinished);
    H->log("bookshelf plugin ready");
    return 0;
}

OI_PLUGIN_EXPORT char* OI_PLUGIN_CALL oi_plugin_handle(const char* method, const char* sub,
                                                       const char* query, const char* body,
                                                       const char** out_ctype) {
    (void)query;
    if (!H) return nullptr;
    if (uid().empty()) {
        *out_ctype = "text/html; charset=utf-8";
        return makeOut("<div class='alert alert-warning'>请先登录后再使用书架。</div>", out_ctype);
    }

    std::string m = method ? method : "GET";
    std::string flash;

    if (m == "POST") {
        std::string act = H->form_value(body, "action");
        std::vector<Book> books = loadBooks();
        int idx = atoi(H->form_value(body, "idx"));
        if (act == "add") {
            Book b;
            b.title = clean(H->form_value(body, "title"));
            b.author = clean(H->form_value(body, "author"));
            b.total = H->form_value(body, "total");
            b.read = "0";
            b.status = "0";
            b.note = clean(H->form_value(body, "note"));
            b.pid = clean(H->form_value(body, "pid"));
            b.drive = clean(H->form_value(body, "drive"));
            b.time = nowStr();
            if (b.total.empty()) b.total = "0";
            if (!b.title.empty()) {
                books.push_back(b);
                saveBooks(books);
                H->emit("bookshelf.book_added", ("{\"title\":\"" + b.title + "\"}").c_str());
                flash = "已加入书架：" + b.title;
            }
        } else if (act == "progress" && idx >= 0 && idx < (int)books.size()) {
            std::string r = H->form_value(body, "read");
            books[idx].read = r.empty() ? "0" : r;
            int total = atoi(books[idx].total.c_str()), rd = atoi(books[idx].read.c_str());
            if (total > 0 && rd >= total) { books[idx].status = "1"; books[idx].read = books[idx].total; }
            saveBooks(books);
            flash = "进度已更新";
        } else if (act == "finish" && idx >= 0 && idx < (int)books.size()) {
            books[idx].status = "1";
            books[idx].read = books[idx].total;
            saveBooks(books);
            H->emit("bookshelf.book_finished", ("{\"title\":\"" + books[idx].title + "\"}").c_str());
            H->coins_add(3, "读完一本书");
            flash = "已读完《" + books[idx].title + "》，奖励 3 金币";
        } else if (act == "delete" && idx >= 0 && idx < (int)books.size()) {
            books.erase(books.begin() + idx);
            saveBooks(books);
            flash = "已移出书架";
        }
    }
    return makeOut(renderPage(flash), out_ctype);
}

OI_PLUGIN_EXPORT void OI_PLUGIN_CALL oi_plugin_free(char* p) { if (p) free(p); }
OI_PLUGIN_EXPORT void OI_PLUGIN_CALL oi_plugin_shutdown(void) { H = nullptr; }
