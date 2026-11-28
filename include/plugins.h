#ifndef OI_PLUGINS_H
#define OI_PLUGINS_H

#include <string>
#include <vector>
#include <map>
#include "plugin_api.h"

struct User;

// ============================================================
// 插件宿主
//   plugins/<id>/plugin.json   元数据（扁平 JSON）
//   plugins/<id>/plugin.dll    插件本体
//   plugins/<id>/static/...    静态资源，映射到 /plugin/<id>/static/...
//   data/plugins.json          启用状态（JSON Lines）
//   data/plugins/<id>.json     插件 KV 存储（JSON Lines）
// ============================================================
namespace plugins {

struct PluginInfo {
    std::string id;
    std::string name;
    std::string version;
    std::string author;
    std::string description;
    std::string icon;        // 导航图标（emoji）
    std::string navTitle;    // 空 = 不注册导航
    std::string navPath;     // 空 = /plugin/<id>
    std::string navGroup;    // learn / comm / ai / me / tools
    std::string dll;         // 默认 plugin.dll
    int abi = 0;
    bool enabled = false;
    bool loaded = false;
    std::string lastError;
    std::string dir;         // ./plugins/<id>
};

// 扫描 plugins/ 并加载已启用的插件（启动时调用一次）
void init();
// 重新扫描目录并重载全部插件
void reloadAll();

std::vector<PluginInfo> list();
PluginInfo* find(const std::string& id);

bool setEnabled(const std::string& id, bool enabled);  // 立即加载 / 卸载
bool reload(const std::string& id);

// 导航项（已启用且有 navTitle 的插件）
struct NavItem { std::string title, path, icon, group; };
std::vector<NavItem> navItems();

// 处理 /plugin/<id>/... 请求。
// 返回 true 表示已处理，结果写入 out（JSON 时 rawJson=true）
bool dispatch(const std::string& method, const std::string& path,
              const std::string& body, User* user,
              std::string& out, bool& rawJson, std::string& outTitle);

// 事件
void emit(const std::string& event, const std::string& payload);

// 给插件用的日志（也可被宿主调用）
void log(const std::string& msg);

} // namespace plugins

#endif
