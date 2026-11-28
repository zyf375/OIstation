#ifndef OI_PLUGIN_API_H
#define OI_PLUGIN_API_H

// ============================================================
// OIstation 插件 ABI v1
//
// 插件是一个 DLL，导出下面 5 个函数（都用 extern "C" + __cdecl）：
//   int   oi_plugin_abi(void)                 返回 OI_PLUGIN_ABI
//   int   oi_plugin_init(OIPluginHost* host)  初始化，保存 host 指针；返回 0 表示成功
//   char* oi_plugin_handle(const char* method, const char* sub,
//                          const char* query, const char* body,
//                          const char** out_ctype)
//                                             处理 /plugin/<id>/<sub> 请求，返回 HTML/JSON
//   void  oi_plugin_free(char* p)             释放 handle 返回的内存
//   void  oi_plugin_shutdown(void)            卸载前清理（可空实现）
//
// 约定：
//   · 返回的字符串必须用 malloc 分配，由宿主调用 oi_plugin_free 释放
//   · out_ctype 指向静态字符串，例如 "text/html; charset=utf-8" 或
//     "application/json; charset=utf-8"（后者宿主不再套页面模板）
//   · 本头文件不依赖主程序任何符号，插件可独立编译
// ============================================================

#ifdef _WIN32
#  define OI_PLUGIN_EXPORT extern "C" __declspec(dllexport)
#  define OI_PLUGIN_CALL __cdecl
#else
#  define OI_PLUGIN_EXPORT extern "C"
#  define OI_PLUGIN_CALL
#endif

#define OI_PLUGIN_ABI 2

typedef void (OI_PLUGIN_CALL *OIPluginEventFn)(const char* event, const char* payload);

typedef struct OIPluginHost {
    int abi;               // 宿主 ABI 版本

    // ---------- 当前请求（仅在 oi_plugin_handle 期间有效） ----------
    const char* (OI_PLUGIN_CALL *user_id)(void);        // 未登录返回 ""
    const char* (OI_PLUGIN_CALL *user_name)(void);
    int         (OI_PLUGIN_CALL *user_is_admin)(void);
    const char* (OI_PLUGIN_CALL *plugin_id)(void);

    // ---------- 插件私有键值存储（持久化到 data/plugins/<id>.json） ----------
    const char* (OI_PLUGIN_CALL *kv_get)(const char* key);            // 不存在返回 ""
    void        (OI_PLUGIN_CALL *kv_set)(const char* key, const char* value);
    void        (OI_PLUGIN_CALL *kv_del)(const char* key);

    // ---------- 共享服务 ----------
    void        (OI_PLUGIN_CALL *log)(const char* msg);               // 写 data/plugins/plugins.log
    long long   (OI_PLUGIN_CALL *now)(void);                          // Unix 秒
    long long   (OI_PLUGIN_CALL *coins_balance)(void);                // 当前用户金币，未登录返回 -1
    long long   (OI_PLUGIN_CALL *coins_add)(long long amount, const char* reason); // 返回新余额，失败 -1

    // ---------- 插件间事件总线 ----------
    // 事件名建议用 "域.动作"：gomoku.finished / bookshelf.book_added / go.finished
    int         (OI_PLUGIN_CALL *subscribe)(const char* event, OIPluginEventFn fn); // 0 = 成功
    int         (OI_PLUGIN_CALL *emit)(const char* event, const char* payload);     // 0 = 成功

    // ---------- 小工具（返回的内存在宿主内部，下一次调用前有效，勿 free） ----------
    const char* (OI_PLUGIN_CALL *html_escape)(const char* s);
    const char* (OI_PLUGIN_CALL *url_decode)(const char* s);
    const char* (OI_PLUGIN_CALL *url_encode)(const char* s);
    // 从 "a=1&b=2" 里取参数，不存在返回 ""
    const char* (OI_PLUGIN_CALL *form_value)(const char* body, const char* key);

    // ---------- ABI 2：人机 → 人与人 ----------
    // 最近活跃的用户列表 JSON：[{"id":"..","name":"..","rating":".."}, ...]
    const char* (OI_PLUGIN_CALL *users_json)(void);
    const char* (OI_PLUGIN_CALL *user_name_by_id)(const char* id);
    // 站内私信（发送者为 system），用于挑战 / 邀请 / 结果通知；返回 0 成功
    int         (OI_PLUGIN_CALL *notify)(const char* userId, const char* text, const char* link);
    // 只读访问其它插件的 KV（跨插件联动），不存在返回 ""
    const char* (OI_PLUGIN_CALL *kv_get_other)(const char* pluginId, const char* key);
    // 给指定用户加减金币（对局结算用），返回新余额，失败 -1
    long long   (OI_PLUGIN_CALL *coins_add_to)(const char* userId, long long amount, const char* reason);
} OIPluginHost;

#endif
