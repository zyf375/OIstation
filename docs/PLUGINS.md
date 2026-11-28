# OIstation 插件开发说明

> 版本：ABI 2 · 对应 OIstation v1.20.0

插件是一个独立的 Windows DLL。宿主（`OIstation.exe`）在启动时扫描 `plugins/` 目录，把已启用的插件加载进来，
并通过稳定 C ABI 把「当前用户、用户列表、站内通知、存储、事件、金币」这些能力交给插件。插件只负责渲染页面和写数据，
**不修改主程序、不需要重新编译主程序**，装/卸都是复制目录 + 点击启用。

> 设计取向：插件面向**人与人**的互动（对局、约战、书架互访、留言、推荐），而不是单机小游戏。
> 宿主为此提供了 `users_json` / `notify` / `kv_get_other` / `coins_add_to`，详见第 4 章。

---

## 1. 目录结构

```
OIstation/
├── OIstation.exe
├── libstdc++-6.dll             # 插件运行时（构建脚本自动复制）
├── libgcc_s_seh-1.dll
├── libwinpthread-1.dll
├── plugins/
│   ├── bookshelf/
│   │   ├── plugin.json         # 元数据（必需）
│   │   ├── plugin.dll          # 插件本体（必需）
│   │   └── static/             # 可选：静态资源，映射到 /plugin/bookshelf/static/
│   ├── gomoku/
│   └── go/
├── plugins-src/                # 插件源码（用 tools/build_plugins.ps1 一键编译）
├── data/
│   ├── plugins.json            # 启用状态
│   └── plugins/
│       ├── bookshelf.json      # 插件 KV 存储（自动创建）
│       └── plugins.log         # 插件日志
└── include/plugin_api.h        # 开发插件时 include 这个头
```

---

## 2. 五分钟写一个插件

`plugins-src/hello.cpp`：

```cpp
#include "../include/plugin_api.h"
#include <string>
#include <cstdlib>
#include <cstring>

static OIPluginHost* H = nullptr;

static char* out(const std::string& s, const char** ct) {
    *ct = "text/html; charset=utf-8";
    char* p = (char*)malloc(s.size() + 1);
    memcpy(p, s.data(), s.size());
    p[s.size()] = 0;
    return p;
}

OI_PLUGIN_EXPORT int  OI_PLUGIN_CALL oi_plugin_abi(void)  { return OI_PLUGIN_ABI; }
OI_PLUGIN_EXPORT int  OI_PLUGIN_CALL oi_plugin_init(OIPluginHost* h) { H = h; return 0; }

OI_PLUGIN_EXPORT char* OI_PLUGIN_CALL oi_plugin_handle(
        const char* method, const char* sub, const char* query,
        const char* body, const char** ct) {
    // H->kv_set("greet", "hi");           // 持久化
    std::string html = "<div class='card'><h3>你好，" +
                       std::string(H->html_escape(H->user_name())) + "</h3>"
                       "<p>当前金币：" + std::to_string(H->coins_balance()) + "</p></div>";
    return out(html, ct);
}

OI_PLUGIN_EXPORT void OI_PLUGIN_CALL oi_plugin_free(char* p) { if (p) free(p); }
OI_PLUGIN_EXPORT void OI_PLUGIN_CALL oi_plugin_shutdown(void) { H = nullptr; }
```

`plugins/hello/plugin.json`：

```json
{
  "id": "hello",
  "name": "你好插件",
  "version": "1.0.0",
  "author": "你",
  "description": "最小示例",
  "icon": "👋",
  "nav_title": "你好",
  "nav_path": "/plugin/hello",
  "nav_group": "tools",
  "abi": "1",
  "dll": "plugin.dll",
  "default_enabled": "1"
}
```

编译：

```powershell
powershell -ExecutionPolicy Bypass -File tools\build_plugins.ps1
```

回到网站 → 管理 → 插件管理 →「↻ 重载全部」，侧栏「插件」组里就会多一个「你好」。

---

## 3. plugin.json 字段

| 字段 | 必填 | 说明 |
| --- | --- | --- |
| `id` | 是 | 唯一标识，只能包含字母/数字/`-`/`_`，与目录名一致 |
| `name` | 是 | 显示名称 |
| `version` | 否 | 显示在管理页 |
| `author` | 否 | 作者 |
| `description` | 否 | 一句话简介，显示在插件库卡片 |
| `icon` | 否 | 一个 emoji |
| `nav_title` | 否 | 测栏导航标题；**留空则不注册导航** |
| `nav_path` | 否 | 默认 `/plugin/<id>` |
| `nav_group` | 否 | `learn` / `comm` / `ai` / `me` / `tools`，仅用于排序 |
| `abi` | 否 | 固定 `"1"` |
| `dll` | 否 | 默认 `plugin.dll` |
| `default_enabled` | 否 | `"1"` 表示首次发现时默认启用 |

> `plugin.json` 必须是**扁平 JSON**（值都是字符串），不支持嵌套对象/数组。

---

## 4. ABI

### 4.1 必须导出的五个函数

| 函数 | 说明 |
| --- | --- |
| `int oi_plugin_abi(void)` | 返回 `OI_PLUGIN_ABI`（当前为 1），不匹配则不加载 |
| `int oi_plugin_init(OIPluginHost* host)` | 保存 host 指针、注册事件订阅；返回 0 表示成功 |
| `char* oi_plugin_handle(method, sub, query, body, const char** out_ctype)` | 处理 `/plugin/<id>/<sub>` 请求 |
| `void oi_plugin_free(char* p)` | 释放 handle 返回的内存（宿主调用） |
| `void oi_plugin_shutdown(void)` | 卸载前清理（可为空实现） |

- `sub` 是 `/plugin/<id>/` 之后的部分，例如 `/plugin/hello/a/b` → `a/b`，根路径为 `""`。
- 返回的字符串**必须用 malloc 分配**，由宿主调用 `oi_plugin_free` 释放。
- `out_ctype` 指向静态字符串。返回 `application/json; charset=utf-8` 时宿主**不再套页面模板**，
  适合做 AJAX 接口；否则宿主会把返回的 HTML 片段套进站点模板（带侧栏和顶栏），可直接用站点的 CSS 类：
  `card` / `btn` / `btn-sm` / `alert alert-success` / `empty-state` / `card-meta`。

### 4.2 宿主提供的回调

```c
const char* user_id();        // 当前用户 id，未登录为 ""
const char* user_name();
int         user_is_admin();
const char* plugin_id();

const char* kv_get(key);      // 不存在返回 ""
void        kv_set(key, value);
void        kv_del(key);

void        log(msg);         // 写入 data/plugins/plugins.log
long long   now();            // Unix 秒
long long   coins_balance();  // 未登录返回 -1
long long   coins_add(amount, reason);  // 返回新余额；会立刻落盘

int         subscribe(event, fn);
int         emit(event, payload);

const char* html_escape(s);
const char* url_decode(s);
const char* url_encode(s);
const char* form_value(body, key);   // 解析 application/x-www-form-urlencoded

// ---------- ABI 2：人与人 ----------
const char* users_json();                  // [{"id","name","rating"}, ...] 最多 300 个
const char* user_name_by_id(id);           // 不存在返回 ""
int         notify(userId, text, link);    // 站内私信（发送者 system），0 = 成功
const char* kv_get_other(pluginId, key);   // 只读访问其它插件的 KV（跨插件联动）
long long   coins_add_to(userId, amount, reason); // 给指定用户加减金币，返回新余额
```

> `html_escape` / `url_decode` / `url_encode` / `form_value` 返回的指针指向宿主内部缓冲区，
> **下一次调用同类函数前有效**，需要保留请立刻拷贝到 `std::string`。

### 4.3 调用约定与线程

- 全部函数使用 `extern "C"` + `__cdecl`（`OI_PLUGIN_EXPORT` / `OI_PLUGIN_CALL` 宏已封装）。
- 宿主是多线程的：**同一个插件可能被多个请求同时调用**。
  插件里共享的可变状态请自己加锁，或者干脆只依赖 `kv_*`（宿主已加锁）。
- 不要在自己的 DLL 里创建常驻线程去访问 host，宿主卸载后这些指针就失效了。

---

## 5. 存储

每个插件有独立的键值空间，保存在 `data/plugins/<id>.json`：

```json
{"k":"books:1001","v":"算法导论|CLRS|800|120|0|第 3 章|1001||2026-11-28"}
```

- 值是任意字符串（换行、Tab、引号都安全，宿主会转义）。
- 适合存小数据（配置、进度、战绩）。**不要**把大文件塞进来，文件类需求请用云盘。
- 建议 key 加前缀：`books:<uid>`、`game:<uid>`、`stats:<uid>`。

---

## 6. 事件总线（插件之间的联动）

```cpp
// 订阅（在 init 里）
H->subscribe("gomoku.finished", myCallback);

// 发布
H->emit("gomoku.finished", "{\"result\":\"你赢了\"}");
```

回调签名：

```cpp
static void myCallback(const char* event, const char* payload);
```

约定：

- 事件名统一用 `域.动作`：`gomoku.finished`、`go.finished`、`bookshelf.book_added`。
- `payload` 是一个 JSON 字符串（也可以放纯文本）。
- 回调里读到的 `user_id()` 是**触发方**的当前用户，可以直接写自己的 KV。
- 订阅方崩溃不会影响发布方，但请保持回调短小（跑在请求线程里）。

**内置示例**：五子棋、围棋结束时发布 `gomoku.finished` / `go.finished`；
书架订阅这两个事件，把最近一局显示在自己的页面底部。

---

## 7. 金币联动

```cpp
H->coins_add(10, "五子棋获胜");             // 当前用户
H->coins_add_to(userId, 10, "对局奖励");    // 任意用户（对局结算必备）
```

宿主会立刻修改用户金币并落盘，同时写一行日志到 `data/plugins/plugins.log`。
建议：奖励值写小（2~10），并在页面上明确告诉用户奖励规则。

---

## 7.5 人人对战：房间模型（推荐写法）

本站的三个内置插件都遵循同一套「房间」约定，照着写就能和它们互通观感：

```
KV 键名                    内容
rooms                      房间 id 列表（换行分隔，最多保留 60 个）
room:<id>                  host|guest|turn|status|board|...
myroom:<uid>               该用户当前所在的房间
stats:<uid>                战绩 "胜,负,平"
```

- `status`：`0` 等待对手 / `1` 对局中 / `2` 已结束
- `turn`：`1` = 房主（黑），`2` = 客队（白）；落子前必须校验「是不是你，且轮到你了」
- 创建房间 → 把链接发给朋友，或直接 `notify(对手, "邀请你…", "/plugin/xx?room=…")`
- 页面用 `setInterval` + `GET /plugin/<id>/state?room=…`（返回 `application/json`）做 2.5 秒轮询，
  只重绘棋盘，不整页刷新
- 结束时：给双方 `notify` 结果、`coins_add_to` 发奖、`emit("xx.finished", payload)` 广播

**跨插件联动示例**（五子棋/围棋页面显示对手最近在读的书）：

```cpp
std::string shelf = H->kv_get_other("bookshelf", ("books:" + oppId).c_str());
// shelf 形如 "算法导论|CLRS|800|...\n..."
```

这样「下棋」与「书架」天然连在一起，而不是三个孤立的玩具。

---

## 8. 静态资源

```
plugins/<id>/static/app.js   →   /plugin/<id>/static/app.js
plugins/<id>/static/logo.svg →   /plugin/<id>/static/logo.svg
```

宿主会做路径穿越检查（`..`、盘符、反斜杠一律 403），并自动设置 MIME。

---

## 9. 构建

**一键**：

```powershell
powershell -ExecutionPolicy Bypass -File tools\build_plugins.ps1
```

**手动**：

```powershell
g++ -std=c++11 -shared -O2 -I include plugins-src\hello.cpp -o plugins\hello\plugin.dll
```

⚠️ **不要**给插件加 `-static` / `-static-libstdc++`：那会让生成的 DLL 无法被宿主加载（`LoadLibrary` 返回 193）。
插件使用动态 STL 运行时，因此程序目录下需要有 `libstdc++-6.dll`、`libgcc_s_seh-1.dll`、`libwinpthread-1.dll`
（`build_plugins.ps1` 会自动从 MinGW 复制，主程序本身仍是全静态的，这几个 DLL 只给插件用）。

---

## 10. 排错

| 现象 | 原因 / 处理 |
| --- | --- |
| 管理页显示「LoadLibrary 失败（193）」 | 插件用了 `-static` 编译，去掉后重编 |
| 「LoadLibrary 失败（126）」 | 缺 `libstdc++-6.dll` 等运行时，跑一次 `build_plugins.ps1` |
| 「缺少导出函数」 | 五个导出函数名写错，或忘了 `OI_PLUGIN_EXPORT` |
| 「ABI 不匹配」 | 插件返回的 `oi_plugin_abi()` 不是 1 |
| 页面 404 / 跳回插件库 | `/plugin/<id>` 没有对应目录，或 `id` 与目录名不一致 |
| 插件崩溃 | 宿主不会跟着崩，但该请求会断开；看 `data/plugins/plugins.log` |
| 改了代码没生效 | 停用再启用，或点「↻ 重载全部」——**正在运行的 DLL 无法覆盖，先停用再编译** |

> 覆盖 `plugin.dll` 前记得先停用插件（Windows 会锁住已加载的 DLL）。

---

## 11. 安装 / 分发

1. 把插件目录整个拷进 `plugins/`（例如 `plugins/hello/`）；
2. 管理 → 插件管理 →「↻ 重载全部」；
3. 点「启用」。

卸载：点「停用」，再删除目录（可选）。

无需重启主程序。

---

## 12. 安全

插件是本机代码，拥有和主程序一样的权限：**只安装你信任的插件**。
宿主目前的保护是隔离崩溃、隔离存储、限制静态资源路径，不构成沙箱。

---

## 13. 内置插件

| 插件 | 路径 | 说明 |
| --- | --- | --- |
| 书架 `bookshelf` | `/plugin/bookshelf` | 藏书 / 进度 / 笔记；**公开书架**可互访、留言、推荐给好友；读完 +3 金币 |
| 五子棋 `gomoku` | `/plugin/gomoku` | **15×15 人人对战**：大厅 / 创建房间 / 挑战（站内信）/ 快速匹配 / 轮询同步；胜 +10、负 +2 |
| 围棋 `go` | `/plugin/go` | **9×9 人人对战**：同上，提子 / 禁自杀 / 打劫 / 停一手 / 数目；胜 +8、负 +3 |

三者互相联动：棋局结束会广播事件 → 书架显示「最近一局」；棋局页面会显示对手最近在读的书（`kv_get_other`）。
源码都在 `plugins-src/`，可以直接改。
