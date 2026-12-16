// LuaEngine.h - Lua 扩展宿主（E2/E3）
// 静态链接 LuaJIT（lua51.lib，绿色免依赖，无需外部 lua51.dll）
// 保留原版 config/ 目录 Lua 脚本生态；LuaJIT 兼容 Lua 5.1 API，性能优于官方 Lua
#pragma once

#include "stdafx.h"
#include "Command.h"
#include <string>
#include <mutex>

// LuaJIT 的 lua.h 无 extern "C" 保护，手动包裹保证 C 链接
// （静态链接：lua_* 符号由 lua51.lib 提供，由工程预构建 build_luajit.bat 生成）
extern "C" {
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
}
// Lua 5.1 中 lua_getglobal/lua_setglobal/lua_newtable 为宏，解除以便封装为成员函数
#undef lua_getglobal
#undef lua_setglobal
#undef lua_newtable

// 辅助：CString → UTF-8 std::string（供 Lua 字符串入栈）
inline std::string ToUtf8(const CString& s)
{
    std::string out;
    int len = ::WideCharToMultiByte(CP_UTF8, 0, s, s.GetLength(), NULL, 0,
                                    NULL, NULL);
    if (len > 0)
    {
        out.resize(len);
        ::WideCharToMultiByte(CP_UTF8, 0, s, s.GetLength(), &out[0], len,
                              NULL, NULL);
    }
    return out;
}



// LuaJIT 静态链接的全部所需函数指针（由工程预构建生成 lua51.lib 提供符号）
struct CLuaApi
{
    HMODULE hDll = NULL;   // 非空表示已绑定（静态链接下仅作标志）

    lua_State* (*luaL_newstate)(void) = NULL;
    void (*lua_close)(lua_State*) = NULL;
    void (*luaL_openlibs)(lua_State*) = NULL;
    int  (*luaL_loadbuffer)(lua_State*, const char*, size_t, const char*) = NULL;
    int  (*luaL_loadstring)(lua_State*, const char*) = NULL;
    int  (*luaL_loadfile)(lua_State*, const char*) = NULL;
    int  (*luaL_ref)(lua_State*, int) = NULL;
    void (*luaL_unref)(lua_State*, int, int) = NULL;
    void (*luaL_register)(lua_State*, const char*, const luaL_Reg*) = NULL;
    int  (*lua_next)(lua_State*, int) = NULL;

    int  (*lua_pcall)(lua_State*, int, int, int) = NULL;
    void (*luaL_traceback)(lua_State*, lua_State*, const char*, int) = NULL;   // 错误调用栈生成（errfunc）
    int  (*lua_gettop)(lua_State*) = NULL;
    void (*lua_settop)(lua_State*, int) = NULL;
    void (*lua_remove)(lua_State*, int) = NULL;
    void (*lua_insert)(lua_State*, int) = NULL;
    int  (*lua_type)(lua_State*, int) = NULL;

    void (*lua_pushcclosure)(lua_State*, lua_CFunction, int) = NULL;
    void (*lua_pushstring)(lua_State*, const char*) = NULL;
    void (*lua_pushinteger)(lua_State*, lua_Integer) = NULL;   // lua_Integer=ptrdiff_t
    void (*lua_pushnumber)(lua_State*, double) = NULL;
    void (*lua_pushboolean)(lua_State*, int) = NULL;
    void (*lua_pushnil)(lua_State*) = NULL;
    void (*lua_pushlightuserdata)(lua_State*, void*) = NULL;
    void (*lua_pushvalue)(lua_State*, int) = NULL;

    void (*lua_getfield)(lua_State*, int, const char*) = NULL;
    void (*lua_setfield)(lua_State*, int, const char*) = NULL;
    void (*lua_gettable)(lua_State*, int) = NULL;
    void (*lua_settable)(lua_State*, int) = NULL;

    lua_Integer (*lua_tointeger)(lua_State*, int) = NULL;
    double (*lua_tonumber)(lua_State*, int) = NULL;
    const char* (*lua_tolstring)(lua_State*, int, size_t*) = NULL;
    int  (*lua_toboolean)(lua_State*, int) = NULL;
    void* (*lua_touserdata)(lua_State*, int) = NULL;

    void (*lua_createtable)(lua_State*, int, int) = NULL;  // lua_newtable 的真实函数
    void (*lua_rawseti)(lua_State*, int, int) = NULL;
    void (*lua_rawgeti)(lua_State*, int, int) = NULL;

    int  (*luaL_error)(lua_State*, const char*, ...) = NULL;
    int  (*lua_error)(lua_State*) = NULL;

    // ---- 以下三个在 Lua 5.1 为宏（无函数符号），封装为成员函数 ----
    void lua_getglobal(lua_State* L, const char* s)
    { (this->lua_getfield)(L, LUA_GLOBALSINDEX, s); }
    void lua_setglobal(lua_State* L, const char* s)
    { (this->lua_setfield)(L, LUA_GLOBALSINDEX, s); }
    void lua_newtable(lua_State* L)
    { (this->lua_createtable)(L, 0, 0); }

    bool Load();   // 绑定内置 Lua 静态函数

    // 最近一次加载失败原因（供 UI 提示）。
    // 注意：主线程（加载/运行脚本）与 AddCmdDlg 的「Lua 测试线程」会并发读写，
    // CString 带引用计数且赋值/析构非原子，无保护并发会导致堆损坏。必须加锁访问。
    static CString LastErrText();
    static void SetLastErr(const CString& msg);
    static void ClearLastErr();

// 实现细节：仅允许通过上面三个访问器读写
private:
    static CString s_lastErr;
    static std::mutex s_lastErrMtx;
};

// Lua 引擎
class CLuaEngine
{
public:
    CLuaEngine() {}
    ~CLuaEngine() { Shutdown(); }

    // 返回 api 指针（供 LuaApi.cpp 使用）
    static CLuaApi& Api();

    // 初始化：加载 dll + 创建 state + 注册 API
    bool Init();
    // 释放
    void Shutdown();
    bool IsReady() const { return m_L != NULL; }
    // 标记为测试引擎：Init 时把写真实运行态的副作用 API 注册为 no-op
    void SetTestMode(bool b) { m_testMode = b; }

    // 执行脚本
    bool RunString(const CString& code);
    bool RunFile(const CString& path);

    // 执行 LuaEx\ALMRun.lua 主入口（原版约定，不再遍历 config 下脚本）
    bool LoadConfigScripts();   // 返回主脚本是否加载并执行成功（无脚本视为成功）

    // 调用全局钩子函数（无参）
    void CallHook(const char* hookName);

    // 调用 registry 中保存的 Lua 函数引用（addCommand 的 cmd=function 回调）
    bool CallRef(int ref, const CString& args = L"", int cmdId = 0);
    // 释放 registry 中的 Lua 函数引用（plugin_command 动态命令重建时释放旧 luaRef，防止泄漏）
    void ReleaseRef(int ref);

    // 调用 onUndefinedCommand（参数：命令名）
    // 调用 onUndefinedCommand（参数：命令名 + 用户输入参数，对齐原版双参）
    void CallUndefinedCommand(const CString& name, const CString& arg);

    // 用 Win32 GetEnvironmentVariable 替换 os.getenv（读进程环境块，见 .cpp 说明）
    void PatchOsGetenv();

    // 替换 dofile/loadfile 为编码感知版本（GBK 脚本统一转 UTF-8 后加载）
    void PatchLuaIo();

    // 检查脚本是否定义指定全局函数
    bool HasGlobalFunction(const char* name);
    // 若脚本定义全局 CmdCallFunc 则调用（命令执行钩子），返回是否已接管执行。
    // 参数为主程序预处理后的成品：exe（前缀已剥离/{%x}已替换/%VAR%已展开）、
    // args（参数串已替换展开）、workDir（已展开，空则已缺省推导）、show（normal/min/max/hide）
    bool CallCmdCallFunc(const CString& exe, const CString& args,
                          const CString& workDir, const CString& show);
    // CompareMode=2 自定义匹配钩子：调用全局 HookCompare(name, prefix)（原版命名），返回是否命中
    bool CallOnCompare(const CString& name, const CString& prefix);
    // 输入时调用全局 plugin_command(name) 生成动态命令；返回生成的条数
    int CallPluginCommand(const CString& name, std::vector<CCommand>& out);

    lua_State* L() { return m_L; }

private:
    // 注入环境变量为 Lua 全局（系统环境变量 + ALMRun 内置变量）
    void InjectEnvironment();
    lua_State* m_L = NULL;
    bool m_testMode = false;   // 测试引擎：禁用写真实运行态的副作用 API
};

// 把原版约定的内置变量写入 OS 进程环境块（SetEnvironmentVariable + _tputenv），
// 使通过 ALMRun 启动的子进程（cmd 等）都能继承；由 wWinMain 启动早期调用
void ALMRunInjectBuiltinEnv();
