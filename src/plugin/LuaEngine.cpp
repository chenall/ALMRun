// LuaEngine.cpp - Lua 宿主实现（静态链接 LuaJIT）
#include "stdafx.h"
#include "LuaEngine.h"
#include "SystemServices.h"

#include <string>
#include <vector>
#include <cstring>

// LuaApi.cpp 提供的注册函数
void ALMRun_RegisterApis(lua_State* L, CLuaApi& api, bool sideEffects = true);

namespace
{
    // 返回栈顶字符串错误信息，并记录到 CLuaApi::s_lastErr
    CString LuaError(lua_State* L, CLuaApi& api)
    {
        CString msg;
        if (api.lua_type(L, -1) == LUA_TSTRING)
        {
            size_t len = 0;
            const char* s = api.lua_tolstring(L, -1, &len);
            if (s)
                msg = CString(s, (int)len);
        }
        else
        {
            msg = _T("(未知错误)");
        }
        api.lua_settop(L, 0);
        CLuaApi::SetLastErr(msg);   // 记录最近错误，供 UI 提示
        return msg;
    }

    // 错误处理函数：把回调错误消息补上完整调用栈（lua_pcall 的 errfunc）
    static int l_traceback_c(lua_State* L)
    {
        // 注：取 upvalue 必须先拿到 CLuaApi*，故此处只能用裸 lua_touserdata（与 l_os_getenv_c 一致）
        CLuaApi* a = (CLuaApi*)lua_touserdata(L, lua_upvalueindex(1));
        const char* msg = a ? a->lua_tolstring(L, 1, NULL) : NULL;
        if (!msg)
            msg = "(error object is not a string)";
        if (a)
            a->luaL_traceback(L, L, msg, 1);   // 追加标准 stack traceback，压栈返回
        else
            lua_pushstring(L, msg);            // 防御：无 CLuaApi 时降级返回原始消息（正常不触发）
        return 1;
    }

    // 自定义 os.getenv：用 Win32 GetEnvironmentVariable（进程环境块）实现。
    // 原因：LuaJIT(lua51.lib) 与主程序各自维护一份 CRT 环境缓存 _environ，
    // C 标准库 getenv / _tputenv 只作用于各自的那份，导致 os.getenv 读不到
    // 主程序 SetEnvironmentVariable 写入的内置变量。改为读进程环境块则全局共享。
    static int l_os_getenv_c(lua_State* L)
    {
        CLuaApi* a = (CLuaApi*)lua_touserdata(L, lua_upvalueindex(1));
        if (!a)
        {
            lua_pushnil(L);
            return 1;
        }
        const char* name = a->lua_tolstring(L, 1, NULL);
        if (!name || !*name)
        {
            a->lua_pushnil(L);
            return 1;
        }
        // UTF-8 -> UTF-16
        int wlen = ::MultiByteToWideChar(CP_UTF8, 0, name, -1, NULL, 0);
        if (wlen <= 0)
        {
            a->lua_pushnil(L);
            return 1;
        }
        std::wstring wname(wlen, 0);
        ::MultiByteToWideChar(CP_UTF8, 0, name, -1, &wname[0], wlen);
        // 读取进程环境块
        DWORD len = ::GetEnvironmentVariableW(wname.c_str(), NULL, 0);
        if (len == 0)
        {
            a->lua_pushnil(L);
            return 1;
        }
        std::wstring val(len, 0);
        DWORD got = ::GetEnvironmentVariableW(wname.c_str(), &val[0], len);
        if (got == 0)
        {
            a->lua_pushnil(L);
            return 1;
        }
        val.resize(got);
        // UTF-16 -> UTF-8
        int ulen = ::WideCharToMultiByte(CP_UTF8, 0, val.c_str(),
                                         (int)val.size(), NULL, 0, NULL, NULL);
        if (ulen <= 0)
        {
            a->lua_pushnil(L);
            return 1;
        }
        std::string uval(ulen, 0);
        ::WideCharToMultiByte(CP_UTF8, 0, val.c_str(), (int)val.size(),
                              &uval[0], ulen, NULL, NULL);
        a->lua_pushstring(L, uval.c_str());
        return 1;
    }
    // 判断字节序列是否为合法 UTF-8（决定按 UTF-8 原样还是按本地代码页转码）
    bool IsValidUtf8(const char* s, size_t n)
    {
        size_t i = 0;
        while (i < n)
        {
            unsigned char c = (unsigned char)s[i];
            if (c < 0x80)
            {
                ++i;
                continue;
            }
            int need;
            if ((c & 0xE0) == 0xC0) need = 1;
            else if ((c & 0xF0) == 0xE0) need = 2;
            else if ((c & 0xF8) == 0xF0) need = 3;
            else return false;
            if (i + need >= n) return false;   // 后续字节不足
            for (int k = 1; k <= need; ++k)
                if (((unsigned char)s[i + k] & 0xC0) != 0x80) return false;
            i += need + 1;
        }
        return true;
    }

    // 读取 Lua 源文件并规范化为 UTF-8 字节串（去 BOM；GBK/ANSI 自动转 UTF-8）
    bool ReadLuaSource(const CString& path, std::string& utf8)
    {
        HANDLE h = ::CreateFile(path, GENERIC_READ, FILE_SHARE_READ, NULL,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h == INVALID_HANDLE_VALUE)
            return false;
        DWORD sz = ::GetFileSize(h, NULL);
        if (sz == 0)
        {
            ::CloseHandle(h);
            utf8.clear();
            return true;
        }
        if (sz == INVALID_FILE_SIZE)
        {
            ::CloseHandle(h);
            return false;
        }
        std::vector<char> buf(sz);
        DWORD rd = 0;
        BOOL ok = ::ReadFile(h, &buf[0], sz, &rd, NULL);
        ::CloseHandle(h);
        if (!ok || rd != sz)
            return false;
        size_t n = rd;
        // 去掉 UTF-8 BOM
        if (n >= 3 && (unsigned char)buf[0] == 0xEF &&
            (unsigned char)buf[1] == 0xBB && (unsigned char)buf[2] == 0xBF)
        {
            n -= 3;
            memmove(&buf[0], &buf[3], n);
        }
        // 合法 UTF-8 原样使用
        if (IsValidUtf8(&buf[0], n))
        {
            utf8.assign(&buf[0], n);
            return true;
        }
        // 否则按本地代码页（中文系统=GBK/CP936）转 UTF-8
        int wlen = ::MultiByteToWideChar(CP_ACP, 0, &buf[0], (int)n, NULL, 0);
        if (wlen <= 0)
        {
            utf8.assign(&buf[0], n);   // 转换失败：原样字节（尽力而为）
            return true;
        }
        std::wstring w(wlen, 0);
        ::MultiByteToWideChar(CP_ACP, 0, &buf[0], (int)n, &w[0], wlen);
        int ulen = ::WideCharToMultiByte(CP_UTF8, 0, w.c_str(), wlen,
                                         NULL, 0, NULL, NULL);
        utf8.resize(ulen > 0 ? ulen : 0);
        if (ulen > 0)
            ::WideCharToMultiByte(CP_UTF8, 0, w.c_str(), wlen,
                                  &utf8[0], ulen, NULL, NULL);
        return true;
    }

    // UTF-8 字节串 → CString（UTF-16）
    CString Utf8ToCString(const char* s, size_t n)
    {
        if (!s || n == 0)
            return CString();
        int len = ::MultiByteToWideChar(CP_UTF8, 0, s, (int)n, NULL, 0);
        if (len <= 0)
            return CString(s);
        CString out;
        ::MultiByteToWideChar(CP_UTF8, 0, s, (int)n, out.GetBuffer(len), len);
        out.ReleaseBuffer(len);   // 显式长度，避免无终止符时 _tcslen 越界读
        return out;
    }

    // dofile 编码感知版：读取（GBK→UTF-8）→ 编译 → 执行，返回脚本返回值
    static int l_dofile_c(lua_State* L)
    {
        CLuaApi* a = (CLuaApi*)lua_touserdata(L, lua_upvalueindex(1));
        if (!a)
            return 0;
        size_t plen = 0;
        const char* p = a->lua_tolstring(L, 1, &plen);
        if (!p)
        {
            a->lua_pushstring(L, "dofile: file name expected");
            return a->lua_error(L);
        }
        CString path = Utf8ToCString(p, plen);
        std::string utf8;
        if (!ReadLuaSource(path, utf8))
        {
            CString err;
            err.Format(_T("dofile: cannot open %s"), (LPCTSTR)path);
            path.Empty();   // 显式释放，lua_error 走 longjmp 会跳过栈对象析构
            a->lua_pushstring(L, ToUtf8(err).c_str());
            return a->lua_error(L);
        }
        std::string chunkName = ToUtf8(path);
        if (a->luaL_loadbuffer(L, utf8.data(), utf8.size(), chunkName.c_str()) != 0)
        {
            std::string().swap(utf8);    // 释放堆缓冲，避免 longjmp 泄漏
            std::string().swap(chunkName);
            return a->lua_error(L);   // 编译错误信息已在栈顶，直接抛
        }
        DbgLog(_T("[LUA] dofile: '%ls' (%d bytes)\n"), (LPCTSTR)path, (int)utf8.size());
        // 执行失败时必须重新抛出：若直接返回栈顶，错误信息会被当成"脚本返回值"
        // 交给调用方，导致脚本里的错误被静默吞掉。
        if (a->lua_pcall(L, 0, LUA_MULTRET, 0) != 0)
        {
            path.Empty();   // 同上：longjmp 前显式释放，避免泄漏
            std::string().swap(utf8);
            std::string().swap(chunkName);
            return a->lua_error(L);
        }
        // 返回值为脚本 return 的值个数：此时栈上仍保留第 1 个参数（文件名），
        // 必须减掉，否则调用方会多收到一个 filename（且值错位）。
        return a->lua_gettop(L) - 1;
    }

    // loadfile 编码感知版：读取（GBK→UTF-8）→ 编译为函数返回（不执行）
    static int l_loadfile_c(lua_State* L)
    {
        CLuaApi* a = (CLuaApi*)lua_touserdata(L, lua_upvalueindex(1));
        if (!a)
        {
            lua_pushnil(L);
            return 1;
        }
        size_t plen = 0;
        const char* p = a->lua_tolstring(L, 1, &plen);
        if (!p)
        {
            a->lua_pushnil(L);
            a->lua_pushstring(L, "loadfile: file name expected");
            return 2;
        }
        CString path = Utf8ToCString(p, plen);
        std::string utf8;
        if (!ReadLuaSource(path, utf8))
        {
            a->lua_pushnil(L);
            CString err;
            err.Format(_T("cannot open %s"), (LPCTSTR)path);
            a->lua_pushstring(L, ToUtf8(err).c_str());
            return 2;
        }
        std::string chunkName = ToUtf8(path);
        DbgLog(_T("[LUA] loadfile: '%ls' (%d bytes)\n"), (LPCTSTR)path, (int)utf8.size());
        if (a->luaL_loadbuffer(L, utf8.data(), utf8.size(), chunkName.c_str()) != 0)
        {
            // 栈顶为错误信息；整理成 nil, errmsg
            a->lua_pushnil(L);
            a->lua_insert(L, -2);
            return 2;
        }
        return 1;   // 返回编译好的函数
    }

}

CString CLuaApi::s_lastErr;
std::mutex CLuaApi::s_lastErrMtx;

CString CLuaApi::LastErrText()
{
    std::lock_guard<std::mutex> lk(s_lastErrMtx);
    return s_lastErr;
}

void CLuaApi::SetLastErr(const CString& msg)
{
    std::lock_guard<std::mutex> lk(s_lastErrMtx);
    s_lastErr = msg;
}

void CLuaApi::ClearLastErr()
{
    std::lock_guard<std::mutex> lk(s_lastErrMtx);
    s_lastErr.Empty();
}

bool CLuaApi::Load()
{
    if (hDll)
        return true;
    ClearLastErr();

    // 静态链接 LuaJIT：函数指针直接绑定 lua51.lib 提供的符号，无需运行时查找
#define BIND(name) do { name = &::name; } while (0)
    BIND(luaL_newstate);
    BIND(lua_close);
    BIND(luaL_openlibs);
    BIND(luaL_loadbuffer);
    BIND(luaL_loadstring);
    BIND(luaL_loadfile);
    BIND(luaL_ref);
    BIND(luaL_unref);
    BIND(luaL_register);
    BIND(lua_next);
    BIND(lua_pcall);
    BIND(luaL_traceback);
    BIND(lua_gettop);
    BIND(lua_settop);
    BIND(lua_remove);
    BIND(lua_type);
    BIND(lua_pushcclosure);
    BIND(lua_pushstring);
    BIND(lua_pushinteger);
    BIND(lua_pushnumber);
    BIND(lua_pushboolean);
    BIND(lua_pushnil);
    BIND(lua_pushlightuserdata);
    BIND(lua_pushvalue);
    BIND(lua_getfield);
    BIND(lua_setfield);
    BIND(lua_gettable);
    BIND(lua_settable);
    BIND(lua_tointeger);
    BIND(lua_tonumber);
    BIND(lua_tolstring);
    BIND(lua_toboolean);
    BIND(lua_touserdata);
    BIND(lua_createtable);
    BIND(lua_rawseti);
    BIND(lua_rawgeti);
    BIND(luaL_error);
    BIND(lua_error);
    BIND(lua_insert);
#undef BIND

    hDll = (HMODULE)1;   // 标记已初始化
    DbgLog(_T("[LUA] LuaJIT (static) ready\n"));
    return true;
}

CLuaApi& CLuaEngine::Api()
{
    static CLuaApi s_api;
    return s_api;
}

bool CLuaEngine::Init()
{
    if (m_L)
        return true;

    CLuaApi& api = Api();
    if (!api.Load())
        return false;

    m_L = api.luaL_newstate();
    if (!m_L)
    {
        CLuaApi::SetLastErr(_T("Lua 状态创建失败"));
        DbgLog(_T("[LUA] luaL_newstate failed\n"));
        return false;
    }
    DbgLog(_T("[LUA] lua state created\n"));
    api.luaL_openlibs(m_L);

    // 注册 ALMRun API（测试引擎 m_testMode=true 时禁用副作用 API）
    ALMRun_RegisterApis(m_L, api, !m_testMode);

    // 注入环境变量为 Lua 全局（脚本可直接用 ALMRUN_HOME/Desktop/系统变量等）
    InjectEnvironment();

    // 用 Win32 版替换 os.getenv（读进程环境块，见 l_os_getenv_c 说明）
    PatchOsGetenv();

    // 替换 dofile/loadfile 为编码感知版本（GBK 脚本统一转 UTF-8 后加载）
    PatchLuaIo();

    return true;
}

void CLuaEngine::Shutdown()
{
    if (m_L)
    {
        CLuaApi& api = Api();
        if (api.lua_close)
            api.lua_close(m_L);
        m_L = NULL;
    }
}

bool CLuaEngine::RunString(const CString& code)
{
    if (!m_L)
        return false;
    CLuaApi& api = Api();
    std::string s = ToUtf8(code);
    if (api.luaL_loadstring(m_L, s.c_str()) != 0)
    {
        CString err = LuaError(m_L, api);
        DbgLog(_T("[LUA] load error: %ls\n"), (LPCTSTR)err);
        return false;
    }
    if (api.lua_pcall(m_L, 0, 0, 0) != 0)
    {
        CString err = LuaError(m_L, api);
        DbgLog(_T("[LUA] exec error: %ls\n"), (LPCTSTR)err);
        return false;
    }
    return true;
}

bool CLuaEngine::RunFile(const CString& path)
{
    if (!m_L)
        return false;
    CLuaApi& api = Api();
    std::string utf8;
    if (!ReadLuaSource(path, utf8))
    {
        DbgLog(_T("[LUA] file read error: %ls\n"), (LPCTSTR)path);
        return false;
    }
    std::string p = ToUtf8(path);
    if (api.luaL_loadbuffer(m_L, utf8.data(), utf8.size(), p.c_str()) != 0)
    {
        CString err = LuaError(m_L, api);
        DbgLog(_T("[LUA] file load error: %ls\n"), (LPCTSTR)err);
        return false;
    }
    if (api.lua_pcall(m_L, 0, 0, 0) != 0)
    {
        CString err = LuaError(m_L, api);
        DbgLog(_T("[LUA] file exec error: %ls\n"), (LPCTSTR)err);
        return false;
    }
    DbgLog(_T("[LUA] runFile ok: '%ls' (%d bytes)\n"), (LPCTSTR)path, (int)utf8.size());
    return true;
}

bool CLuaEngine::LoadConfigScripts()
{
    if (!m_L)
        return false;
    // 原版入口约定：只执行 exe 目录\LuaEx\ALMRun.lua（其它扩展脚本由它内部加载）
    TCHAR dir[MAX_PATH] = { 0 };
    ::GetModuleFileName(NULL, dir, MAX_PATH);
    CString exeDir(dir);
    int p = exeDir.ReverseFind(_T('\\'));
    if (p >= 0)
        exeDir = exeDir.Left(p);
    // 双重保险：脚本及内部相对路径加载以 exe 目录为基准。
    // 即便外部把 CWD 改走（如某些三方 API 的副作用），加载前强制归位。
    ::SetCurrentDirectory(exeDir);
    CString mainScript = exeDir + _T("\\LuaEx\\ALMRun.lua");
    if (::GetFileAttributes(mainScript) == INVALID_FILE_ATTRIBUTES)
        return true;   // 无主入口脚本：视为成功（无需加载，不算失败）
    return RunFile(mainScript);   // 返回脚本是否加载并执行成功
}

// ---- 内置变量的公共数据（OS 环境块 / Lua 全局表两处注入共用）----

// 特殊文件夹变量表：%Desktop%/%Programs%/%CommonDesktop%/%CommonPrograms%
struct BuiltinFolder { const char* name; int csidl; };
const BuiltinFolder kBuiltinFolders[] =
{
    { "Desktop",        CSIDL_DESKTOPDIRECTORY },
    { "Programs",       CSIDL_PROGRAMS },
    { "CommonDesktop",  CSIDL_COMMON_DESKTOPDIRECTORY },
    { "CommonPrograms", CSIDL_COMMON_PROGRAMS },
};

// ALMRUN_SYS 取值：原生架构 x64/x86
CString NativeArchString()
{
    SYSTEM_INFO si;
    ::GetNativeSystemInfo(&si);
    return si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64
               ? CString(_T("x64")) : CString(_T("x86"));
}

// 把原版约定的内置变量写入 OS 进程环境块（SetEnvironmentVariable + _tputenv），
// 使通过 ALMRun 启动的子进程（cmd 等）都能继承；由 wWinMain 启动早期无条件调用，
// 与 Lua 引擎初始化解耦（启动程序走 C++ ShellExecute，与 Lua 无关）
void ALMRunInjectBuiltinEnv()
{
    auto setEnv = [](const char* name, const CString& value) {
        CString wideName = CString(name);
        ::SetEnvironmentVariable(wideName, value.GetString());
        _tputenv(wideName + _T("=") + value);
    };
    CString home = SystemServices::AppHome();
    setEnv("ALMRUN_HOME", home);
    setEnv("ALMRUN_DRIVE", home.Left(2));
    setEnv("ALMRUN_ROOT", home);
    setEnv("ALMRUN_EXPLORER", _T("explorer"));
    // 原版全局：配置目录（= exe 目录；ALMRun.lua 加载器用它做
    // "_开头文件过滤" 的偏移基准，缺失会导致 sample 脚本加载中断）
    setEnv("ALMRUN_CONFIG_PATH", home);

    // ALMRUN_SYS → 原生架构 x64/x86
    setEnv("ALMRUN_SYS", NativeArchString());

    for (const BuiltinFolder& f : kBuiltinFolders)
    {
        TCHAR buf[MAX_PATH] = { 0 };
        if (::SHGetFolderPath(NULL, f.csidl, NULL,
                              SHGFP_TYPE_CURRENT, buf) == S_OK)
            setEnv(f.name, buf);
    }
}

// 内置变量写入 Lua 全局表 _G（脚本可直接访问）；OS 进程环境块部分
// 由 ALMRunInjectBuiltinEnv 在 wWinMain 早期负责，与 Lua 解耦
void CLuaEngine::InjectEnvironment()
{
    if (!m_L)
        return;
    CLuaApi& api = Api();

    auto setGlobal = [&](const char* name, const CString& value) {
        api.lua_pushstring(m_L, ToUtf8(value).c_str());
        api.lua_setglobal(m_L, name);
    };
    CString home = SystemServices::AppHome();
    setGlobal("ALMRUN_HOME", home);
    setGlobal("ALMRUN_DRIVE", home.Left(2));
    setGlobal("ALMRUN_ROOT", home);
    setGlobal("ALMRUN_EXPLORER", _T("explorer"));
    // 原版全局：配置目录（ALMRun.lua:22 加载器依赖；缺失 = #nil 报错，
    // xpcall 吞掉后 sample 下所有用户脚本不再加载）
    setGlobal("ALMRUN_CONFIG_PATH", home);

    setGlobal("ALMRUN_SYS", NativeArchString());

    for (const BuiltinFolder& f : kBuiltinFolders)
    {
        TCHAR buf[MAX_PATH] = { 0 };
        if (::SHGetFolderPath(NULL, f.csidl, NULL,
                              SHGFP_TYPE_CURRENT, buf) == S_OK)
            setGlobal(f.name, buf);
    }

    // ---- 原版兼容的整数常量 ----
    // CMDS_FLAG_ALTRUN：原版 MerryCommand.h 定义 #define CMDS_FLAG_ALTRUN 8，
    // 而 MerryLua.cpp:91 注入 Lua 时用的是 (CMDS_FLAG_ALTRUN >> 3) 即 1，
    // 原版脚本（dist/LuaEx/base.lua:214）据此写
    //   AddCommand{ ..., flags = bit.bor(CMDS_FLAG_ALTRUN, bit.lshift(i,1)) }
    // 未注入时该常量为 nil，bit.bor 会报 "bad argument #1 to 'bor'"。
    // 注：WTL 版 addCommand 不处理 flags 字段（传入即忽略，见 README），
    // 此处仅补常量使原版脚本可正常加载。
    api.lua_pushinteger(m_L, 1);
    api.lua_setglobal(m_L, "CMDS_FLAG_ALTRUN");
}

// 用 Win32 GetEnvironmentVariable 替换 os.getenv（读进程环境块，全局共享）
void CLuaEngine::PatchOsGetenv()
{
    if (!m_L)
        return;
    CLuaApi& api = Api();
    api.lua_getglobal(m_L, "os");
    if (api.lua_type(m_L, -1) != LUA_TTABLE)
    {
        api.lua_settop(m_L, 0);
        return;
    }
    // os.getenv = l_os_getenv_c（upvalue 1 = CLuaApi*）
    api.lua_pushlightuserdata(m_L, &api);
    api.lua_pushcclosure(m_L, l_os_getenv_c, 1);
    api.lua_setfield(m_L, -2, "getenv");
    api.lua_settop(m_L, 0);
}

// 替换 dofile/loadfile 为编码感知版本（GBK 脚本统一转 UTF-8 后加载，对齐原版 wxConvLocal）
void CLuaEngine::PatchLuaIo()
{
    if (!m_L)
        return;
    CLuaApi& api = Api();
    api.lua_pushlightuserdata(m_L, &api);
    api.lua_pushcclosure(m_L, l_dofile_c, 1);
    api.lua_setglobal(m_L, "dofile");

    api.lua_pushlightuserdata(m_L, &api);
    api.lua_pushcclosure(m_L, l_loadfile_c, 1);
    api.lua_setglobal(m_L, "loadfile");
    api.lua_settop(m_L, 0);
}

void CLuaEngine::CallHook(const char* hookName)
{
    if (!m_L)
        return;
    CLuaApi& api = Api();
    api.lua_getglobal(m_L, hookName);
    if (api.lua_type(m_L, -1) == LUA_TFUNCTION)
    {
        if (api.lua_pcall(m_L, 0, 0, 0) != 0)
        {
            // LuaError 内部会 lua_settop(L, 0)，栈在此已归零
            CString err = LuaError(m_L, api);
            DbgLog(_T("[LUA] hook '%hs' failed:\n%ls\n"), hookName, (LPCTSTR)err);
            return;
        }
    }
    // 无论是否命中函数，栈都必须归零：pcall 返回的错误对象会残留在主状态栈上，
    // 累积后污染后续所有 Lua 调用的参数位置。
    api.lua_settop(m_L, 0);
}

void CLuaEngine::ReleaseRef(int ref)
{
    if (!m_L || ref <= 0)
        return;
    CLuaApi& api = Api();
    api.luaL_unref(m_L, LUA_REGISTRYINDEX, ref);
}

bool CLuaEngine::CallRef(int ref, const CString& args, int cmdId)
{
    if (!m_L || ref <= 0)
        return false;
    CLuaApi& api = Api();
    api.lua_rawgeti(m_L, LUA_REGISTRYINDEX, ref);
    if (api.lua_type(m_L, -1) != LUA_TFUNCTION)
    {
        api.lua_pop(m_L, 1);
        return false;
    }
    // 对齐原版：命令回调签名 function(args, cmdID)，传 3 参数（第 3 个为预留标志位）
    // 压入 luaL_traceback 作为 errfunc：错误消息自动附带完整调用栈，便于定位
    int base = api.lua_gettop(m_L);              // 函数当前位于 base
    api.lua_pushlightuserdata(m_L, &api);        // upvalue = CLuaApi*
    api.lua_pushcclosure(m_L, l_traceback_c, 1); // 压 traceback 包装函数
    api.lua_insert(m_L, base);                   // 插到函数之下：栈 [.., traceback, func]
    std::string sArgs = ToUtf8(args);
    api.lua_pushstring(m_L, sArgs.c_str());
    api.lua_pushnumber(m_L, cmdId);
    api.lua_pushnumber(m_L, 0);
    if (api.lua_pcall(m_L, 3, 1, base) != 0)     // errfunc = base（traceback 所在位置）
    {
        CString err = LuaError(m_L, api);
        DbgLog(_T("[LUA] addCommand callback failed:\n%ls\n"), (LPCTSTR)err);
        api.lua_settop(m_L, 0);
        return false;
    }
    api.lua_remove(m_L, base);   // 弹掉 traceback 包装函数
    api.lua_pop(m_L, 1);         // 弹掉返回值（PID，当前不使用）
    return true;
}

void CLuaEngine::CallUndefinedCommand(const CString& name, const CString& arg)
{
    if (!m_L)
        return;
    CLuaApi& api = Api();
    api.lua_getglobal(m_L, "onUndefinedCommand");
    if (api.lua_type(m_L, -1) == LUA_TFUNCTION)
    {
        std::string s1 = ToUtf8(name);
        std::string s2 = ToUtf8(arg);
        api.lua_pushstring(m_L, s1.c_str());
        api.lua_pushstring(m_L, s2.c_str());
        if (api.lua_pcall(m_L, 2, 0, 0) != 0)
        {
            // 原实现静默吞错：既不记录也不清栈，错误对象会永久残留主状态栈。
            // LuaError 内部会 lua_settop(L, 0)，栈在此已归零。
            CString err = LuaError(m_L, api);
            DbgLog(_T("[LUA] onUndefinedCommand('%ls') failed:\n%ls\n"),
                   (LPCTSTR)name, (LPCTSTR)err);
            return;
        }
    }
    // 无论是否命中函数，栈都必须归零（pcall 失败时的错误对象不能再留在栈上）
    api.lua_settop(m_L, 0);
}


bool CLuaEngine::HasGlobalFunction(const char* name)
{
    if (!m_L)
        return false;
    CLuaApi& api = Api();
    api.lua_getglobal(m_L, name);
    bool isFn = (api.lua_type(m_L, -1) == LUA_TFUNCTION);
    api.lua_settop(m_L, 0);
    return isFn;
}

// 若脚本定义全局 CmdCallFunc 则调用（命令执行钩子）。
// 传入主程序预处理后的成品（exe/args/workDir/show），脚本接管则自行执行，
// 返回 true 表示已接管（调用方不再走 C++ ExecutePrepared）
bool CLuaEngine::CallCmdCallFunc(const CString& exe, const CString& args,
                                 const CString& workDir, const CString& show)
{
    if (!m_L)
        return false;
    CLuaApi& api = Api();
    api.lua_getglobal(m_L, "CmdCallFunc");
    if (api.lua_type(m_L, -1) != LUA_TFUNCTION)
    {
        api.lua_settop(m_L, 0);
        return false;
    }
    std::string s1 = ToUtf8(exe);
    std::string s2 = ToUtf8(args);
    std::string s3 = ToUtf8(workDir);
    std::string s4 = ToUtf8(show);
    api.lua_pushstring(m_L, s1.c_str());
    api.lua_pushstring(m_L, s2.c_str());
    api.lua_pushstring(m_L, s3.c_str());
    api.lua_pushstring(m_L, s4.c_str());
    if (api.lua_pcall(m_L, 4, 1, 0) != 0)
    {
        CString err = LuaError(m_L, api);
        DbgLog(_T("[LUA] CmdCallFunc failed: %ls\n"), (LPCTSTR)err);
        api.lua_settop(m_L, 0);
        return true;   // 即便出错也视为已接管（避免接管失败后二次执行）
    }
    api.lua_settop(m_L, 0);
    return true;
}

// CompareMode=2 自定义匹配钩子：调用全局 HookCompare(name, prefix)（原版命名），返回是否命中
bool CLuaEngine::CallOnCompare(const CString& name, const CString& prefix)
{
    if (!m_L)
        return false;
    CLuaApi& api = Api();
    api.lua_getglobal(m_L, "HookCompare");   // 原版 CompareMode=2 比较钩子全局名
    if (api.lua_type(m_L, -1) != LUA_TFUNCTION)
    {
        api.lua_settop(m_L, 0);
        return false;
    }
    std::string s1 = ToUtf8(name);
    std::string s2 = ToUtf8(prefix);
    api.lua_pushstring(m_L, s1.c_str());
    api.lua_pushstring(m_L, s2.c_str());
    bool hit = false;
    if (api.lua_pcall(m_L, 2, 1, 0) == 0)
        hit = (api.lua_toboolean(m_L, -1) != 0);
    api.lua_settop(m_L, 0);
    return hit;
}

// 输入时调用全局 plugin_command(name) 生成动态命令（对齐原版 GetPluginCmd）
// 返回表：每项 { name=, desc=, cmd=<字符串|函数> }；生成命令追加到 out
int CLuaEngine::CallPluginCommand(const CString& name, std::vector<CCommand>& out)
{
    if (!m_L)
        return 0;
    CLuaApi& api = Api();
    const size_t nBefore = out.size();   // R2-P2-4：记录调用前条数，用于返回本次 plugin_command 新增命令数
    api.lua_getglobal(m_L, "plugin_command");
    if (api.lua_type(m_L, -1) != LUA_TFUNCTION)
    {
        api.lua_settop(m_L, 0);
        return 0;
    }
    std::string s = ToUtf8(name);
    api.lua_pushstring(m_L, s.c_str());
    if (api.lua_pcall(m_L, 1, 1, 0) != 0)
    {
        CString err = LuaError(m_L, api);
        DbgLog(_T("[LUA] plugin_command failed: %ls\n"), (LPCTSTR)err);
        return 0;
    }
    if (api.lua_type(m_L, -1) != LUA_TTABLE)
    {
        api.lua_settop(m_L, 0);
        return 0;
    }
    // 遍历返回表：key -> { name, desc, cmd }
    api.lua_pushnil(m_L);
    while (api.lua_next(m_L, -2) != 0)
    {
        if (api.lua_type(m_L, -1) == LUA_TTABLE)
        {
            CCommand c;
            c.group = _T("插件");
            // name
            api.lua_getfield(m_L, -1, "name");
            if (api.lua_type(m_L, -1) == LUA_TSTRING)
            {
                const char* s2 = api.lua_tolstring(m_L, -1, NULL);
                if (s2) { int ln2 = ::MultiByteToWideChar(CP_UTF8, 0, s2, -1, NULL, 0);
                          if (ln2 > 0) { ::MultiByteToWideChar(CP_UTF8, 0, s2, -1, c.name.GetBuffer(ln2), ln2); c.name.ReleaseBuffer(); } }
            }
            api.lua_pop(m_L, 1);
            // desc
            api.lua_getfield(m_L, -1, "desc");
            if (api.lua_type(m_L, -1) == LUA_TSTRING)
            {
                const char* s2 = api.lua_tolstring(m_L, -1, NULL);
                if (s2) { int ln2 = ::MultiByteToWideChar(CP_UTF8, 0, s2, -1, NULL, 0);
                          if (ln2 > 0) { ::MultiByteToWideChar(CP_UTF8, 0, s2, -1, c.desc.GetBuffer(ln2), ln2); c.desc.ReleaseBuffer(); } }
            }
            api.lua_pop(m_L, 1);
            // cmd：字符串 -> path；函数 -> luaRef
            api.lua_getfield(m_L, -1, "cmd");
            if (api.lua_type(m_L, -1) == LUA_TFUNCTION)
                c.luaRef = api.luaL_ref(m_L, LUA_REGISTRYINDEX);   // 函数入 registry 并弹出
            else
            {
                const char* s2 = api.lua_tolstring(m_L, -1, NULL);
                if (s2) { int ln2 = ::MultiByteToWideChar(CP_UTF8, 0, s2, -1, NULL, 0);
                          if (ln2 > 0) { ::MultiByteToWideChar(CP_UTF8, 0, s2, -1, c.path.GetBuffer(ln2), ln2); c.path.ReleaseBuffer(); } }
                api.lua_pop(m_L, 1);
            }
            if (c.name.IsEmpty())
                c.name = c.path.IsEmpty() ? CString(_T("(插件命令)")) : c.path;
            out.push_back(c);
        }
        api.lua_pop(m_L, 1);   // pop value（保留 key）
    }
    api.lua_settop(m_L, 0);
    return (int)(out.size() - nBefore);   // R2-P2-4：返回本次 plugin_command 新增的命令条数
}