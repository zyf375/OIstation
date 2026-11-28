// ============================================================
// 插件：书架（人与人）
// 公开书架 / 逛别人的书架 / 留言 / 推荐给好友 / 接收棋局事件
// ============================================================
#include "../include/plugin_api.h"
#include <string>
#include <vector>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <ctime>

static OIPluginHost* H = nullptr;

static std::string esc(const std::string& s) { return H->html_escape(s.c_str()); }
static std::string kvGet(const std::string& k) { return H->kv_get(k.c_str()); }
static void kvSet(const std::string& k, const std::string& v) { H->kv_set(k.c_str(), v.c_str()); }
static std::string uid() { return H->user_id(); }
static std::string uname() { return H->user_name(); }
static std::string nameOf(const std::string& id) {
    std::string n = H->user_name_by_id(id.c_str());
    return n.empty() ? "已注销用户" : n;
}
static void ntf(const std::string& to, const std::string& text, const std::string& link) {
    H->notify(to.c_str(), text.c_str(), link.c_str());
}
static std::string jesc(const std::string& s) {
    std::string o;
    for (size_t i = 0; i < s.size(); i++) {
        char c = s[i];
        if (c == '"' || c == '\\') { o += '\\'; o += c; }
        else if ((unsigned char)c < 0x20) o += ' ';
        else o += c;
    }
    return o;
}
static std::string clean(std::string s, size_t maxLen = 500) {
    for (size_t i = 0; i < s.size(); i++)
        if (s[i] == '|' || s[i] == '\n' || s[i] == '\r' || s[i] == '\t') s[i] = ' ';
    while (!s.empty() && s[0] == ' ') s.erase(0, 1);
    while (!s.empty() && s.back() == ' ') s.pop_back();
    if (s.size() > maxLen) s = s.substr(0, maxLen);
    return s;
}
static std::vector<std::string> sp(const std::string& s, char sep) {
    std::vector<std::string> out; std::string cur;
    for (size_t i = 0; i < s.size(); i++) { if (s[i] == sep) { out.push_back(cur); cur.clear(); } else cur += s[i]; }
    out.push_back(cur); return out;
}

struct Book {
    std::string title, author, total, read, status, note, pid, drive, time;
};

static std::vector<Book> loadBooksOf(const std::string& who) {
    std::vector<Book> out;
    std::vector<std::string> lines = sp(kvGet("books:" + who), '\n');
    for (size_t i = 0; i < lines.size(); i++) {
        if (lines[i].empty()) continue;
        std::vector<std::string> f = sp(lines[i], '|');
        if (f.size() < 9) continue;
        Book b;
        b.title = f[0]; b.author = f[1]; b.total = f[2]; b.read = f[3]; b.status = f[4];
        b.note = f[5]; b.pid = f[6]; b.drive = f[7]; b.time = f[8];
        out.push_back(b);
    }
    return out;
}
static void saveBooksOf(const std::string& who, const std::vector<Book>& books) {
    std::string raw;
    for (size_t i = 0; i < books.size(); i++)
        raw += books[i].title + "|" + books[i].author + "|" + books[i].total + "|" + books[i].read + "|" +
               books[i].status + "|" + books[i].note + "|" + books[i].pid + "|" + books[i].drive + "|" +
               books[i].time + "\n";
    kvSet("books:" + who, raw);
}

// 有书架的读者（用于「逛别人的书架」）
static std::vector<std::string> owners() {
    std::vector<std::string> out, lines = sp(kvGet("owners"), '\n');
    for (size_t i = 0; i < lines.size(); i++) if (!lines[i].empty()) out.push_back(lines[i]);
    return out;
}
static void touchOwner(const std::string& who) {
    std::vector<std::string> l = owners();
    for (size_t i = 0; i < l.size(); i++) if (l[i] == who) return;
    l.push_back(who);
    std::string s; for (size_t i = 0; i < l.size(); i++) s += l[i] + "\n";
    kvSet("owners", s);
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
    if (p < 0) p = 0; if (p > 100) p = 100;
    return std::to_string(p);
}

// 留言：cmt:<owner>:<idx> → 每行 uid|文本|日期
static std::vector<std::string> commentsOf(const std::string& owner, int idx) {
    std::vector<std::string> out, lines = sp(kvGet("cmt:" + owner + ":" + std::to_string(idx)), '\n');
    for (size_t i = 0; i < lines.size(); i++) if (!lines[i].empty()) out.push_back(lines[i]);
    return out;
}

static const char* kStyle =
    "<style>"
    ".bs-item{padding:12px 14px;border:1px solid var(--border-soft);border-radius:12px;margin-bottom:10px;background:var(--surface)}"
    ".bs-title{font-weight:700;color:var(--text-strong);font-size:15px}"
    ".bs-meta{font-size:12px;color:var(--muted);margin-top:2px}"
    ".bs-bar{height:6px;border-radius:99px;background:var(--border-soft);overflow:hidden;margin:8px 0}"
    ".bs-bar i{display:block;height:100%;background:linear-gradient(90deg,#4a9be0,#2f7fc0)}"
    ".bs-note{font-size:13px;color:var(--text);margin-top:6px;white-space:pre-wrap}"
    ".bs-cmt{margin-top:8px;padding:8px 10px;background:var(--surface-2);border-radius:8px;font-size:12.5px;line-height:1.7}"
    ".bs-grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(210px,1fr));gap:10px}"
    "</style>";

static std::string renderShelf(const std::string& owner, bool editable) {
    std::vector<Book> books = loadBooksOf(owner);
    std::string h;
    int finished = 0;
    for (size_t i = 0; i < books.size(); i++) if (books[i].status == "1") finished++;

    h += "<div class='card'><h4 style='margin-top:0;'>" + std::string(editable ? "📚 我的书架" : ("📚 " + esc(nameOf(owner)) + " 的书架")) +
         "</h4><div class='card-meta'>共 " + std::to_string(books.size()) + " 本，读完 " + std::to_string(finished) + " 本</div>";

    if (books.empty()) {
        h += "<div class='empty-state'>还没有书。</div></div>";
        return h;
    }
    for (size_t i = 0; i < books.size(); i++) {
        const Book& b = books[i];
        int total = atoi(b.total.c_str()), read = atoi(b.read.c_str());
        std::string bar = pct(read, total);
        h += "<div class='bs-item'><div style='display:flex;gap:10px;align-items:baseline;flex-wrap:wrap;'>"
             "<span class='bs-title'>" + esc(b.title) + "</span><span class='bs-meta'>" + esc(b.author) + "</span>"
             "<span class='bs-meta' style='margin-left:auto;'>" + bar + "%</span></div>"
             "<div class='bs-bar'><i style='width:" + bar + "%'></i></div>"
             "<div class='bs-meta'>" + (b.status == "1" ? "✅ 已读完" : "📖 在读") + " · " +
             std::to_string(read) + "/" + std::to_string(total) + " 页 · " + esc(b.time);
        if (!b.pid.empty()) h += " · <a href='/problem/" + esc(b.pid) + "'>题目 " + esc(b.pid) + "</a>";
        if (!b.drive.empty()) h += " · <a href='/drive/folder/" + esc(b.drive) + "'>云盘</a>";
        h += "</div>";
        if (!b.note.empty()) h += "<div class='bs-note'>💬 " + esc(b.note) + "</div>";

        // 留言
        std::vector<std::string> cs = commentsOf(owner, (int)i);
        if (!cs.empty()) {
            h += "<div class='bs-cmt'>";
            for (size_t k = 0; k < cs.size() && k < 20; k++) {
                std::vector<std::string> f = sp(cs[k], '|');
                if (f.size() < 3) continue;
                h += "<div><b>" + esc(nameOf(f[0])) + "</b>：" + esc(f[1]) +
                     " <span style='color:var(--muted);'>" + esc(f[2]) + "</span></div>";
            }
            h += "</div>";
        }
        // 留言框（别人书架）
        if (!editable) {
            h += "<form method='POST' action='/plugin/bookshelf' style='display:flex;gap:6px;margin-top:8px;'>"
                 "<input type='hidden' name='action' value='comment'/><input type='hidden' name='owner' value='" + esc(owner) + "'/>"
                 "<input type='hidden' name='idx' value='" + std::to_string(i) + "'/>"
                 "<input name='text' placeholder='留言（读到哪了 / 推荐理由）' style='flex:1;min-width:120px;'/>"
                 "<button class='btn btn-sm' type='submit'>留言</button></form>";
        }

        if (editable) {
            h += "<div style='display:flex;gap:6px;flex-wrap:wrap;margin-top:8px;'>"
                 "<form method='POST' action='/plugin/bookshelf' style='display:flex;gap:4px;align-items:center;'>"
                 "<input type='hidden' name='action' value='progress'/><input type='hidden' name='idx' value='" + std::to_string(i) + "'/>"
                 "<input name='read' type='number' min='0' value='" + std::to_string(read) + "' style='width:96px;'/>"
                 "<button class='btn btn-sm' type='submit'>更新进度</button></form>";
            if (b.status != "1")
                h += "<form method='POST' action='/plugin/bookshelf' style='display:inline;'>"
                     "<input type='hidden' name='action' value='finish'/><input type='hidden' name='idx' value='" + std::to_string(i) + "'/>"
                     "<button class='btn btn-sm btn-outline' type='submit'>标记读完</button></form>";
            h += "<form method='POST' action='/plugin/bookshelf' style='display:inline;'>"
                 "<input type='hidden' name='action' value='delete'/><input type='hidden' name='idx' value='" + std::to_string(i) + "'/>"
                 "<button class='btn btn-sm btn-danger' type='submit' onclick=\"return confirm('确定移出书架？')\">移出</button></form>";
            h += "<form method='POST' action='/plugin/bookshelf' style='display:inline;display:flex;gap:4px;'>"
                 "<input type='hidden' name='action' value='recommend'/><input type='hidden' name='idx' value='" + std::to_string(i) + "'/>"
                 "<input name='to' placeholder='推荐给（用户名）' style='width:150px;'/>"
                 "<button class='btn btn-sm btn-outline' type='submit'>推荐</button></form>";
            h += "</div>";
        }
        h += "</div>";
    }
    h += "</div>";
    return h;
}

static std::string pageMy(const std::string& flash) {
    std::string h;
    h += kStyle;
    h += "<div class='card'><h3 style='margin-top:0;'>📚 书架</h3>"
         "<div class='card-meta'>记录在读的书与进度；书架对所有人可见，可以逛别人的书架、留言、互推荐。"
         "读完 +3 金币。</div>";
    if (!flash.empty()) h += "<div class='alert alert-success' style='margin-top:8px;'>" + esc(flash) + "</div>";
    h += "</div>";

    h += "<div class='card'><h4 style='margin-top:0;'>＋ 添加一本书</h4>"
         "<form method='POST' action='/plugin/bookshelf' style='display:grid;grid-template-columns:repeat(auto-fit,minmax(150px,1fr));gap:10px;'>"
         "<input type='hidden' name='action' value='add'/>"
         "<div class='form-group' style='margin:0;'><label>书名</label><input name='title' required/></div>"
         "<div class='form-group' style='margin:0;'><label>作者</label><input name='author'/></div>"
         "<div class='form-group' style='margin:0;'><label>总页数</label><input name='total' type='number' min='0' value='0'/></div>"
         "<div class='form-group' style='margin:0;'><label>关联题目</label><input name='pid' placeholder='1001'/></div>"
         "<div class='form-group' style='margin:0;'><label>云盘路径</label><input name='drive' placeholder='books/clrs.pdf'/></div>"
         "<div class='form-group' style='margin:0;grid-column:1/-1;'><label>笔记</label><input name='note'/></div>"
         "<div style='grid-column:1/-1;'><button class='btn' type='submit'>加入书架</button></div></form></div>";

    h += renderShelf(uid(), true);

    // 书架广场
    std::vector<std::string> ow = owners();
    std::string cards;
    int n = 0;
    for (size_t i = 0; i < ow.size(); i++) {
        if (ow[i] == uid()) continue;
        std::vector<Book> bs = loadBooksOf(ow[i]);
        if (bs.empty()) continue;
        n++;
        std::string last = bs.back().title;
        cards += "<a class='bs-item' href='/plugin/bookshelf?u=" + esc(ow[i]) + "' style='text-decoration:none;color:inherit;display:block;'>"
                 "<div class='bs-title'>" + esc(nameOf(ow[i])) + "</div>"
                 "<div class='bs-meta'>" + std::to_string(bs.size()) + " 本 · 最近：" + esc(last) + "</div></a>";
    }
    h += "<div class='card'><h4 style='margin-top:0;'>🔍 逛逛别人的书架</h4>" +
         (n ? ("<div class='bs-grid'>" + cards + "</div>")
            : std::string("<div class='empty-state'>还没有别人建书架。</div>")) + "</div>";

    // 联动：其他插件推送的事件
    std::string last = kvGet("lastgame:" + uid());
    if (!last.empty())
        h += "<div class='card'><h4 style='margin-top:0;'>🔗 来自其他插件</h4>"
             "<div class='card-meta' style='white-space:pre-wrap;'>" + esc(last) + "</div></div>";
    return h;
}

static void onGameFinished(const char* event, const char* payload) {
    std::string e = event ? event : "";
    std::string p = payload ? payload : "";
    std::string line;
    if (e == "gomoku.finished") line = "五子棋对局结束：" + p;
    else if (e == "go.finished") line = "围棋对局结束：" + p;
    else return;
    // 事件在「触发者」上下文里，写他自己的书架活动
    kvSet("lastgame:" + uid(), line);
}

static char* out(const std::string& s, const char** ct) {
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
    H->log("bookshelf(p2p) plugin ready");
    return 0;
}

OI_PLUGIN_EXPORT char* OI_PLUGIN_CALL oi_plugin_handle(const char* method, const char* sub,
                                                       const char* query, const char* body,
                                                       const char** ct) {
    (void)sub;
    if (!H) return nullptr;
    if (uid().empty()) return out("<div class='alert alert-warning'>请先登录后再使用书架。</div>", ct);

    std::string q = query ? query : "";
    std::string visit;
    size_t up = q.find("u=");
    if (up != std::string::npos) {
        visit = q.substr(up + 2);
        size_t amp = visit.find('&');
        if (amp != std::string::npos) visit = visit.substr(0, amp);
    }

    std::string flash;
    if ((method ? method : "GET") == std::string("POST")) {
        std::string act = H->form_value(body, "action");
        std::string owner = H->form_value(body, "owner");
        if (owner.empty()) owner = uid();
        std::vector<Book> books = loadBooksOf(owner);
        int idx = atoi(H->form_value(body, "idx"));

        if (act == "add") {
            Book b;
            b.title = clean(H->form_value(body, "title"));
            b.author = clean(H->form_value(body, "author"));
            b.total = H->form_value(body, "total");
            b.read = "0"; b.status = "0";
            b.note = clean(H->form_value(body, "note"));
            b.pid = clean(H->form_value(body, "pid"));
            b.drive = clean(H->form_value(body, "drive"));
            b.time = nowStr();
            if (b.total.empty()) b.total = "0";
            if (!b.title.empty()) {
                books.push_back(b);
                saveBooksOf(uid(), books);
                touchOwner(uid());
                H->emit("bookshelf.book_added", ("{\"user\":\"" + jesc(uname()) + "\",\"title\":\"" + jesc(b.title) + "\"}").c_str());
                flash = "已加入书架：" + b.title;
            }
        } else if (act == "progress" && owner == uid() && idx >= 0 && idx < (int)books.size()) {
            std::string r = H->form_value(body, "read");
            books[idx].read = r.empty() ? "0" : r;
            int total = atoi(books[idx].total.c_str()), rd = atoi(books[idx].read.c_str());
            if (total > 0 && rd >= total) { books[idx].status = "1"; books[idx].read = books[idx].total; }
            saveBooksOf(owner, books);
            flash = "进度已更新";
        } else if (act == "finish" && owner == uid() && idx >= 0 && idx < (int)books.size()) {
            books[idx].status = "1";
            books[idx].read = books[idx].total;
            saveBooksOf(owner, books);
            H->emit("bookshelf.book_finished", ("{\"user\":\"" + jesc(uname()) + "\",\"title\":\"" + jesc(books[idx].title) + "\"}").c_str());
            H->coins_add(3, "读完一本书");
            flash = "已读完《" + books[idx].title + "》，奖励 3 金币";
        } else if (act == "delete" && owner == uid() && idx >= 0 && idx < (int)books.size()) {
            books.erase(books.begin() + idx);
            saveBooksOf(owner, books);
            flash = "已移出书架";
        } else if (act == "comment" && !owner.empty() && idx >= 0 && idx < (int)books.size()) {
            std::string text = clean(H->form_value(body, "text"), 200);
            if (!text.empty()) {
                std::string k = "cmt:" + owner + ":" + std::to_string(idx);
                std::string cur = kvGet(k);
                cur += uid() + "|" + text + "|" + nowStr() + "\n";
                // 只保留最近 30 条
                std::vector<std::string> ls = sp(cur, '\n'), keep;
                for (size_t i = 0; i < ls.size(); i++) if (!ls[i].empty()) keep.push_back(ls[i]);
                while (keep.size() > 30) keep.erase(keep.begin());
                std::string all; for (size_t i = 0; i < keep.size(); i++) all += keep[i] + "\n";
                kvSet(k, all);
                if (owner != uid())
                    ntf(owner.c_str(), uname() + " 在你书架的《" + books[idx].title + "》下留言：" + text,
                              "/plugin/bookshelf?u=" + owner);
                flash = "留言已发布";
            }
        } else if (act == "recommend" && idx >= 0 && idx < (int)books.size()) {
            std::string to = clean(H->form_value(body, "to"), 40);
            // 支持按用户名推荐：遍历用户列表匹配
            std::string targetId;
            const char* uj = H->users_json();
            if (uj && !to.empty()) {
                std::string s = uj; size_t p = 0;
                while ((p = s.find("\"id\":\"", p)) != std::string::npos) {
                    size_t e1 = s.find('"', p + 6);
                    std::string id = s.substr(p + 6, e1 - p - 6);
                    size_t np = s.find("\"name\":\"", e1);
                    std::string nm;
                    if (np != std::string::npos) { size_t e2 = s.find('"', np + 8); nm = s.substr(np + 8, e2 - np - 8); }
                    if (nm == to) { targetId = id; break; }
                    p = e1;
                }
            }
            if (targetId.empty()) flash = "没有找到用户：" + to;
            else {
                ntf(targetId.c_str(), uname() + " 向你推荐了《" + books[idx].title + "》",
                          "/plugin/bookshelf?u=" + uid());
                flash = "已推荐给 " + to;
            }
        }
    }

    if (!visit.empty() && visit != uid()) {
        std::string h = kStyle;
        h += "<div class='card'><h3 style='margin-top:0;'>📚 " + esc(nameOf(visit)) + " 的书架</h3>"
             "<div class='card-meta'><a href='/plugin/bookshelf'>← 返回我的书架</a></div></div>";
        if (!flash.empty()) h += "<div class='alert alert-success'>" + esc(flash) + "</div>";
        h += renderShelf(visit, false);
        return out(h, ct);
    }
    return out(pageMy(flash), ct);
}

OI_PLUGIN_EXPORT void OI_PLUGIN_CALL oi_plugin_free(char* p) { if (p) free(p); }
OI_PLUGIN_EXPORT void OI_PLUGIN_CALL oi_plugin_shutdown(void) { H = nullptr; }
