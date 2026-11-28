// ============================================================
// 插件：围棋（人与人，9×9）
// 房间 / 挑战 / 站内通知 / 轮询同步 / 提子·打劫·数目
// ============================================================
#include "../include/plugin_api.h"
#include <string>
#include <vector>
#include <cstdlib>
#include <cstring>
#include <cstdio>

static OIPluginHost* H = nullptr;
static const int W = 9;

static std::string esc(const std::string& s) { return H->html_escape(s.c_str()); }
static std::string kvGet(const std::string& k) { return H->kv_get(k.c_str()); }
static void kvSet(const std::string& k, const std::string& v) { H->kv_set(k.c_str(), v.c_str()); }
static void kvDel(const std::string& k) { H->kv_del(k.c_str()); }
static std::string uid() { return H->user_id(); }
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
    std::string id, host, guest, turn, status, board, hist, prev, passes, winner, updated;
};

static Room loadRoom(const std::string& id) {
    Room r;
    std::vector<std::string> f = sp(kvGet("goroom:" + id), '|');
    if (f.size() >= 11) {
        r.id = f[0]; r.host = f[1]; r.guest = f[2]; r.turn = f[3]; r.status = f[4];
        r.board = f[5]; r.hist = f[6]; r.prev = f[7]; r.passes = f[8]; r.winner = f[9]; r.updated = f[10];
    }
    if ((int)r.board.size() != W * W) r.board.assign(W * W, '.');
    return r;
}
static void saveRoom(const Room& r) {
    kvSet("goroom:" + r.id, r.id + "|" + r.host + "|" + r.guest + "|" + r.turn + "|" + r.status + "|" +
          r.board + "|" + r.hist + "|" + r.prev + "|" + r.passes + "|" + r.winner + "|" + r.updated);
}
static std::vector<std::string> roomList() {
    std::vector<std::string> out, lines = sp(kvGet("gorooms"), '\n');
    for (size_t i = 0; i < lines.size(); i++) if (!lines[i].empty()) out.push_back(lines[i]);
    return out;
}
static void addRoomToList(const std::string& id) {
    std::vector<std::string> l = roomList();
    for (size_t i = 0; i < l.size(); i++) if (l[i] == id) return;
    l.push_back(id);
    while (l.size() > 60) l.erase(l.begin());
    std::string s; for (size_t i = 0; i < l.size(); i++) s += l[i] + "\n";
    kvSet("gorooms", s);
}
static void removeRoomFromList(const std::string& id) {
    std::vector<std::string> l = roomList(), keep;
    for (size_t i = 0; i < l.size(); i++) if (l[i] != id) keep.push_back(l[i]);
    std::string s; for (size_t i = 0; i < keep.size(); i++) s += keep[i] + "\n";
    kvSet("gorooms", s);
}
static std::string newRoomId() {
    char buf[32];
    snprintf(buf, sizeof(buf), "w%llx%03d", (unsigned long long)H->now(), (int)(rand() % 1000));
    return buf;
}
static std::string myRoomKey() { return "gomyroom:" + uid(); }

// ---------------- 规则 ----------------
static bool inb(int x, int y) { return x >= 0 && x < W && y >= 0 && y < W; }
static char at(const Room& r, int x, int y) { return inb(x, y) ? r.board[y * W + x] : '#'; }

static int collect(const std::string& b, int x, int y, std::vector<int>& stones, char* visited) {
    char who = b[y * W + x];
    std::vector<int> stack; stack.push_back(y * W + x);
    visited[y * W + x] = 1;
    int libs = 0;
    const int dx[4] = {1, -1, 0, 0}, dy[4] = {0, 0, 1, -1};
    while (!stack.empty()) {
        int idx = stack.back(); stack.pop_back();
        stones.push_back(idx);
        int cx = idx % W, cy = idx / W;
        for (int d = 0; d < 4; d++) {
            int nx = cx + dx[d], ny = cy + dy[d];
            if (!inb(nx, ny)) continue;
            int ni = ny * W + nx;
            char c = b[ni];
            if (c == '.') libs++;
            else if (c == who && !visited[ni]) { visited[ni] = 1; stack.push_back(ni); }
        }
    }
    return libs;
}

static bool tryPlay(const Room& r, int x, int y, char me, std::string& nb, int& captured, std::string& err) {
    if (!inb(x, y)) { err = "坐标越界"; return false; }
    if (r.board[y * W + x] != '.') { err = "这里已经有子了"; return false; }
    char op = (me == '1') ? '2' : '1';
    nb = r.board;
    nb[y * W + x] = me;
    captured = 0;
    const int dx[4] = {1, -1, 0, 0}, dy[4] = {0, 0, 1, -1};
    for (int d = 0; d < 4; d++) {
        int nx = x + dx[d], ny = y + dy[d];
        if (!inb(nx, ny) || nb[ny * W + nx] != op) continue;
        std::vector<int> stones; std::vector<char> vis(W * W, 0);
        if (collect(nb, nx, ny, stones, vis.data()) == 0)
            for (size_t i = 0; i < stones.size(); i++) { nb[stones[i]] = '.'; captured++; }
    }
    {
        std::vector<int> stones; std::vector<char> vis(W * W, 0);
        if (collect(nb, x, y, stones, vis.data()) == 0) { err = "不能自杀（这块棋没有气）"; return false; }
    }
    if (captured == 1 && r.prev.size() == (size_t)(W * W) && nb == r.prev) {
        err = "打劫：不能立即回提";
        return false;
    }
    return true;
}

static void scoreBoard(Room& r, int& b, int& w) {
    b = w = 0;
    for (int i = 0; i < W * W; i++) { if (r.board[i] == '1') b++; else if (r.board[i] == '2') w++; }
    std::vector<char> visited(W * W, 0);
    const int dx[4] = {1, -1, 0, 0}, dy[4] = {0, 0, 1, -1};
    for (int i = 0; i < W * W; i++) {
        if (r.board[i] != '.' || visited[i]) continue;
        std::vector<int> stack; stack.push_back(i); visited[i] = 1;
        int region = 0, touchB = 0, touchW = 0;
        while (!stack.empty()) {
            int idx = stack.back(); stack.pop_back(); region++;
            int cx = idx % W, cy = idx / W;
            for (int d = 0; d < 4; d++) {
                int nx = cx + dx[d], ny = cy + dy[d];
                if (!inb(nx, ny)) continue;
                int ni = ny * W + nx;
                if (r.board[ni] == '.') { if (!visited[ni]) { visited[ni] = 1; stack.push_back(ni); } }
                else if (r.board[ni] == '1') touchB = 1;
                else touchW = 1;
            }
        }
        if (touchB && !touchW) b += region;
        else if (touchW && !touchB) w += region;
    }
}

static void bumpStats(const std::string& who, int result) {
    std::string st = kvGet("gostats:" + who);
    int w = 0, l = 0, d = 0;
    if (!st.empty()) sscanf(st.c_str(), "%d,%d,%d", &w, &l, &d);
    if (result == 1) w++; else if (result == 2) l++; else d++;
    kvSet("gostats:" + who, std::to_string(w) + "," + std::to_string(l) + "," + std::to_string(d));
}

static void finishGame(Room& r, const std::string& winnerId, const std::string& reason, int bs, int ws) {
    r.status = "2";
    r.winner = winnerId;
    r.updated = std::to_string(H->now());
    saveRoom(r);
    removeRoomFromList(r.id);
    kvDel("gomyroom:" + r.host);
    if (!r.guest.empty()) kvDel("gomyroom:" + r.guest);

    if (!winnerId.empty()) {
        std::string loser = (winnerId == r.host) ? r.guest : r.host;
        bumpStats(winnerId, 1);
        H->coins_add_to(winnerId.c_str(), 8, "围棋获胜");
        if (!loser.empty()) { bumpStats(loser, 2); H->coins_add_to(loser.c_str(), 3, "围棋参与"); }
    } else {
        if (!r.host.empty()) { bumpStats(r.host, 3); H->coins_add_to(r.host.c_str(), 4, "围棋和棋"); }
        if (!r.guest.empty()) { bumpStats(r.guest, 3); H->coins_add_to(r.guest.c_str(), 4, "围棋和棋"); }
    }

    std::string hn = nameOf(r.host), gn = nameOf(r.guest);
    std::string winnerName = winnerId.empty() ? std::string("和棋") : nameOf(winnerId);
    std::string msg = reason + "：" + hn + " vs " + gn + "，结果 " + winnerName +
                      "（黑 " + std::to_string(bs) + " : 白 " + std::to_string(ws) + "）";
    H->emit("go.finished", ("{\"host\":\"" + jesc(hn) + "\",\"guest\":\"" + jesc(gn) +
        "\",\"winner\":\"" + jesc(winnerId.empty() ? std::string("-") : winnerName) + "\"}").c_str());
    ntf(r.host.c_str(), msg + "。", "/plugin/go?room=" + r.id);
    if (!r.guest.empty()) ntf(r.guest.c_str(), msg + "。", "/plugin/go?room=" + r.id);
}

// ---------------- 页面 ----------------
static std::string lobbyPage() {
    std::string me = uid();
    std::string h;
    h += "<style>"
         ".gx-grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(230px,1fr));gap:10px}"
         ".gx-card{border:1px solid var(--border-soft);border-radius:12px;padding:12px 14px;background:var(--surface)}"
         ".gx-name{font-weight:700;color:var(--text-strong)}.gx-sub{font-size:12px;color:var(--muted);margin-top:3px}"
         "</style>";
    h += "<div class='card'><h3 style='margin-top:0;'>⚪ 围棋 · 对战大厅</h3>"
         "<div class='card-meta'>9×9 人人对战。提子 / 禁自杀 / 打劫 / 停一手，双方连续停一手自动数目。"
         "胜方 +8 金币、负方 +3。</div>"
         "<div style='display:flex;gap:8px;flex-wrap:wrap;margin-top:10px;'>"
         "<form method='POST' action='/plugin/go'><input type='hidden' name='action' value='create'/>"
         "<button class='btn' type='submit'>＋ 创建房间</button></form>"
         "<form method='POST' action='/plugin/go'><input type='hidden' name='action' value='quick'/>"
         "<button class='btn btn-outline' type='submit'>⚡ 快速匹配</button></form></div></div>";

    std::string myRoom = kvGet(myRoomKey());
    if (!myRoom.empty()) {
        Room r = loadRoom(myRoom);
        if (r.id == myRoom && r.status != "2")
            h += "<div class='alert alert-info'>你有一局正在进行：<a href='/plugin/go?room=" + esc(r.id) + "'>进入对局</a></div>";
        else kvDel(myRoomKey());
    }

    std::vector<std::string> list = roomList();
    std::string rooms; int waiting = 0;
    for (size_t i = 0; i < list.size(); i++) {
        Room r = loadRoom(list[i]);
        if (r.id.empty() || r.status != "0" || r.host == me) continue;
        waiting++;
        rooms += "<div class='gx-card'><div class='gx-name'>" + esc(nameOf(r.host)) + " 的房间</div>"
                 "<div class='gx-sub'>等待对手</div>"
                 "<form method='POST' action='/plugin/go' style='margin-top:8px;'>"
                 "<input type='hidden' name='action' value='join'/><input type='hidden' name='room' value='" + esc(r.id) + "'/>"
                 "<button class='btn btn-sm' type='submit'>加入对局</button></form></div>";
    }
    h += "<div class='card'><h4 style='margin-top:0;'>等待中的房间（" + std::to_string(waiting) + "）</h4>" +
         (waiting ? ("<div class='gx-grid'>" + rooms + "</div>")
                  : std::string("<div class='empty-state'>暂时没有等待中的房间。</div>")) + "</div>";

    const char* uj = H->users_json();
    std::string users; int shown = 0;
    if (uj) {
        std::string s = uj; size_t p = 0;
        while ((p = s.find("\"id\":\"", p)) != std::string::npos && shown < 60) {
            size_t e1 = s.find('"', p + 6);
            std::string id = s.substr(p + 6, e1 - p - 6);
            size_t np = s.find("\"name\":\"", e1); std::string nm;
            if (np != std::string::npos) { size_t e2 = s.find('"', np + 8); nm = s.substr(np + 8, e2 - np - 8); }
            size_t rp = s.find("\"rating\":\"", e1); std::string rt;
            if (rp != std::string::npos) { size_t e3 = s.find('"', rp + 10); rt = s.substr(rp + 10, e3 - rp - 10); }
            p = e1;
            if (id == me) continue;
            shown++;
            users += "<div class='gx-card' style='display:flex;align-items:center;gap:8px;'>"
                     "<div style='flex:1;'><div class='gx-name'>" + esc(nm) + "</div><div class='gx-sub'>积分 " + esc(rt) + "</div></div>"
                     "<form method='POST' action='/plugin/go'><input type='hidden' name='action' value='invite'/>"
                     "<input type='hidden' name='target' value='" + esc(id) + "'/>"
                     "<button class='btn btn-sm' type='submit'>挑战</button></form></div>";
        }
    }
    h += "<div class='card'><h4 style='margin-top:0;'>挑战某人</h4><div class='gx-grid'>" +
         (users.empty() ? std::string("<div class='empty-state'>没有其他用户</div>") : users) + "</div></div>";
    return h;
}

static std::string gamePage(const std::string& roomId) {
    Room r = loadRoom(roomId);
    if (r.id != roomId)
        return "<div class='alert alert-error'>对局不存在或已结束。</div><a class='btn' href='/plugin/go'>返回大厅</a>";
    std::string me = uid();
    bool isHost = (me == r.host), isGuest = (me == r.guest);
    if (!isHost && !isGuest)
        return "<div class='alert alert-warning'>这是别人的对局，不能参与。</div><a class='btn' href='/plugin/go'>返回大厅</a>";

    std::string h;
    h += "<style>"
         ".go-board{display:grid;grid-template-columns:repeat(9,36px);background:#dcb35c;padding:8px;border-radius:10px}"
         ".go-cell{width:36px;height:36px;display:flex;align-items:center;justify-content:center;position:relative;cursor:pointer}"
         ".go-cell::before{content:'';position:absolute;inset:0;background:linear-gradient(rgba(70,45,10,.5),rgba(70,45,10,.5)) center/100% 1px no-repeat,"
         "linear-gradient(90deg,rgba(70,45,10,.5),rgba(70,45,10,.5)) center/1px 100% no-repeat}"
         ".go-stone{width:29px;height:29px;border-radius:50%;position:relative;z-index:1;box-shadow:0 1px 3px rgba(0,0,0,.4)}"
         ".go-b{background:radial-gradient(circle at 35% 30%,#555,#000)}"
         ".go-w{background:radial-gradient(circle at 35% 30%,#fff,#c9c9c9)}"
         "</style>";
    h += "<div class='card'><h3 style='margin-top:0;'>⚪ 围棋 · 对局</h3>"
         "<div class='card-meta'>黑（房主）<b>" + esc(nameOf(r.host)) + "</b> vs 白 <b>" + esc(nameOf(r.guest)) +
         "</b> · 房间 " + esc(r.id) + "</div>"
         "<div id='goStatus' class='alert alert-info' style='margin-top:8px;'>加载中…</div></div>";

    h += "<div class='card' style='padding:12px;'><div class='go-board' id='goBoard'>";
    for (int y = 0; y < W; y++)
        for (int x = 0; x < W; x++) {
            char c = at(r, x, y);
            h += "<div class='go-cell' data-x='" + std::to_string(x) + "' data-y='" + std::to_string(y) + "'>";
            if (c == '1') h += "<span class='go-stone go-b'></span>";
            else if (c == '2') h += "<span class='go-stone go-w'></span>";
            h += "</div>";
        }
    h += "</div>";
    h += "<div style='display:flex;gap:8px;flex-wrap:wrap;margin-top:12px;'>"
         "<button class='btn btn-sm' onclick='goPass()'>停一手</button>"
         "<button class='btn btn-sm btn-danger' onclick='goResign()'>认输</button>"
         "<a class='btn btn-sm btn-outline' href='/plugin/go'>返回大厅</a>"
         "<span id='goOpp' class='card-meta' style='margin:0;align-self:center;'></span></div>";

    h += "<script>(function(){var ROOM='" + jesc(roomId) + "';var CURRENT='" + (isHost ? "1" : "2") + "';var MYTURN=false;"
         "function post(o){var b=Object.keys(o).map(function(k){return encodeURIComponent(k)+'='+encodeURIComponent(o[k]);}).join('&');"
         "fetch('/plugin/go',{method:'POST',credentials:'same-origin',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:b})"
         ".then(function(r){return r.json();}).then(function(j){if(j&&j.ok===false)alert(j.msg||'操作失败');refresh();});}"
         "window.goMove=function(x,y){if(!MYTURN){alert('还没轮到你');return;}post({action:'move',room:ROOM,x:x,y:y});};"
         "window.goPass=function(){post({action:'pass',room:ROOM});};"
         "window.goResign=function(){if(confirm('确定认输？'))post({action:'resign',room:ROOM});};"
         "document.querySelectorAll('.go-cell').forEach(function(c){c.onclick=function(){window.goMove(c.dataset.x,c.dataset.y);};});"
         "function paint(b){var cells=document.querySelectorAll('.go-cell');for(var i=0;i<cells.length;i++){var ch=b.charAt(i);"
         "if(ch==='1')cells[i].innerHTML=\"<span class='go-stone go-b'></span>\";"
         "else if(ch==='2')cells[i].innerHTML=\"<span class='go-stone go-w'></span>\";else cells[i].innerHTML='';}}"
         "function refresh(){fetch('/plugin/go/state?room='+ROOM,{credentials:'same-origin'}).then(function(r){return r.json();})"
         ".then(function(j){if(!j||!j.board)return;paint(j.board);var s=document.getElementById('goStatus');"
         "MYTURN=(j.status==='1'&&j.turn===CURRENT);"
         "if(j.status==='0')s.textContent='等待对手加入… 把链接发给朋友：'+location.href;"
         "else if(j.status==='2')s.textContent='对局结束：'+(j.winnerName||'和棋')+(j.score?'（'+j.score+'）':'');"
         "else s.textContent=(MYTURN?'轮到你落子':'等待对方落子')+'　（你执'+(CURRENT==='1'?'黑':'白')+'）';"
         "var o=document.getElementById('goOpp');if(o)o.textContent=j.oppBook?('对手最近在读：'+j.oppBook):'';});}"
         "refresh();setInterval(refresh,2500);})();</script>";
    h += "</div>";
    return h;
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
    int b = 0, w = 0;
    if (r.status == "2") scoreBoard(r, b, w);
    std::string winnerName = (r.status == "2" && !r.winner.empty()) ? nameOf(r.winner) : "";
    std::string score = (r.status == "2") ? ("黑 " + std::to_string(b) + " : 白 " + std::to_string(w)) : "";
    char buf[256];
    snprintf(buf, sizeof(buf),
             "{\"status\":\"%s\",\"turn\":\"%s\",\"winnerName\":\"%s\",\"score\":\"%s\",\"oppBook\":\"%s\",\"board\":\"",
             r.status.c_str(), r.turn.c_str(), jesc(winnerName).c_str(), jesc(score).c_str(), jesc(oppBook).c_str());
    return std::string(buf) + r.board + "\"}";
}

static std::string actionCreate(const std::string& target) {
    Room r;
    r.id = newRoomId();
    r.host = uid();
    r.guest = target;
    r.turn = "1";
    r.status = target.empty() ? "0" : "1";
    r.board.assign(W * W, '.');
    r.passes = "0";
    r.updated = std::to_string(H->now());
    saveRoom(r);
    addRoomToList(r.id);
    kvSet(myRoomKey(), r.id);
    if (!target.empty()) {
        kvSet("gomyroom:" + target, r.id);
        ntf(target.c_str(), nameOf(uid()) + " 邀请你下一盘围棋，点击打开对局。", "/plugin/go?room=" + r.id);
    }
    return r.id;
}

OI_PLUGIN_EXPORT int OI_PLUGIN_CALL oi_plugin_abi(void) { return OI_PLUGIN_ABI; }
OI_PLUGIN_EXPORT int OI_PLUGIN_CALL oi_plugin_init(OIPluginHost* host) {
    if (!host || host->abi != OI_PLUGIN_ABI) return -1;
    H = host;
    H->log("go(pvp) plugin ready");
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
        if (act == "create") return out("<script>location.href='/plugin/go?room=" + actionCreate("") + "'</script>", ct);
        if (act == "invite") {
            std::string target = H->form_value(body, "target");
            if (target.empty() || target == uid())
                return out("{\"ok\":false,\"msg\":\"对手无效\"}", ct, "application/json; charset=utf-8");
            return out("<script>location.href='/plugin/go?room=" + actionCreate(target) + "'</script>", ct);
        }
        if (act == "quick") {
            std::vector<std::string> list = roomList();
            for (size_t i = 0; i < list.size(); i++) {
                Room r = loadRoom(list[i]);
                if (r.status == "0" && r.host != uid() && r.guest.empty()) {
                    r.guest = uid(); r.status = "1"; r.updated = std::to_string(H->now());
                    saveRoom(r);
                    kvSet(myRoomKey(), r.id);
                    ntf(r.host.c_str(), nameOf(uid()) + " 加入了你的围棋房间。", "/plugin/go?room=" + r.id);
                    return out("<script>location.href='/plugin/go?room=" + r.id + "'</script>", ct);
                }
            }
            return out("<script>location.href='/plugin/go?room=" + actionCreate("") + "'</script>", ct);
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
            ntf(r.host.c_str(), nameOf(uid()) + " 加入了你的围棋房间。", "/plugin/go?room=" + r.id);
            return out("{\"ok\":true}", ct, "application/json; charset=utf-8");
        }
        if (act == "move") {
            if (r.status != "1") return out("{\"ok\":false,\"msg\":\"对局未开始或已结束\"}", ct, "application/json; charset=utf-8");
            bool isHost = (uid() == r.host);
            if ((isHost && r.turn != "1") || (!isHost && r.turn != "2"))
                return out("{\"ok\":false,\"msg\":\"还没轮到你\"}", ct, "application/json; charset=utf-8");
            int x = atoi(H->form_value(body, "x")), y = atoi(H->form_value(body, "y"));
            char me = isHost ? '1' : '2';
            std::string nb; int cap = 0; std::string err;
            if (!tryPlay(r, x, y, me, nb, cap, err))
                return out("{\"ok\":false,\"msg\":\"" + jesc(err) + "\"}", ct, "application/json; charset=utf-8");
            r.prev = r.board;
            r.board = nb;
            r.passes = "0";
            r.hist += (r.hist.empty() ? "" : ";") + std::to_string(x) + "," + std::to_string(y);
            r.turn = (r.turn == "1") ? "2" : "1";
            r.updated = std::to_string(H->now());
            saveRoom(r);
            return out("{\"ok\":true,\"cap\":" + std::to_string(cap) + "}", ct, "application/json; charset=utf-8");
        }
        if (act == "pass") {
            if (r.status != "1") return out("{\"ok\":false,\"msg\":\"对局未开始\"}", ct, "application/json; charset=utf-8");
            bool isHost = (uid() == r.host);
            if ((isHost && r.turn != "1") || (!isHost && r.turn != "2"))
                return out("{\"ok\":false,\"msg\":\"还没轮到你\"}", ct, "application/json; charset=utf-8");
            r.passes = std::to_string(atoi(r.passes.c_str()) + 1);
            r.prev = r.board;
            r.hist += (r.hist.empty() ? "" : ";") + std::string("p");
            r.updated = std::to_string(H->now());
            if (atoi(r.passes.c_str()) >= 2) {
                int b = 0, w = 0;
                scoreBoard(r, b, w);
                std::string winner = (b > w) ? r.host : (w > b ? r.guest : "");
                finishGame(r, winner, "双方停一手，数目结束", b, w);
            } else {
                r.turn = (r.turn == "1") ? "2" : "1";
                saveRoom(r);
            }
            return out("{\"ok\":true}", ct, "application/json; charset=utf-8");
        }
        if (act == "resign") {
            if (r.status == "1") {
                std::string winner = (uid() == r.host) ? r.guest : r.host;
                finishGame(r, winner, "对手认输", 0, 0);
            }
            return out("{\"ok\":true}", ct, "application/json; charset=utf-8");
        }
    }

    if (roomId.empty()) return out(lobbyPage(), ct);
    return out(gamePage(roomId), ct);
}

OI_PLUGIN_EXPORT void OI_PLUGIN_CALL oi_plugin_free(char* p) { if (p) free(p); }
OI_PLUGIN_EXPORT void OI_PLUGIN_CALL oi_plugin_shutdown(void) { H = nullptr; }
