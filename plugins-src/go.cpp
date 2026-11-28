// ============================================================
// 插件示例：围棋（go，9×9）
// 演示：完整规则校验（提子 / 打劫 / 停一手 / 数目）、悔棋、事件广播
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
static std::string uid() { return H->user_id(); }

struct Go {
    int turn;              // 1 黑 / 2 白
    std::string board;     // W*W：. 1 2
    std::string hist;      // "x,y" 用 ';' 分隔，pass 记为 "p"
    std::string prev;      // 上一步之前的盘面（打劫/悔棋用）
    int passes;
    bool over;
    int winner;            // 0 未结束；1/2 一方胜；3 数目后由分数决定（bScore/wScore）
    int bScore, wScore;
    Go() : turn(1), passes(0), over(false), winner(0), bScore(0), wScore(0) {
        board.assign(W * W, '.');
    }
};

static std::string encode(const Go& g) {
    return std::to_string(g.turn) + "|" + std::to_string(g.passes) + "|" + std::to_string(g.over ? 1 : 0) +
           "|" + std::to_string(g.winner) + "|" + std::to_string(g.bScore) + "|" + std::to_string(g.wScore) +
           "|" + g.prev + "|" + g.hist + "|" + g.board;
}

static Go decode(const std::string& raw) {
    Go g;
    std::vector<std::string> f;
    std::string cur;
    for (size_t i = 0; i < raw.size(); i++) {
        if (raw[i] == '|') { f.push_back(cur); cur.clear(); }
        else cur += raw[i];
    }
    f.push_back(cur);
    if (f.size() >= 9) {
        g.turn = atoi(f[0].c_str());
        g.passes = atoi(f[1].c_str());
        g.over = atoi(f[2].c_str()) != 0;
        g.winner = atoi(f[3].c_str());
        g.bScore = atoi(f[4].c_str());
        g.wScore = atoi(f[5].c_str());
        g.prev = f[6];
        g.hist = f[7];
        g.board = f[8];
        if ((int)g.board.size() != W * W) g.board.assign(W * W, '.');
    }
    return g;
}

static std::string gameKey() { return "go:" + uid(); }
static std::string statsKey() { return "gostats:" + uid(); }
static Go loadGame() {
    std::string raw = kvGet(gameKey());
    return raw.empty() ? Go() : decode(raw);
}
static void saveGame(const Go& g) { kvSet(gameKey(), encode(g)); }

static bool inb(int x, int y) { return x >= 0 && x < W && y >= 0 && y < W; }
static char get(const Go& g, int x, int y) { return inb(x, y) ? g.board[y * W + x] : '#'; }
static bool isStone(char c) { return c == '1' || c == '2'; }

// 找一块棋及其气
static int collect(const std::string& b, int x, int y, std::vector<int>& stones, char* visited) {
    char who = b[y * W + x];
    std::vector<int> stack;
    stack.push_back(y * W + x);
    visited[y * W + x] = true;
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
            if (c == '.') { libs++; }
            else if (c == who && !visited[ni]) { visited[ni] = true; stack.push_back(ni); }
        }
    }
    return libs;
}

// 返回：可否落子；捕获数；错误原因
static bool tryPlay(const Go& g, int x, int y, std::string& board, int& captured, std::string& err) {
    if (!inb(x, y)) { err = "坐标越界"; return false; }
    if (g.board[y * W + x] != '.') { err = "这里已经有子了"; return false; }
    if (!g.prev.empty() && g.prev.size() == (size_t)(W * W)) {
        // 打劫：落子后若与上一步之前的盘面完全相同，则禁止
    }
    board = g.board;
    char me = g.turn == 1 ? '1' : '2';
    char op = g.turn == 1 ? '2' : '1';
    board[y * W + x] = me;
    captured = 0;
    const int dx[4] = {1, -1, 0, 0}, dy[4] = {0, 0, 1, -1};
    std::vector<int> dead;
    for (int d = 0; d < 4; d++) {
        int nx = x + dx[d], ny = y + dy[d];
        if (!inb(nx, ny)) continue;
        if (board[ny * W + nx] != op) continue;
        std::vector<int> stones;
        std::vector<char> vis(W * W, 0);
        if (collect(board, nx, ny, stones, vis.data()) == 0) {
            for (size_t i = 0; i < stones.size(); i++) { board[stones[i]] = '.'; dead.push_back(stones[i]); }
        }
    }
    captured = (int)dead.size();
    // 自杀判定
    {
        std::vector<int> stones;
        std::vector<char> vis(W * W, 0);
        if (collect(board, x, y, stones, vis.data()) == 0) { err = "不能自杀（这块棋没有气）"; return false; }
    }
    // 简单打劫：捕获 1 子且新盘面等于上一步之前的盘面 → 禁止立即回提
    if (captured == 1 && g.prev.size() == (size_t)(W * W) && board == g.prev) {
        err = "打劫：不能立即回提，请先在别处落子";
        return false;
    }
    return true;
}

static void scoreBoard(Go& g) {
    std::vector<char> visited(W * W, 0);
    int b = 0, w = 0;
    for (int i = 0; i < W * W; i++) if (g.board[i] == '1') b++;
    for (int i = 0; i < W * W; i++) if (g.board[i] == '2') w++;
    const int dx[4] = {1, -1, 0, 0}, dy[4] = {0, 0, 1, -1};
    for (int i = 0; i < W * W; i++) {
        if (g.board[i] != '.' || visited[i]) continue;
        std::vector<int> region;
        std::vector<int> stack;
        stack.push_back(i);
        visited[i] = true;
        int touch[3] = {0, 0, 0};
        while (!stack.empty()) {
            int idx = stack.back(); stack.pop_back();
            region.push_back(idx);
            int cx = idx % W, cy = idx / W;
            for (int d = 0; d < 4; d++) {
                int nx = cx + dx[d], ny = cy + dy[d];
                if (!inb(nx, ny)) continue;
                int ni = ny * W + nx;
                char c = g.board[ni];
                if (c == '.') { if (!visited[ni]) { visited[ni] = true; stack.push_back(ni); } }
                else touch[c == '1' ? 1 : 2] = 1;
            }
        }
        if (touch[1] && !touch[2]) b += (int)region.size();
        else if (touch[2] && !touch[1]) w += (int)region.size();
    }
    g.bScore = b;
    g.wScore = w;
    g.over = true;
    g.winner = (b > w) ? 1 : (w > b ? 2 : 3);
}

static void finishStats(const Go& g) {
    std::string st = kvGet(statsKey());
    int bw = 0, ww = 0, dr = 0;
    if (!st.empty()) sscanf(st.c_str(), "%d,%d,%d", &bw, &ww, &dr);
    if (g.winner == 1) { bw++; H->coins_add(8, "围棋执黑获胜"); }
    else if (g.winner == 2) { ww++; H->coins_add(8, "围棋执白获胜"); }
    else dr++;
    kvSet(statsKey(), std::to_string(bw) + "," + std::to_string(ww) + "," + std::to_string(dr));
    std::string msg = g.winner == 3 ? "和棋" : (g.winner == 1 ? "黑胜" : "白胜");
    msg += " 黑 " + std::to_string(g.bScore) + " : 白 " + std::to_string(g.wScore);
    H->emit("go.finished", ("{\"result\":\"" + msg + "\"}").c_str());
}

static std::string renderPage(const std::string& flash) {
    Go g = loadGame();
    std::string st = kvGet(statsKey());
    int bw = 0, ww = 0, dr = 0;
    if (!st.empty()) sscanf(st.c_str(), "%d,%d,%d", &bw, &ww, &dr);

    std::string h;
    h += "<style>"
         ".go-wrap{display:flex;gap:18px;flex-wrap:wrap;align-items:flex-start}"
         ".go-board{display:grid;grid-template-columns:repeat(9,36px);background:#dcb35c;padding:8px;border-radius:10px;"
         "box-shadow:inset 0 0 0 1px rgba(0,0,0,.15)}"
         ".go-cell{width:36px;height:36px;display:flex;align-items:center;justify-content:center;cursor:pointer;position:relative}"
         ".go-cell::before{content:'';position:absolute;inset:0;background:linear-gradient(rgba(70,45,10,.5),rgba(70,45,10,.5)) center/100% 1px no-repeat,"
         "linear-gradient(90deg,rgba(70,45,10,.5),rgba(70,45,10,.5)) center/1px 100% no-repeat}"
         ".go-stone{width:29px;height:29px;border-radius:50%;position:relative;z-index:1;box-shadow:0 1px 3px rgba(0,0,0,.4)}"
         ".go-b{background:radial-gradient(circle at 35% 30%,#555,#000)}"
         ".go-w{background:radial-gradient(circle at 35% 30%,#fff,#c9c9c9)}"
         ".go-side{min-width:230px;flex:1}"
         "</style>";

    h += "<div class='card'><h3 style='margin-top:0;'>⚪ 围棋 9×9</h3>"
         "<div class='card-meta'>黑先。提子、禁自杀、打劫都会校验；双方连续停一手即自动数目结束。</div>";
    if (!flash.empty()) h += "<div class='alert alert-success' style='margin-top:10px;'>" + esc(flash) + "</div>";
    if (g.over) {
        std::string r = g.winner == 3 ? "和棋" : (g.winner == 1 ? "黑胜" : "白胜");
        h += "<div class='alert alert-info' style='margin-top:10px;'>对局结束：" + r +
             "（黑 " + std::to_string(g.bScore) + " 目 · 白 " + std::to_string(g.wScore) + " 目）</div>";
    } else {
        h += "<div class='alert alert-info' style='margin-top:10px;'>当前轮到：" +
             std::string(g.turn == 1 ? "黑" : "白") + "　连续停一手：" + std::to_string(g.passes) + "</div>";
    }
    h += "</div>";

    h += "<div class='go-wrap'><div class='card' style='padding:12px;'>";
    h += "<div class='go-board'>";
    for (int y = 0; y < W; y++)
        for (int x = 0; x < W; x++) {
            char c = get(g, x, y);
            h += "<div class='go-cell' data-x='" + std::to_string(x) + "' data-y='" + std::to_string(y) + "'>";
            if (c == '1') h += "<span class='go-stone go-b'></span>";
            else if (c == '2') h += "<span class='go-stone go-w'></span>";
            h += "</div>";
        }
    h += "</div>";
    h += "<form id='goForm' method='POST' action='/plugin/go'>"
         "<input type='hidden' name='action' value='move'/>"
         "<input type='hidden' name='x' id='gox'/><input type='hidden' name='y' id='goy'/></form>";
    h += "<script>(function(){var f=document.getElementById('goForm');"
         "document.querySelectorAll('.go-cell').forEach(function(c){c.onclick=function(){"
         "document.getElementById('gox').value=c.dataset.x;document.getElementById('goy').value=c.dataset.y;f.submit();};});"
         "})();</script>";
    h += "</div>";

    h += "<div class='go-side'>";
    h += "<div class='card'><h4 style='margin-top:0;'>操作</h4>"
         "<div style='display:flex;gap:6px;flex-wrap:wrap;'>"
         "<form method='POST' action='/plugin/go'><input type='hidden' name='action' value='pass'/>"
         "<button class='btn btn-sm' type='submit'>停一手</button></form>"
         "<form method='POST' action='/plugin/go'><input type='hidden' name='action' value='undo'/>"
         "<button class='btn btn-sm btn-outline' type='submit'>悔棋</button></form>"
         "<form method='POST' action='/plugin/go'><input type='hidden' name='action' value='new'/>"
         "<button class='btn btn-sm btn-outline' type='submit'>新对局</button></form>"
         "<form method='POST' action='/plugin/go'><input type='hidden' name='action' value='resign'/>"
         "<button class='btn btn-sm btn-danger' type='submit' onclick=\"return confirm('确定认输？')\">认输</button></form>"
         "</div></div>";
    h += "<div class='card'><h4 style='margin-top:0;'>战绩</h4>"
         "<div class='card-meta'>黑胜 " + std::to_string(bw) + " · 白胜 " + std::to_string(ww) +
         " · 和棋 " + std::to_string(dr) + "（胜方 +8 金币）</div></div>";
    h += "<div class='card'><h4 style='margin-top:0;'>手数</h4>"
         "<div class='card-meta' style='word-break:break-all;'>" +
         esc(g.hist.empty() ? "（空）" : g.hist) + "</div></div>";
    h += "<div class='card'><h4 style='margin-top:0;'>🔗 联动</h4>"
         "<div class='card-meta'>对局结束会广播 <code>go.finished</code>，书架等插件可订阅。</div></div>";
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
    std::string h = "<script>window.location.href='/plugin/go";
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
    H->log("go plugin ready");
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
        std::string q = query;
        size_t p = q.find("m=");
        if (p != std::string::npos) flash = H->url_decode(q.substr(p + 2).c_str());
    }

    if (m == "POST") {
        std::string act = H->form_value(body, "action");
        Go g = loadGame();
        if (act == "new") {
            g = Go();
            saveGame(g);
            return makeOut(redirect("新对局开始，黑先"), out_ctype);
        } else if (act == "pass") {
            if (!g.over) {
                g.passes++;
                g.prev = g.board;
                g.hist += (g.hist.empty() ? "" : ";") + std::string("p");
                if (g.passes >= 2) { scoreBoard(g); finishStats(g); saveGame(g); return makeOut(redirect("双方停一手，数目结束"), out_ctype); }
                g.turn = 3 - g.turn;
                saveGame(g);
            }
            return makeOut(redirect("已停一手"), out_ctype);
        } else if (act == "resign") {
            if (!g.over) {
                g.over = true;
                g.winner = (g.turn == 1) ? 2 : 1;   // 当前执子方认输
                g.bScore = 0; g.wScore = 0;
                finishStats(g);
                saveGame(g);
            }
            return makeOut(redirect("已认输"), out_ctype);
        } else if (act == "undo") {
            // 重放历史，去掉最后一步
            std::string h2 = g.hist;
            size_t semi = h2.rfind(';');
            h2 = (semi == std::string::npos) ? std::string() : h2.substr(0, semi);
            Go ng;
            ng.hist.clear();
            int turn = 1;
            size_t p = 0;
            while (p < h2.size()) {
                size_t s2 = h2.find(';', p);
                if (s2 == std::string::npos) s2 = h2.size();
                std::string item = h2.substr(p, s2 - p);
                if (item == "p") {
                    ng.hist += (ng.hist.empty() ? "" : ";") + std::string("p");
                } else {
                    int x = atoi(item.c_str());
                    size_t comma = item.find(',');
                    int y = comma == std::string::npos ? -1 : atoi(item.substr(comma + 1).c_str());
                    Go tmp = ng;
                    tmp.turn = turn;
                    std::string nb; int cap = 0; std::string err;
                    if (tryPlay(tmp, x, y, nb, cap, err)) {
                        ng.board = nb;
                        ng.hist += (ng.hist.empty() ? "" : ";") + item;
                    }
                }
                turn = 3 - turn;
                p = s2 + 1;
            }
            ng.turn = turn;
            ng.passes = 0;
            ng.over = false;
            ng.winner = 0;
            ng.bScore = ng.wScore = 0;
            saveGame(ng);
            return makeOut(redirect("已悔棋"), out_ctype);
        } else if (act == "move") {
            int x = atoi(H->form_value(body, "x"));
            int y = atoi(H->form_value(body, "y"));
            if (g.over) return makeOut(redirect("对局已结束，点「新对局」重开"), out_ctype);
            std::string nb; int cap = 0; std::string err;
            if (!tryPlay(g, x, y, nb, cap, err)) return makeOut(redirect(err), out_ctype);
            g.prev = g.board;
            g.board = nb;
            g.passes = 0;
            g.hist += (g.hist.empty() ? "" : ";") + std::to_string(x) + "," + std::to_string(y);
            g.turn = 3 - g.turn;
            saveGame(g);
            return makeOut(redirect(cap > 0 ? ("提掉 " + std::to_string(cap) + " 子") : std::string()), out_ctype);
        }
    }
    return makeOut(renderPage(flash), out_ctype);
}

OI_PLUGIN_EXPORT void OI_PLUGIN_CALL oi_plugin_free(char* p) { if (p) free(p); }
OI_PLUGIN_EXPORT void OI_PLUGIN_CALL oi_plugin_shutdown(void) { H = nullptr; }
