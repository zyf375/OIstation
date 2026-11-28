// ============================================================
// 插件：五子棋（人与人）
// 房间 / 挑战 / 站内通知 / 轮询同步 / 跨插件联动（对手书架）
// ============================================================
#include "../include/plugin_api.h"
#include <string>
#include <vector>
#include <cstdlib>
#include <cstring>
#include <cstdio>

static OIPluginHost* H = nullptr;
static const int N = 15;

static std::string esc(const std::string& s) { return H->html_escape(s.c_str()); }
static std::string kvGet(const std::string& k) { return H->kv_get(k.c_str()); }
static void kvSet(const std::string& k, const std::string& v) { H->kv_set(k.c_str(), v.c_str()); }
static void kvDel(const std::string& k) { H->kv_del(k.c_str()); }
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
        else if (c == '\n') o += "\\n";
        else if (c == '\r') o += "\\r";
        else if ((unsigned char)c < 0x20) o += ' ';
        else o += c;
    }
    return o;
}

static std::vector<std::string> sp(const std::string& s, char sep) {
    std::vector<std::string> out; std::string cur;
    for (size_t i = 0; i < s.size(); i++) { if (s[i] == sep) { out.push_back(cur); cur.clear(); } else cur += s[i]; }
    out.push_back(cur); return out;
}

// ---------------- 房间 ----------------
struct Room {
    std::string id, host, guest, turn, status, board, hist, winner, updated, lastBy;
};

static std::string rkey(const std::string& id) { return "room:" + id; }

static Room loadRoom(const std::string& id) {
    Room r;
    std::string raw = kvGet(rkey(id));
    std::vector<std::string> f = sp(raw, '|');
    if (f.size() >= 10) {
        r.id = f[0]; r.host = f[1]; r.guest = f[2]; r.turn = f[3]; r.status = f[4];
        r.board = f[5]; r.hist = f[6]; r.winner = f[7]; r.updated = f[8]; r.lastBy = f[9];
    }
    if ((int)r.board.size() != N * N) r.board.assign(N * N, '.');
    return r;
}

static void saveRoom(const Room& r) {
    std::string v = r.id + "|" + r.host + "|" + r.guest + "|" + r.turn + "|" + r.status + "|" +
                    r.board + "|" + r.hist + "|" + r.winner + "|" + r.updated + "|" + r.lastBy;
    kvSet(rkey(r.id), v);
}

static std::vector<std::string> roomList() {
    std::vector<std::string> out;
    std::vector<std::string> lines = sp(kvGet("rooms"), '\n');
    for (size_t i = 0; i < lines.size(); i++) if (!lines[i].empty()) out.push_back(lines[i]);
    return out;
}

static void addRoomToList(const std::string& id) {
    std::vector<std::string> l = roomList();
    for (size_t i = 0; i < l.size(); i++) if (l[i] == id) return;
    l.push_back(id);
    while (l.size() > 60) l.erase(l.begin());
    std::string s;
    for (size_t i = 0; i < l.size(); i++) s += l[i] + "\n";
    kvSet("rooms", s);
}

static void removeRoomFromList(const std::string& id) {
    std::vector<std::string> l = roomList(), keep;
    for (size_t i = 0; i < l.size(); i++) if (l[i] != id) keep.push_back(l[i]);
    std::string s;
    for (size_t i = 0; i < keep.size(); i++) s += keep[i] + "\n";
    kvSet("rooms", s);
}

static std::string newRoomId() {
    char buf[32];
    snprintf(buf, sizeof(buf), "g%llx%03d", (unsigned long long)H->now(), (int)(rand() % 1000));
    return buf;
}

static std::string myRoomKey() { return "myroom:" + uid(); }

// ---------------- 规则 ----------------
static bool inb(int x, int y) { return x >= 0 && x < N && y >= 0 && y < N; }
static char at(const Room& r, int x, int y) { return inb(x, y) ? r.board[y * N + x] : '#'; }

static bool isWin(const Room& r, int x, int y, char who) {
    const int dx[4] = {1, 0, 1, 1}, dy[4] = {0, 1, 1, -1};
    for (int d = 0; d < 4; d++) {
        int cnt = 1;
        for (int s = -1; s <= 1; s += 2)
            for (int k = 1; k < 5; k++) {
                if (at(r, x + dx[d] * k * s, y + dy[d] * k * s) == who) cnt++;
                else break;
            }
        if (cnt >= 5) return true;
    }
    return false;
}

// ---------------- 结算 ----------------
static void bumpStats(const std::string& who, int result) { // 1 胜 2 负 3 平
    std::string st = kvGet("stats:" + who);
    int w = 0, l = 0, d = 0;
    if (!st.empty()) sscanf(st.c_str(), "%d,%d,%d", &w, &l, &d);
    if (result == 1) w++; else if (result == 2) l++; else d++;
    kvSet("stats:" + who, std::to_string(w) + "," + std::to_string(l) + "," + std::to_string(d));
}

static void finishGame(Room& r, const std::string& winnerId, const std::string& reason) {
    r.status = "2";
    r.winner = winnerId;
    r.updated = std::to_string(H->now());
    saveRoom(r);
    removeRoomFromList(r.id);
    kvDel("myroom:" + r.host);
    if (!r.guest.empty()) kvDel("myroom:" + r.guest);

    if (!winnerId.empty()) {
        std::string loser = (winnerId == r.host) ? r.guest : r.host;
        bumpStats(winnerId, 1);
        H->coins_add_to(winnerId.c_str(), 10, "五子棋获胜");
        if (!loser.empty()) {
            bumpStats(loser, 2);
            H->coins_add_to(loser.c_str(), 2, "五子棋参与");
        }
    } else {
        if (!r.host.empty()) { bumpStats(r.host, 3); H->coins_add_to(r.host.c_str(), 4, "五子棋平局"); }
        if (!r.guest.empty()) { bumpStats(r.guest, 3); H->coins_add_to(r.guest.c_str(), 4, "五子棋平局"); }
    }

    std::string hn = nameOf(r.host), gn = nameOf(r.guest);
    std::string winnerName = winnerId.empty() ? std::string("无（平局）") : nameOf(winnerId);
    std::string msg = reason + "：" + hn + " vs " + gn + "，胜者 " + winnerName;
    H->emit("gomoku.finished", ("{\"host\":\"" + jesc(hn) + "\",\"guest\":\"" + jesc(gn) +
        "\",\"winner\":\"" + jesc(winnerId.empty() ? std::string("-") : winnerName) + "\"}").c_str());
    if (!r.guest.empty())
        ntf(r.guest.c_str(), msg + "。", "/plugin/gomoku?room=" + r.id);
    ntf(r.host.c_str(), msg + "。", "/plugin/gomoku?room=" + r.id);
}

// ---------------- 页面 ----------------
static std::string lobbyPage() {
    std::string me = uid();
    std::string h;
    h += "<style>"
         ".gx-grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(230px,1fr));gap:10px}"
         ".gx-card{border:1px solid var(--border-soft);border-radius:12px;padding:12px 14px;background:var(--surface)}"
         ".gx-name{font-weight:700;color:var(--text-strong)}"
         ".gx-sub{font-size:12px;color:var(--muted);margin-top:3px}"
         "</style>";

    h += "<div class='card'><h3 style='margin-top:0;'>⚫ 五子棋 · 对战大厅</h3>"
         "<div class='card-meta'>人人对战：创建房间等对手，或直接挑战某人（对方会收到站内信）。"
         "五连即胜，胜者 +10 金币。</div>"
         "<div style='display:flex;gap:8px;flex-wrap:wrap;margin-top:10px;'>"
         "<form method='POST' action='/plugin/gomoku'><input type='hidden' name='action' value='create'/>"
         "<button class='btn' type='submit'>＋ 创建房间</button></form>"
         "<form method='POST' action='/plugin/gomoku'><input type='hidden' name='action' value='quick'/>"
         "<button class='btn btn-outline' type='submit'>⚡ 快速匹配</button></form>"
         "</div></div>";

    // 我的对局
    std::string myRoom = kvGet(myRoomKey());
    if (!myRoom.empty()) {
        Room r = loadRoom(myRoom);
        if (r.id == myRoom && r.status != "2") {
            h += "<div class='alert alert-info'>你有一局正在进行：<a href='/plugin/gomoku?room=" + esc(r.id) +
                 "'>进入对局</a></div>";
        } else {
            kvDel(myRoomKey());
        }
    }

    // 等待中的房间
    std::vector<std::string> list = roomList();
    std::string rooms;
    int waiting = 0;
    for (size_t i = 0; i < list.size(); i++) {
        Room r = loadRoom(list[i]);
        if (r.id.empty() || r.status != "0") continue;
        if (r.host == me) continue;
        waiting++;
        rooms += "<div class='gx-card'><div class='gx-name'>" + esc(nameOf(r.host)) + " 的房间</div>"
                 "<div class='gx-sub'>创建于 " + std::to_string(H->now() - atoll(r.updated.c_str())) + " 秒前</div>"
                 "<form method='POST' action='/plugin/gomoku' style='margin-top:8px;'>"
                 "<input type='hidden' name='action' value='join'/><input type='hidden' name='room' value='" + esc(r.id) + "'/>"
                 "<button class='btn btn-sm' type='submit'>加入对局</button></form></div>";
    }
    h += "<div class='card'><h4 style='margin-top:0;'>等待中的房间（" + std::to_string(waiting) + "）</h4>";
    h += waiting ? ("<div class='gx-grid'>" + rooms + "</div>")
                 : "<div class='empty-state'>暂时没有等待中的房间，创建一局等人来吧。</div>";
    h += "</div>";

    // 在线用户 → 挑战
    const char* uj = H->users_json();
    std::string users;
    int shown = 0;
    if (uj) {
        // 极简解析：{"id":"..","name":"..","rating":".."}
        std::string s = uj;
        size_t p = 0;
        while ((p = s.find("\"id\":\"", p)) != std::string::npos && shown < 60) {
            size_t e1 = s.find('"', p + 6);
            std::string id = s.substr(p + 6, e1 - p - 6);
            size_t np = s.find("\"name\":\"", e1);
            std::string nm;
            if (np != std::string::npos) {
                size_t e2 = s.find('"', np + 8);
                nm = s.substr(np + 8, e2 - np - 8);
            }
            size_t rp = s.find("\"rating\":\"", e1);
            std::string rt;
            if (rp != std::string::npos) {
                size_t e3 = s.find('"', rp + 10);
                rt = s.substr(rp + 10, e3 - rp - 10);
            }
            p = e1;
            if (id == me) continue;
            shown++;
            users += "<div class='gx-card' style='display:flex;align-items:center;gap:8px;'>"
                     "<div style='flex:1;'><div class='gx-name'>" + esc(nm) + "</div>"
                     "<div class='gx-sub'>积分 " + esc(rt) + "</div></div>"
                     "<form method='POST' action='/plugin/gomoku'>"
                     "<input type='hidden' name='action' value='invite'/><input type='hidden' name='target' value='" + esc(id) + "'/>"
                     "<button class='btn btn-sm' type='submit'>挑战</button></form></div>";
        }
    }
    h += "<div class='card'><h4 style='margin-top:0;'>挑战某人</h4><div class='gx-grid'>" +
         (users.empty() ? std::string("<div class='empty-state'>没有其他用户</div>") : users) + "</div></div>";
    return h;
}

static std::string gamePage(const std::string& roomId, const std::string& flash) {
    Room r = loadRoom(roomId);
    if (r.id != roomId) return "<div class='alert alert-error'>对局不存在或已结束。</div><a class='btn' href='/plugin/gomoku'>返回大厅</a>";
    std::string me = uid();
    bool isHost = (me == r.host), isGuest = (me == r.guest);
    if (!isHost && !isGuest) return "<div class='alert alert-warning'>这是别人的对局，不能参与。</div><a class='btn' href='/plugin/gomoku'>返回大厅</a>";

    std::string h;
    h += "<style>"
         ".gm-board{display:grid;grid-template-columns:repeat(15,30px);background:#e8be7f;padding:6px;border-radius:10px}"
         ".gm-cell{width:30px;height:30px;display:flex;align-items:center;justify-content:center;position:relative;cursor:pointer}"
         ".gm-cell::before{content:'';position:absolute;inset:0;border-right:1px solid rgba(90,60,20,.35);border-bottom:1px solid rgba(90,60,20,.35)}"
         ".gm-stone{width:22px;height:22px;border-radius:50%;position:relative;z-index:1;box-shadow:0 1px 2px rgba(0,0,0,.35)}"
         ".gm-b{background:radial-gradient(circle at 35% 30%,#666,#111)}"
         ".gm-w{background:radial-gradient(circle at 35% 30%,#fff,#ccc)}"
         "</style>";
    h += "<div class='card'><h3 style='margin-top:0;'>⚫ 五子棋 · 对局</h3>"
         "<div class='card-meta'>黑（房主）<b>" + esc(nameOf(r.host)) + "</b> vs 白 <b>" + esc(nameOf(r.guest)) +
         "</b> · 房间 " + esc(r.id) + "</div>";
    if (!flash.empty()) h += "<div class='alert alert-success' style='margin-top:8px;'>" + esc(flash) + "</div>";
    h += "<div id='gmStatus' class='alert alert-info' style='margin-top:8px;'>加载中…</div></div>";

    h += "<div class='card' style='padding:12px;'><div class='gm-board' id='gmBoard'>";
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++) {
            char c = at(r, x, y);
            h += "<div class='gm-cell' data-x='" + std::to_string(x) + "' data-y='" + std::to_string(y) + "'>";
            if (c == '1') h += "<span class='gm-stone gm-b'></span>";
            else if (c == '2') h += "<span class='gm-stone gm-w'></span>";
            h += "</div>";
        }
    h += "</div>";
    h += "<div style='display:flex;gap:8px;flex-wrap:wrap;margin-top:12px;'>"
         "<button class='btn btn-sm btn-danger' onclick='gmResign()'>认输</button>"
         "<a class='btn btn-sm btn-outline' href='/plugin/gomoku'>返回大厅</a>"
         "<span id='gmOpp' class='card-meta' style='margin:0;align-self:center;'></span></div>";

    h += "<script>(function(){var ROOM='" + jesc(roomId) + "';var MYTURN=false;var CUR='" + (isHost ? "1" : "2") + "';"
         "function post(o){var b=Object.keys(o).map(function(k){return encodeURIComponent(k)+'='+encodeURIComponent(o[k]);}).join('&');"
         "fetch('/plugin/gomoku',{method:'POST',credentials:'same-origin',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:b})"
         ".then(function(r){return r.json();}).then(function(j){if(j&&j.ok===false)alert(j.msg||'操作失败');refresh();});}"
         "window.gmMove=function(x,y){if(!MYTURN){alert('还没轮到你');return;}post({action:'move',room:ROOM,x:x,y:y});};"
         "window.gmResign=function(){if(confirm('确定认输？'))post({action:'resign',room:ROOM});};"
         "document.querySelectorAll('.gm-cell').forEach(function(c){c.onclick=function(){window.gmMove(c.dataset.x,c.dataset.y);};});"
         "function paint(b){var cells=document.querySelectorAll('.gm-cell');for(var i=0;i<cells.length;i++){var ch=b.charAt(i);"
         "if(ch==='1')cells[i].innerHTML=\"<span class='gm-stone gm-b'></span>\";"
         "else if(ch==='2')cells[i].innerHTML=\"<span class='gm-stone gm-w'></span>\";else cells[i].innerHTML='';}}"
         "function refresh(){fetch('/plugin/gomoku/state?room='+ROOM,{credentials:'same-origin'}).then(function(r){return r.json();})"
         ".then(function(j){if(!j||!j.board)return;paint(j.board);var s=document.getElementById('gmStatus');"
         "MYTURN=(j.status==='1'&&j.turn===CUR);"
         "if(j.status==='0')s.textContent='等待对手加入… 把这个链接发给朋友：'+location.href;"
         "else if(j.status==='2')s.textContent='对局结束：'+(j.winnerName?('胜者 '+j.winnerName):'平局');"
         "else s.textContent=(MYTURN?'轮到你落子':'等待对方落子')+'　（你执'+(CUR==='1'?'黑':'白')+'）';"
         "var o=document.getElementById('gmOpp');if(o)o.textContent=j.oppBook?('对手最近在读：'+j.oppBook):'';"
         "});}"
         "refresh();setInterval(refresh,2500);})();</script>";
    h += "</div>";
    return h;
}

// ---------------- 结算与操作 ----------------
static std::string actionCreate(const std::string& target) {
    Room r;
    r.id = newRoomId();
    r.host = uid();
    r.guest = target;                 // 直接挑战时预填对手
    r.turn = "1";
    r.status = target.empty() ? "0" : "1";
    r.board.assign(N * N, '.');
    r.updated = std::to_string(H->now());
    saveRoom(r);
    addRoomToList(r.id);
    kvSet(myRoomKey(), r.id);
    if (!target.empty()) {
        kvSet("myroom:" + target, r.id);
        ntf(target.c_str(), nameOf(uid()) + " 邀请你下五子棋，点击打开对局。",
                  "/plugin/gomoku?room=" + r.id);
    }
    return r.id;
}

static std::string jsonState(const char* query) {
    std::string q = query ? query : "";
    size_t p = q.find("room=");
    std::string id = (p == std::string::npos) ? "" : q.substr(p + 5);
    size_t amp = id.find('&');
    if (amp != std::string::npos) id = id.substr(0, amp);
    Room r = loadRoom(id);
    if (r.id.empty()) return "{\"error\":\"notfound\"}";
    std::string me = uid();
    std::string oppId = (me == r.host) ? r.guest : r.host;
    std::string oppBook;
    if (!oppId.empty()) {
        std::string shelf = H->kv_get_other("bookshelf", ("books:" + oppId).c_str());
        if (!shelf.empty()) {
            size_t nl = shelf.find('\n');
            std::string first = shelf.substr(0, nl == std::string::npos ? shelf.size() : nl);
            size_t bar = first.find('|');
            oppBook = (bar == std::string::npos) ? first : first.substr(0, bar);
        }
    }
    std::string winnerName;
    if (r.status == "2" && !r.winner.empty()) winnerName = nameOf(r.winner);
    char buf[128];
    snprintf(buf, sizeof(buf), "{\"status\":\"%s\",\"turn\":\"%s\",\"winner\":\"%s\",\"winnerName\":\"%s\",\"oppBook\":\"%s\",\"board\":\"",
             r.status.c_str(), r.turn.c_str(), jesc(r.winner).c_str(), jesc(winnerName).c_str(), jesc(oppBook).c_str());
    return std::string(buf) + r.board + "\"}";
}

OI_PLUGIN_EXPORT int OI_PLUGIN_CALL oi_plugin_abi(void) { return OI_PLUGIN_ABI; }
OI_PLUGIN_EXPORT int OI_PLUGIN_CALL oi_plugin_init(OIPluginHost* host) {
    if (!host || host->abi != OI_PLUGIN_ABI) return -1;
    H = host;
    H->log("gomoku(pvp) plugin ready");
    return 0;
}

static char* out(const std::string& s, const char** ct, const char* type = "text/html; charset=utf-8") {
    *ct = type;
    char* p = (char*)malloc(s.size() + 1);
    if (!p) return nullptr;
    memcpy(p, s.data(), s.size());
    p[s.size()] = 0;
    return p;
}

OI_PLUGIN_EXPORT char* OI_PLUGIN_CALL oi_plugin_handle(const char* method, const char* sub,
                                                       const char* query, const char* body,
                                                       const char** ct) {
    if (!H) return nullptr;
    if (uid().empty()) return out("<div class='alert alert-warning'>请先登录。</div>", ct);

    std::string m = method ? method : "GET";
    std::string s = sub ? sub : "";
    std::string q = query ? query : "";

    if (s == "state") return out(jsonState(query), ct, "application/json; charset=utf-8");

    std::string roomId;
    size_t rp = q.find("room=");
    if (rp != std::string::npos) {
        roomId = q.substr(rp + 5);
        size_t amp = roomId.find('&');
        if (amp != std::string::npos) roomId = roomId.substr(0, amp);
    }

    if (m == "POST") {
        std::string act = H->form_value(body, "action");
        std::string rid = H->form_value(body, "room");
        if (act == "create") {
            std::string id = actionCreate("");
            return out("<script>location.href='/plugin/gomoku?room=" + id + "'</script>", ct);
        }
        if (act == "invite") {
            std::string target = H->form_value(body, "target");
            if (target.empty() || target == uid()) return out("{\"ok\":false,\"msg\":\"对手无效\"}", ct, "application/json; charset=utf-8");
            std::string id = actionCreate(target);
            return out("<script>location.href='/plugin/gomoku?room=" + id + "'</script>", ct);
        }
        if (act == "quick") {
            // 找一个等待中的房间加入，没有就自己开一个
            std::vector<std::string> list = roomList();
            for (size_t i = 0; i < list.size(); i++) {
                Room r = loadRoom(list[i]);
                if (r.status == "0" && r.host != uid() && r.guest.empty()) {
                    r.guest = uid(); r.status = "1"; r.updated = std::to_string(H->now());
                    saveRoom(r);
                    kvSet(myRoomKey(), r.id);
                    ntf(r.host.c_str(), nameOf(uid()) + " 加入了你的五子棋房间。", "/plugin/gomoku?room=" + r.id);
                    return out("<script>location.href='/plugin/gomoku?room=" + r.id + "'</script>", ct);
                }
            }
            std::string id = actionCreate("");
            return out("<script>location.href='/plugin/gomoku?room=" + id + "'</script>", ct);
        }
        if (rid.empty()) rid = kvGet(myRoomKey());
        Room r = loadRoom(rid);
        if (r.id.empty()) return out("{\"ok\":false,\"msg\":\"房间不存在\"}", ct, "application/json; charset=utf-8");

        if (act == "join") {
            if (r.status != "0") return out("{\"ok\":false,\"msg\":\"房间已开始或已结束\"}", ct, "application/json; charset=utf-8");
            if (r.host == uid()) return out("{\"ok\":false,\"msg\":\"这是你自己的房间\"}", ct, "application/json; charset=utf-8");
            r.guest = uid(); r.status = "1"; r.updated = std::to_string(H->now());
            saveRoom(r);
            kvSet(myRoomKey(), r.id);
            ntf(r.host.c_str(), nameOf(uid()) + " 加入了你的五子棋房间。", "/plugin/gomoku?room=" + r.id);
            return out("{\"ok\":true}", ct, "application/json; charset=utf-8");
        }
        if (act == "move") {
            if (r.status != "1") return out("{\"ok\":false,\"msg\":\"对局未开始或已结束\"}", ct, "application/json; charset=utf-8");
            bool isHost = (uid() == r.host);
            if ((isHost && r.turn != "1") || (!isHost && r.turn != "2"))
                return out("{\"ok\":false,\"msg\":\"还没轮到你\"}", ct, "application/json; charset=utf-8");
            int x = atoi(H->form_value(body, "x")), y = atoi(H->form_value(body, "y"));
            if (!inb(x, y) || r.board[y * N + x] != '.')
                return out("{\"ok\":false,\"msg\":\"这里不能落子\"}", ct, "application/json; charset=utf-8");
            char me = isHost ? '1' : '2';
            r.board[y * N + x] = me;
            r.hist += (r.hist.empty() ? "" : ";") + std::to_string(x) + "," + std::to_string(y);
            r.lastBy = uid();
            r.updated = std::to_string(H->now());
            if (isWin(r, x, y, me)) {
                Room keep = r;
                finishGame(r, uid(), "五子棋");
                (void)keep;
                return out("{\"ok\":true,\"win\":true}", ct, "application/json; charset=utf-8");
            }
            r.turn = (r.turn == "1") ? "2" : "1";
            saveRoom(r);
            return out("{\"ok\":true}", ct, "application/json; charset=utf-8");
        }
        if (act == "resign") {
            if (r.status == "1") {
                std::string winner = (uid() == r.host) ? r.guest : r.host;
                finishGame(r, winner, "对手认输");
            }
            return out("{\"ok\":true}", ct, "application/json; charset=utf-8");
        }
    }

    std::string flash;
    size_t mp = q.find("room=");
    if (mp != std::string::npos) return out(gamePage(roomId, flash), ct);
    return out(lobbyPage(), ct);
}

OI_PLUGIN_EXPORT void OI_PLUGIN_CALL oi_plugin_free(char* p) { if (p) free(p); }
OI_PLUGIN_EXPORT void OI_PLUGIN_CALL oi_plugin_shutdown(void) { H = nullptr; }
