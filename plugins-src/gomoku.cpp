// ============================================================
// 插件示例：五子棋（gomoku）
// 演示：服务端保存棋局、AI 落子、事件广播、与金币/书架联动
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
static std::string uid() { return H->user_id(); }

struct Game {
    int turn;              // 1 黑（玩家） / 2 白
    std::string board;     // N*N 个字符：. 1 2
    std::string hist;      // "x,y;x,y;..."
    bool over;
    int winner;            // 0 未结束 1 赢 2 输 3 平
    Game() : turn(1), over(false), winner(0) { board.assign(N * N, '.'); }
};

static std::string encode(const Game& g) {
    std::string s = std::to_string(g.turn) + "|" + std::to_string(g.over ? 1 : 0) + "|" +
                    std::to_string(g.winner) + "|" + g.hist + "|" + g.board;
    return s;
}

static Game decode(const std::string& raw) {
    Game g;
    std::vector<std::string> f;
    std::string cur;
    for (size_t i = 0; i < raw.size(); i++) {
        if (raw[i] == '|') { f.push_back(cur); cur.clear(); }
        else cur += raw[i];
    }
    f.push_back(cur);
    if (f.size() >= 5) {
        g.turn = atoi(f[0].c_str());
        g.over = atoi(f[1].c_str()) != 0;
        g.winner = atoi(f[2].c_str());
        g.hist = f[3];
        g.board = f[4];
        if ((int)g.board.size() != N * N) g.board.assign(N * N, '.');
    }
    return g;
}

static std::string gameKey() { return "game:" + uid(); }
static std::string statsKey() { return "stats:" + uid(); }
static std::string modeKey() { return "mode:" + uid(); }

static Game loadGame() {
    std::string raw = kvGet(gameKey());
    if (raw.empty()) return Game();
    return decode(raw);
}
static void saveGame(const Game& g) { kvSet(gameKey(), encode(g)); }

static bool inRange(int x, int y) { return x >= 0 && x < N && y >= 0 && y < N; }
static char at(const Game& g, int x, int y) { return inRange(x, y) ? g.board[y * N + x] : '#'; }

static bool isWin(const Game& g, int x, int y, char who) {
    const int dx[4] = {1, 0, 1, 1};
    const int dy[4] = {0, 1, 1, -1};
    for (int d = 0; d < 4; d++) {
        int cnt = 1;
        for (int s = -1; s <= 1; s += 2)
            for (int k = 1; k < 5; k++) {
                int nx = x + dx[d] * k * s, ny = y + dy[d] * k * s;
                if (at(g, nx, ny) == who) cnt++;
                else break;
            }
        if (cnt >= 5) return true;
    }
    return false;
}

// 简单启发式 AI：既看自己的成五潜力，也封堵对手
static int lineScore(char a, char b, char c, char d, int len) {
    (void)len;
    int mine = 0, empty = 0;
    const char* arr[4] = {&a, &b, &c, &d};
    for (int i = 0; i < 4; i++) {
        if (*arr[i] == 'M') mine++;
        else if (*arr[i] == '.') empty++;
    }
    if (mine == 4 && empty == 0) return 100000;
    if (mine == 3) return 1500;
    if (mine == 2) return 120;
    if (mine == 1) return 10;
    return 0;
}

static int evalPoint(const Game& g, int x, int y, char me, char op) {
    int score = 0;
    const int dx[4] = {1, 0, 1, 1};
    const int dy[4] = {0, 1, 1, -1};
    for (int d = 0; d < 4; d++) {
        for (int who = 0; who < 2; who++) {
            char t = who == 0 ? me : op;
            int run = 0;
            for (int s = -1; s <= 1; s += 2) {
                for (int k = 1; k < 5; k++) {
                    char c = at(g, x + dx[d] * k * s, y + dy[d] * k * s);
                    if (c == t) run++;
                    else if (c == '.') break;
                    else break;
                }
            }
            int base = run >= 4 ? 100000 : run == 3 ? 1200 : run == 2 ? 100 : run == 1 ? 8 : 0;
            score += who == 0 ? base : (int)(base * 0.9);
        }
    }
    // 靠近中心略加分，避免开局乱下
    score += 7 - (abs(x - N / 2) + abs(y - N / 2));
    return score;
}

static void aiMove(Game& g) {
    int best = -1, bx = N / 2, by = N / 2;
    char me = '2', op = '1';
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++) {
            if (g.board[y * N + x] != '.') continue;
            int s = evalPoint(g, x, y, me, op);
            if (s > best) { best = s; bx = x; by = y; }
        }
    if (g.board[by * N + bx] == '.') {
        g.board[by * N + bx] = me;
        g.hist += (g.hist.empty() ? "" : ";") + std::to_string(bx) + "," + std::to_string(by);
        if (isWin(g, bx, by, me)) { g.over = true; g.winner = 2; }
    }
    g.turn = 1;
}

static void applyResult(const Game& g) {
    std::string st = kvGet(statsKey());
    int w = 0, l = 0, d = 0;
    if (!st.empty()) sscanf(st.c_str(), "%d,%d,%d", &w, &l, &d);
    if (g.winner == 1) { w++; H->coins_add(10, "五子棋获胜"); }
    else if (g.winner == 2) { l++; }
    else { d++; H->coins_add(2, "五子棋平局"); }
    kvSet(statsKey(), std::to_string(w) + "," + std::to_string(l) + "," + std::to_string(d));
    std::string msg = g.winner == 1 ? "你赢了" : (g.winner == 3 ? "平局" : "电脑赢了");
    H->emit("gomoku.finished", ("{\"result\":\"" + msg + "\"}").c_str());
}

static std::string renderPage(const std::string& flash) {
    Game g = loadGame();
    std::string mode = kvGet(modeKey());
    if (mode.empty()) mode = "ai";
    std::string st = kvGet(statsKey());
    int w = 0, l = 0, d = 0;
    if (!st.empty()) sscanf(st.c_str(), "%d,%d,%d", &w, &l, &d);

    std::string h;
    h += "<style>"
         ".gm-wrap{display:flex;gap:18px;flex-wrap:wrap;align-items:flex-start}"
         ".gm-board{display:grid;grid-template-columns:repeat(15,30px);background:#e8be7f;padding:6px;border-radius:10px;"
         "box-shadow:inset 0 0 0 1px rgba(0,0,0,.15)}"
         ".gm-cell{width:30px;height:30px;display:flex;align-items:center;justify-content:center;cursor:pointer;position:relative}"
         ".gm-cell::before{content:'';position:absolute;inset:0;border-right:1px solid rgba(90,60,20,.35);border-bottom:1px solid rgba(90,60,20,.35)}"
         ".gm-stone{width:22px;height:22px;border-radius:50%;position:relative;z-index:1;box-shadow:0 1px 2px rgba(0,0,0,.35)}"
         ".gm-b{background:radial-gradient(circle at 35% 30%,#666,#111)}"
         ".gm-w{background:radial-gradient(circle at 35% 30%,#fff,#ccc)}"
         ".gm-side{min-width:220px;flex:1}"
         "</style>";

    h += "<div class='card'><h3 style='margin-top:0;'>⚫ 五子棋</h3>"
         "<div class='card-meta'>你执黑先行，电脑执白。五子连珠即胜，胜利奖励 10 金币。</div>";
    if (!flash.empty()) h += "<div class='alert alert-success' style='margin-top:10px;'>" + esc(flash) + "</div>";
    h += "</div>";

    h += "<div class='gm-wrap'><div class='card' style='padding:12px;'>";
    h += "<div class='gm-board'>";
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++) {
            char c = at(g, x, y);
            h += "<div class='gm-cell' data-x='" + std::to_string(x) + "' data-y='" + std::to_string(y) + "'>";
            if (c == '1') h += "<span class='gm-stone gm-b'></span>";
            else if (c == '2') h += "<span class='gm-stone gm-w'></span>";
            h += "</div>";
        }
    h += "</div>";
    h += "<form id='gmForm' method='POST' action='/plugin/gomoku'>"
         "<input type='hidden' name='action' value='move'/>"
         "<input type='hidden' name='x' id='gmx'/><input type='hidden' name='y' id='gmy'/>"
         "</form>";
    h += "<script>(function(){var f=document.getElementById('gmForm');"
         "document.querySelectorAll('.gm-cell').forEach(function(c){c.onclick=function(){"
         "document.getElementById('gmx').value=c.dataset.x;document.getElementById('gmy').value=c.dataset.y;f.submit();};});"
         "})();</script>";
    h += "</div>";

    h += "<div class='gm-side'>";
    h += "<div class='card'><h4 style='margin-top:0;'>对局</h4>"
         "<div class='card-meta'>状态：" +
         std::string(g.over ? (g.winner == 1 ? "✅ 你赢了" : (g.winner == 3 ? "平局" : "电脑赢了")) :
                              (g.turn == 1 ? "轮到你（黑）" : "电脑思考中…")) +
         "</div><div class='card-meta' style='margin-top:6px;'>战绩：胜 " + std::to_string(w) +
         " · 负 " + std::to_string(l) + " · 平 " + std::to_string(d) + "</div>"
         "<div style='display:flex;gap:6px;flex-wrap:wrap;margin-top:10px;'>"
         "<form method='POST' action='/plugin/gomoku'><input type='hidden' name='action' value='new'/>"
         "<button class='btn btn-sm' type='submit'>新对局</button></form>"
         "<form method='POST' action='/plugin/gomoku'><input type='hidden' name='action' value='undo'/>"
         "<button class='btn btn-sm btn-outline' type='submit'>悔棋</button></form>"
         "</div></div>";

    h += "<div class='card'><h4 style='margin-top:0;'>复盘信息</h4>"
         "<div class='card-meta'>手数：" + std::to_string(g.hist.empty() ? 0 : 1) + "</div>"
         "<div class='card-meta' style='margin-top:6px;word-break:break-all;'>" + esc(g.hist.empty() ? "（空）" : g.hist) + "</div></div>";
    h += "<div class='card'><h4 style='margin-top:0;'>🔗 联动</h4>"
         "<div class='card-meta'>对局结束后会广播 <code>gomoku.finished</code> 事件："
         "<a href='/plugin/bookshelf'>书架</a> 会显示最近一局，胜负计入金币。</div></div>";
    h += "</div></div>";
    return h;
}

static char* makeOut(const std::string& s, const char** ct) {
    *ct = "text/html; charset=utf-8";
    char* p = (char*)malloc(s.size() + 1);
    if (!p) return nullptr;
    memcpy(p, s.data(), s.size());
    p[s.size()] = 0;
    return p;
}

static std::string redirect(const std::string& msg) {
    std::string h = "<script>window.location.href='/plugin/gomoku";
    if (!msg.empty()) {
        std::string enc;
        for (size_t i = 0; i < msg.size(); i++) {
            char c = msg[i];
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) enc += c;
            else { char b[8]; snprintf(b, sizeof(b), "%%%02X", (unsigned char)c); enc += b; }
        }
        h += "?m=" + enc;
    }
    h += "'</script>";
    return h;
}

OI_PLUGIN_EXPORT int OI_PLUGIN_CALL oi_plugin_abi(void) { return OI_PLUGIN_ABI; }

OI_PLUGIN_EXPORT int OI_PLUGIN_CALL oi_plugin_init(OIPluginHost* host) {
    if (!host || host->abi != OI_PLUGIN_ABI) return -1;
    H = host;
    H->log("gomoku plugin ready");
    return 0;
}

OI_PLUGIN_EXPORT char* OI_PLUGIN_CALL oi_plugin_handle(const char* method, const char* sub,
                                                       const char* query, const char* body,
                                                       const char** out_ctype) {
    (void)sub;
    if (!H) return nullptr;
    if (uid().empty()) { *out_ctype = "text/html; charset=utf-8"; return makeOut("<div class='alert alert-warning'>请先登录。</div>", out_ctype); }

    std::string m = method ? method : "GET";
    std::string flash;
    if (query) {
        std::string q = query, key = "m=";
        size_t p = q.find(key);
        if (p != std::string::npos) flash = H->url_decode(q.substr(p + key.size()).c_str());
    }

    if (m == "POST") {
        std::string act = H->form_value(body, "action");
        Game g = loadGame();
        if (act == "new") {
            g = Game();
            saveGame(g);
            return makeOut(redirect("新对局开始，你先手"), out_ctype);
        } else if (act == "undo") {
            size_t last = g.hist.rfind(';');
            std::string cut = last == std::string::npos ? std::string() : g.hist.substr(0, last);
            Game ng;
            // 重放历史，去掉最后两步（自己 + 电脑）
            std::string h2 = cut;
            size_t semi = h2.rfind(';');
            if (semi != std::string::npos) h2 = h2.substr(0, semi);
            else h2.clear();
            ng.hist = "";
            size_t p = 0;
            int turn = 1;
            while (p < h2.size()) {
                size_t s2 = h2.find(';', p);
                if (s2 == std::string::npos) s2 = h2.size();
                std::string item = h2.substr(p, s2 - p);
                int x = atoi(item.c_str());
                size_t comma = item.find(',');
                int y = comma == std::string::npos ? 0 : atoi(item.substr(comma + 1).c_str());
                if (inRange(x, y) && ng.board[y * N + x] == '.') {
                    ng.board[y * N + x] = (turn == 1) ? '1' : '2';
                    ng.hist += (ng.hist.empty() ? "" : ";") + item;
                    turn = 3 - turn;
                }
                p = s2 + 1;
            }
            ng.turn = 1;
            saveGame(ng);
            return makeOut(redirect("已悔棋"), out_ctype);
        } else if (act == "move") {
            int x = atoi(H->form_value(body, "x"));
            int y = atoi(H->form_value(body, "y"));
            if (!g.over && inRange(x, y) && g.board[y * N + x] == '.' && g.turn == 1) {
                g.board[y * N + x] = '1';
                g.hist += (g.hist.empty() ? "" : ";") + std::to_string(x) + "," + std::to_string(y);
                if (isWin(g, x, y, '1')) {
                    g.over = true; g.winner = 1;
                } else {
                    g.turn = 2;
                    aiMove(g);
                    g.turn = 1;
                }
                if (g.over) applyResult(g);
                saveGame(g);
                return makeOut(redirect(g.over ? (g.winner == 1 ? "你赢了！+10 金币" : "电脑赢了") : std::string()), out_ctype);
            }
            return makeOut(redirect("这一步不能下"), out_ctype);
        }
    }
    return makeOut(renderPage(flash), out_ctype);
}

OI_PLUGIN_EXPORT void OI_PLUGIN_CALL oi_plugin_free(char* p) { if (p) free(p); }
OI_PLUGIN_EXPORT void OI_PLUGIN_CALL oi_plugin_shutdown(void) { H = nullptr; }
