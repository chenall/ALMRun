// PluginHost.cpp - 外置插件宿主实现
#include "stdafx.h"
#include "PluginHost.h"
#include "IniUtil.h"
#include "Command.h"
#include "MainFrame.h"
#include "AppMessages.h"   // WM_ALMRUN_PLUGIN_RESCAN（轮询线程 → 主线程消息）
#include "DebugLog.h"

#include <algorithm>   // std::stable_sort（QueryPlugins 按 score 稳定合并）
#include <chrono>      // WatchLoop 轮询周期（std::this_thread::sleep_for）

// ------------------------------------------------------------------
// AlmrunExtCmd 处理辅助（v3 版本强绑定：宿主按 sizeof 定长遍历数组）
// ------------------------------------------------------------------
namespace {

// 颜色工具：提亮（k∈[0,1]，朝白混合）/ 判定是否为深色背景
static COLORREF LightenColor(COLORREF c, float k)
{
    int r = (int)(GetRValue(c) + (255 - GetRValue(c)) * k);
    int g = (int)(GetGValue(c) + (255 - GetGValue(c)) * k);
    int b = (int)(GetBValue(c) + (255 - GetBValue(c)) * k);
    return RGB(r, g, b);
}
static bool IsDarkColor(COLORREF c)
{
    // 感知亮度（ITU-R BT.601）阈值，低于即视为"深色背景"
    int lum = (int)(0.299 * GetRValue(c) + 0.587 * GetGValue(c) + 0.114 * GetBValue(c));
    return lum < 90;
}

// AlmrunExtCmd → CCommand（会话内存命令；回调命令 path 为空）
CCommand ExtCmdToCommand(const AlmrunExtCmd& ec, const wchar_t* pluginName)
{
    CCommand cmd;
    cmd.name = ec.name;
    if (ec.desc != NULL)  cmd.desc  = ec.desc;
    if (ec.path != NULL)  cmd.path  = ec.path;
    if (ec.args != NULL)  cmd.args  = ec.args;
    cmd.extPlugin     = pluginName;
    cmd.extCmdId      = ec.id;
    cmd.fromExtPlugin = true;
    cmd.autoScan      = true;   // 会话内存命令：命令管理器/SaveCommands 跳过
    cmd.dbId          = -1;     // 不落库（与 autoScan 命令一致）
    return cmd;
}

// PCF_QUERY 本轮采纳上限（防插件一次性返回海量项拖慢过滤）
const int kQueryMaxPerPlugin = 16;   // 单个 QUERY 插件
const int kQueryMaxTotal     = 48;   // 全部 QUERY 插件合并后

}   // namespace

CPluginHost& CPluginHost::Get()
{
    // 注意：不能叫 s_host —— Windows SDK inaddr.h（BSD 遗留）有宏
    // #define s_host S_un.S_un_b.s_b2，会把它替换成 in_addr 联合体成员路径
    static CPluginHost s_instance;
    return s_instance;
}

// ------------------------------------------------------------------
// 宿主服务表（AlmrunHostApi）——转发到 CMainFrame / 本类
// ------------------------------------------------------------------

HWND WINAPI CPluginHost::cbMainWnd(AlmrunHostCtx /*ctx*/)
{
    return Get().m_hMainWnd;
}

BOOL WINAPI CPluginHost::cbExecGesture(AlmrunHostCtx /*ctx*/, const wchar_t* seq)
{
    CMainFrame* mf = g_pMainFrame;
    if (mf == NULL || seq == NULL || seq[0] == 0)
        return FALSE;
    return mf->ExecGestureRoute(seq) ? TRUE : FALSE;
}

BOOL WINAPI CPluginHost::cbHintGesture(AlmrunHostCtx /*ctx*/, const wchar_t* seq,
                                       wchar_t* buf, DWORD cchBuf)
{
    CMainFrame* mf = g_pMainFrame;
    if (mf == NULL || seq == NULL || buf == NULL || cchBuf == 0)
        return FALSE;
    const CString hint = mf->FindGestureHint(seq);
    if (hint.IsEmpty())
        return FALSE;
    _tcsncpy_s(buf, cchBuf, hint, _TRUNCATE);
    return TRUE;
}

int WINAPI CPluginHost::cbGetPluginInt(AlmrunHostCtx /*ctx*/, const wchar_t* pluginName,
                                       const wchar_t* section, const wchar_t* key,
                                       int defVal)
{
    if (pluginName == NULL || section == NULL || key == NULL)
        return defVal;
    wchar_t dir[MAX_PATH] = { 0 };
    Get().cbGetPluginDataDir(NULL, pluginName, dir, MAX_PATH);
    if (dir[0] == 0)
        return defVal;
    CString ini(dir);
    ini += pluginName;
    ini += _T(".ini");
    return ::IniReadInt(section, key, defVal, ini);
}

void WINAPI CPluginHost::cbLog(AlmrunHostCtx /*ctx*/, const wchar_t* msg)
{
    DbgLog(_T("[PLUGIN] %s\n"), msg ? msg : L"(null)");
}

void WINAPI CPluginHost::cbGetPluginDataDir(AlmrunHostCtx /*ctx*/,
                                            const wchar_t* pluginName,
                                            wchar_t* buf, DWORD cchBuf)
{
    if (buf == NULL || cchBuf == 0)
        return;
    buf[0] = 0;
    TCHAR exeDir[MAX_PATH] = { 0 };
    ::GetModuleFileName(NULL, exeDir, MAX_PATH);
    LPTSTR slash = _tcsrchr(exeDir, _T('\\'));
    if (slash != NULL)
        *slash = 0;
    _sntprintf_s(buf, cchBuf, _TRUNCATE,
                 _T("%s\\plugins\\%s\\"), exeDir, pluginName ? pluginName : L"");
}

// 必须是 CPluginHost 的成员函数：这里取的是类私有静态成员的地址，
// 文件级静态函数（非类作用域）无法访问 -> C2248。
AlmrunHostApiT CPluginHost::MakeHostApi()
{
    AlmrunHostApiT api;
    memset(&api, 0, sizeof(api));
    api.apiVer          = ALMRUN_PLUGIN_API_VER;
    api.MainWnd         = &CPluginHost::cbMainWnd;
    api.ExecGesture     = &CPluginHost::cbExecGesture;
    api.HintGesture     = &CPluginHost::cbHintGesture;
    api.GetPluginInt    = &CPluginHost::cbGetPluginInt;
    api.Log             = &CPluginHost::cbLog;
    api.GetPluginDataDir= &CPluginHost::cbGetPluginDataDir;
    return api;
}

// ------------------------------------------------------------------
// 加载 / 卸载 / 分发
// ------------------------------------------------------------------

void CPluginHost::LoadAll(HWND hMainWnd)
{
    m_hMainWnd = hMainWnd;
    m_status.clear();   // 每次重扫重建状态表

    if (m_safeMode)
    {
        cbLog(NULL, L"safe-mode: plugin loading skipped");
        return;
    }

    wchar_t dir[MAX_PATH] = { 0 };
    cbGetPluginDataDir(NULL, L"", dir, MAX_PATH);   // exe\plugins\ 目录
    CString pattern(dir);
    pattern += _T("*");

    WIN32_FIND_DATA fd = { 0 };
    HANDLE hFind = ::FindFirstFile(pattern, &fd);
    if (hFind == INVALID_HANDLE_VALUE)
        return;
    do
    {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0)
            continue;
        if (fd.cFileName[0] == _T('.'))
            continue;

        CString name = fd.cFileName;

        // 插件目录必须含 <目录名>.dll；其它子目录（数据/临时目录等）静默跳过
        CString dllPath(dir);
        dllPath += name;
        dllPath += _T("\\");
        dllPath += name;
        dllPath += _T(".dll");
        if (::GetFileAttributes(dllPath) == INVALID_FILE_ATTRIBUTES)
            continue;

        if (!IsPluginEnabled(name))
        {
            UpdateStatus(name, false, false, 0, NULL);   // 记录：禁用
            cbLog(NULL, (CString(L"disabled: ") + name).GetString());
            continue;
        }

        CString err;   // 失败原因（记录给状态表 / UI）
        HMODULE hLib = ::LoadLibrary(dllPath);
        if (hLib == NULL)
        {
            err.Format(L"LoadLibrary 失败 (err=%u)", ::GetLastError());
            cbLog(NULL, (CString(L"load failed: ") + name +
                         L" (" + err + L")").GetString());
            UpdateStatus(name, true, false, 0, err);
            continue;
        }
        PFN_AlmrunGetPlugin pfn = (PFN_AlmrunGetPlugin)
            ::GetProcAddress(hLib, "AlmrunGetPlugin");
        if (pfn == NULL)
        {
            err = L"无 AlmrunGetPlugin 导出";
            cbLog(NULL, (CString(L"skip: ") + name + L" has no AlmrunGetPlugin export").GetString());
            ::FreeLibrary(hLib);
            UpdateStatus(name, true, false, 0, err);
            continue;
        }
        AlmrunPluginApi* api = pfn();
        if (api == NULL || api->Init == NULL || api->Apply == NULL ||
            api->Shutdown == NULL || api->kinds == 0)
        {
            err = L"api 描述符无效 (entry/kinds)";
            cbLog(NULL, (CString(L"skip: ") + name +
                         L" invalid api descriptor (entry/kinds)").GetString());
            ::FreeLibrary(hLib);
            UpdateStatus(name, true, false, 0, err);
            continue;
        }

        // 版本强绑定（v3）：插件 apiVer 必须 == 宿主契约版本。同仓同版构建，
        // 不做范围协商、不兼容旧二进制；错配直接拒载并提示重编。
        const DWORD apiVer = api->apiVer;
        if (apiVer != ALMRUN_PLUGIN_API_VER)
        {
            err.Format(L"api 版本 %u 与宿主契约 v%u 不匹配（插件需与宿主同版重编）",
                       apiVer, (unsigned)ALMRUN_PLUGIN_API_VER);
            cbLog(NULL, (CString(L"skip: ") + name + L" apiVer=" +
                         err.GetString()).GetString());
            ::FreeLibrary(hLib);
            UpdateStatus(name, true, false, 0, err);
            continue;
        }
        const DWORD pluginVer = (DWORD)api->pluginVer;

        // 能力位按指针完整性裁剪：声明了能力但入口缺失的，去掉该能力位并告警
        // （插件仍以剩余能力加载，不整体拒载）。
        DWORD kinds = api->kinds;
        if ((kinds & ALMRUN_PCF_CONFIG) && api->ShowConfig == NULL)
        {
            cbLog(NULL, (CString(L"warning: ") + api->name +
                         L" declares CONFIG but ShowConfig is NULL").GetString());
            kinds &= ~ALMRUN_PCF_CONFIG;
        }
        if ((kinds & ALMRUN_PCF_GESTURE) && api->RecordGesture == NULL)
        {
            cbLog(NULL, (CString(L"warning: ") + api->name +
                         L" declares GESTURE but RecordGesture is NULL").GetString());
            kinds &= ~ALMRUN_PCF_GESTURE;
        }
        if ((kinds & ALMRUN_PCF_COMMANDS) &&
            (api->GetCommands == NULL || api->ExecuteCommand == NULL))
        {
            cbLog(NULL, (CString(L"warning: ") + api->name +
                         L" declares COMMANDS but GetCommands/ExecuteCommand is NULL").GetString());
            kinds &= ~ALMRUN_PCF_COMMANDS;
        }
        if ((kinds & ALMRUN_PCF_QUERY) && api->Query == NULL)
        {
            cbLog(NULL, (CString(L"warning: ") + api->name +
                         L" declares QUERY but Query entry missing").GetString());
            kinds &= ~ALMRUN_PCF_QUERY;
        }
        if ((kinds & ALMRUN_PCF_PAGE) && api->CreateConfigPage == NULL)
        {
            cbLog(NULL, (CString(L"warning: ") + api->name +
                         L" declares PAGE but CreateConfigPage entry missing").GetString());
            kinds &= ~ALMRUN_PCF_PAGE;
        }
        if (kinds == 0)
        {
            err = L"能力位被裁剪为 0（声明了能力但入口缺失）";
            cbLog(NULL, (CString(L"skip: ") + name +
                         L" kinds trimmed to 0").GetString());
            ::FreeLibrary(hLib);
            UpdateStatus(name, true, false, 0, err);
            continue;
        }

        static AlmrunHostApiT s_hostApi = MakeHostApi();
        if (!api->Init(api, &s_hostApi, this))
        {
            err = L"Init 返回 FALSE";
            cbLog(NULL, (CString(L"skip: ") + api->displayName +
                         L" Init returned FALSE").GetString());
            ::FreeLibrary(hLib);
            UpdateStatus(name, true, false, 0, err);
            continue;
        }

        Plugin p;
        p.hLib      = hLib;
        p.api       = api;
        p.kinds     = kinds;
        p.apiVer    = apiVer;
        p.pluginVer = pluginVer;
        m_plugins.push_back(p);
        UpdateStatus(name, true, true, kinds, NULL, apiVer, pluginVer);
        cbLog(NULL, (CString(L"loaded: ") + api->displayName).GetString());
    } while (::FindNextFile(hFind, &fd));
    ::FindClose(hFind);

    RefreshCachedConfig();
    ApplyAll();
}

void CPluginHost::UnloadAll()
{
    for (size_t i = 0; i < m_plugins.size(); ++i)
    {
        m_plugins[i].api->Shutdown();
        ::FreeLibrary(m_plugins[i].hLib);
    }
    m_plugins.clear();
    m_hMainWnd = NULL;
}

void CPluginHost::ApplyAll()
{
    for (size_t i = 0; i < m_plugins.size(); ++i)
        m_plugins[i].api->Apply();
    RefreshCachedConfig();
}

CPluginHost::Plugin* CPluginHost::Find(const wchar_t* name)
{
    for (size_t i = 0; i < m_plugins.size(); ++i)
    {
        if (wcscmp(m_plugins[i].api->name, name) == 0)
            return &m_plugins[i];
    }
    return NULL;
}

bool CPluginHost::HasPlugin(const wchar_t* name) const
{
    return const_cast<CPluginHost*>(this)->Find(name) != NULL;
}

bool CPluginHost::ShowConfig(const wchar_t* name, HWND parent)
{
    Plugin* p = Find(name);
    if (p == NULL || (p->kinds & ALMRUN_PCF_CONFIG) == 0)
        return false;
    // 插件在调用内同步弹模态配置对话框：期间抑制自动 Rescan，防 FreeLibrary 正在
    // 执行 DoModal 的模块（对话框消息循环会泵出 WM_ALMRUN_PLUGIN_RESCAN）。
    SetUiBusy(true);
    p->api->ShowConfig(parent);
    SetUiBusy(false);
    return true;
}

size_t CPluginHost::GetConfigPlugins(std::vector<CString>& names,
                                     std::vector<CString>& displays) const
{
    names.clear();
    displays.clear();
    for (size_t i = 0; i < m_plugins.size(); ++i)
    {
        if ((m_plugins[i].kinds & ALMRUN_PCF_CONFIG) == 0)
            continue;
        names.push_back(m_plugins[i].api->name ? m_plugins[i].api->name : L"");
        displays.push_back(m_plugins[i].api->displayName
                           ? m_plugins[i].api->displayName
                           : (m_plugins[i].api->name ? m_plugins[i].api->name : L""));
    }
    return names.size();
}

size_t CPluginHost::GetConfigPages(std::vector<CString>& names,
                                   std::vector<CString>& displays) const
{
    names.clear();
    displays.clear();
    for (size_t i = 0; i < m_plugins.size(); ++i)
    {
        const Plugin& p = m_plugins[i];
        if ((p.kinds & ALMRUN_PCF_PAGE) == 0)
            continue;
        names.push_back(p.api->name ? p.api->name : L"");
        displays.push_back(p.api->displayName
                           ? p.api->displayName
                           : (p.api->name ? p.api->name : L""));
    }
    return names.size();
}

bool CPluginHost::CreateConfigPage(const wchar_t* name, HWND hwndPage)
{
    Plugin* p = Find(name);
    if (p == NULL || (p->kinds & ALMRUN_PCF_PAGE) == 0 ||
        p->api->CreateConfigPage == NULL || hwndPage == NULL)
        return false;
    // 宿主主题板（只读；仅本次调用有效，插件如需持久应自行拷贝）
    const CTheme& t = Theme::Get();
    AlmrunPageTheme theme;
    // 插件页背景：主窗口输入区用 t.bg（深色皮肤下近乎黑）。若直接把 t.bg 当作
    // 设置页背景，页面会整片发黑、难以辨认（用户反馈"全黑"）。这里把背景提亮到
    // 可读的面板灰，仅作用于插件页（不改动 Theme::Get() 与主窗口外观）。
    COLORREF pageBg = t.bg;
    if (IsDarkColor(pageBg))
        pageBg = LightenColor(pageBg, 0.20f);
    theme.bg      = pageBg;
    theme.bgPanel = LightenColor(pageBg, 0.10f);  // 页内输入/面板比页面背景再提亮一点
    theme.text    = t.text;
    theme.textDim = t.textDim;
    return p->api->CreateConfigPage(hwndPage, &theme) != FALSE;
}

bool CPluginHost::RecordGesture(const wchar_t* name, HWND parent, CString& out)
{
    Plugin* p = Find(name);
    if (p == NULL || (p->kinds & ALMRUN_PCF_GESTURE) == 0)
        return false;
    wchar_t buf[64] = { 0 };
    // 录制在插件内同步跑全屏捕获循环：期间抑制自动 Rescan（同 ShowConfig 理由）
    SetUiBusy(true);
    const BOOL ok = p->api->RecordGesture(parent, buf, 64);
    SetUiBusy(false);
    if (!ok)
        return false;
    out = buf;
    return true;
}

void CPluginHost::CollectExtCommands(std::vector<CCommand>& out)
{
    out.clear();
    for (size_t i = 0; i < m_plugins.size(); ++i)
    {
        Plugin& p = m_plugins[i];
        if ((p.kinds & ALMRUN_PCF_COMMANDS) == 0)
            continue;
        const AlmrunExtCmd* items = NULL;
        DWORD n = p.api->GetCommands(&items);
        if (n > 0 && items == NULL)
        {
            cbLog(NULL, (CString(L"warning: ") + p.api->name +
                         L" GetCommands returned count with NULL items").GetString());
            continue;
        }
        int added = 0;
        const AlmrunExtCmd* it = items;   // v3 强绑定：按 sizeof(AlmrunExtCmd) 定长步进
        for (DWORD k = 0; k < n && it != NULL; ++k, ++it)
        {
            if (it->id == NULL || it->id[0] == 0 ||
                it->name == NULL || it->name[0] == 0)
            {
                cbLog(NULL, (CString(L"warning: ") + p.api->name +
                             L" ext command missing id/name, skipped").GetString());
                continue;
            }
            out.push_back(std::move(ExtCmdToCommand(*it, p.api->name)));
            ++added;
        }
        if (added > 0)
        {
            CString msg;
            msg.Format(L"commands: %s provided %d", p.api->name, added);
            cbLog(NULL, msg.GetString());
        }
    }
}

bool CPluginHost::ExecuteExtCommand(const wchar_t* pluginName, const wchar_t* cmdId)
{
    Plugin* p = Find(pluginName);
    // QUERY 插件也可能提供回调命令（path 为空），故分发入口对 COMMANDS/QUERY
    // 两种提供者一视同仁（ExecuteCommand 非空由加载时指针裁剪保证）。
    if (p == NULL ||
        (p->kinds & (ALMRUN_PCF_COMMANDS | ALMRUN_PCF_QUERY)) == 0 ||
        cmdId == NULL || cmdId[0] == 0 || p->api->ExecuteCommand == NULL)
        return false;
    return p->api->ExecuteCommand(cmdId) != FALSE;
}

int CPluginHost::QueryPlugins(const wchar_t* text, std::vector<CCommand>& out)
{
    out.clear();
    if (text == NULL || text[0] == 0 || m_plugins.empty())
        return 0;

    struct Scored { int score; CCommand cmd; };
    std::vector<Scored> gathered;
    int responders = 0;

    for (size_t i = 0; i < m_plugins.size(); ++i)
    {
        Plugin& p = m_plugins[i];
        if ((p.kinds & ALMRUN_PCF_QUERY) == 0 || p.api->Query == NULL)
            continue;
        const AlmrunExtCmd* items = NULL;
        if (!p.api->Query(text, &items) || items == NULL)
            continue;                 // 无命中：合法，不弹日志（输入时避免噪音）
        ++responders;
        int added = 0;
        const AlmrunExtCmd* it = items;   // 哨兵（id==NULL）结尾，无需计数
        while (it != NULL && added < kQueryMaxPerPlugin)
        {
            if (it->id == NULL)           // 哨兵条目：数组结束
                break;
            if (it->id[0] == 0 || it->name == NULL || it->name[0] == 0)
            {
                ++it;                     // 损坏项：跳过继续
                continue;
            }
            Scored s;
            s.score = it->score;
            s.cmd   = ExtCmdToCommand(*it, p.api->name);
            gathered.push_back(std::move(s));
            ++added;
            ++it;
        }
        // 达到上限说明插件返回超量：截断（不弹日志，过滤路径保持安静）
    }

    // 跨插件按 score 降序稳定合并：同分保持插件声明序（stable_sort）。
    std::stable_sort(gathered.begin(), gathered.end(),
        [](const Scored& a, const Scored& b) { return a.score > b.score; });
    const size_t take = gathered.size() < (size_t)kQueryMaxTotal
                            ? gathered.size() : (size_t)kQueryMaxTotal;
    for (size_t i = 0; i < take; ++i)
        out.push_back(std::move(gathered[i].cmd));
    return responders;
}

void CPluginHost::RefreshCachedConfig()
{
    // 路由层（FindGestureTarget 宽松前缀匹配）需要手势 MatchMode —— 由宿主
    // 代读插件 ini（GetPluginInt），插件无需反向导出配置访问器。
    m_gestureMatchMode = cbGetPluginInt(NULL, L"gesture", L"gesture",
                                        L"MatchMode", 0) != 0 ? 1 : 0;
}

// ------------------------------------------------------------------
// 插件可管理性（启用位 / safe-mode / 状态表）
// ------------------------------------------------------------------

// 启用位存放在宿主 ALMRun.ini 的 [plugins] 段（key = 插件目录名）：
// 与插件自持配置（plugins\<name>\<name>.ini）分离，宿主主导启停。
bool CPluginHost::IsPluginEnabled(const wchar_t* name) const
{
    if (name == NULL || name[0] == 0)
        return false;
    return ::IniReadInt(_T("plugins"), name, 1,
                        CCommandManager::GetConfigIniPath()) != 0;
}

bool CPluginHost::SetPluginEnabled(const wchar_t* name, bool enabled)
{
    if (name == NULL || name[0] == 0)
        return false;
    const bool cur = IsPluginEnabled(name);
    if (cur == enabled)
        return false;   // 无变化：不写盘、不置脏
    ::IniWriteInt(_T("plugins"), name, enabled ? 1 : 0,
                  CCommandManager::GetConfigIniPathForWrite());
    m_pluginConfigDirty = true;
    return true;
}

bool CPluginHost::IsPluginLoaded(const wchar_t* name) const
{
    return const_cast<CPluginHost*>(this)->Find(name) != NULL;
}

bool CPluginHost::ReloadIfDirty(HWND hMainWnd)
{
    if (!m_pluginConfigDirty)
    {
        ApplyAll();   // 无启停变更：维持原语义（配置变化只 Apply）
        return false;
    }
    cbLog(NULL, L"plugin enable bits changed: reloading all plugins");
    // 先取句柄再 UnloadAll：UnloadAll 会把 m_hMainWnd 清空
    HWND h = hMainWnd ? hMainWnd : m_hMainWnd.load();
    UnloadAll();
    LoadAll(h);
    m_pluginConfigDirty = false;
    SyncRescanBaseline();   // 启用位已变化：同步签名基线，避免自动 Rescan 误报一轮
    return true;
}

void CPluginHost::UpdateStatus(const wchar_t* name, bool enabled, bool loaded,
                               DWORD kinds, const wchar_t* error,
                               DWORD apiVer, DWORD pluginVer)
{
    if (name == NULL || name[0] == 0)
        return;
    CString errText = error ? CString(error) : CString();
    for (size_t i = 0; i < m_status.size(); ++i)
    {
        if (m_status[i].name.Compare(name) == 0)
        {
            m_status[i].enabled   = enabled;
            m_status[i].loaded    = loaded;
            m_status[i].kinds     = kinds;
            m_status[i].error     = errText;
            m_status[i].apiVer    = apiVer;
            m_status[i].pluginVer = pluginVer;
            if (loaded)   // 刚加载成功：补上显示名
            {
                Plugin* p = Find(name);
                if (p && p->api->displayName && p->api->displayName[0])
                    m_status[i].displayName = p->api->displayName;
            }
            return;
        }
    }
    // 新条目：加载成功的补显示名，否则留空（UI 用目录名兜底）
    CPluginStatus st;
    st.name        = name;
    st.displayName = name;   // 兜底：目录名即稳定标识
    st.enabled     = enabled;
    st.loaded      = loaded;
    st.kinds       = kinds;
    st.error       = errText;
    st.apiVer      = apiVer;
    st.pluginVer   = pluginVer;
    if (loaded)
    {
        Plugin* p = Find(name);
        if (p && p->api->displayName && p->api->displayName[0])
            st.displayName = p->api->displayName;
    }
    m_status.push_back(st);
}

// ------------------------------------------------------------------
// 运行时 Rescan（Phase 3）：plugins 目录轮询 + 主线程自动装卸
// ------------------------------------------------------------------
//
// 为什么轮询而不是 FindFirstChangeNotification：根目录监听收不到子目录内
// <name>.dll 被替换的事件（目录句柄只报告本级），递归监听要随插件增删维护
// 多个句柄；轮询「目录名 + 启用位 + dll 尺寸/写入时间」的清单签名简单、覆盖
// 增删改全部场景，成本可忽略（每次枚举几个目录 + 读几个文件属性）。
//
// 线程归属：轮询线程只做文件系统快照（绝不动插件 API）；装卸全部经
// WM_ALMRUN_PLUGIN_RESCAN 回到主线程执行（契约要求插件回调在主线程）。

// 插件清单签名：plugins\<name>\<name>.dll 存在才计入（与 LoadAll 同规则）。
// 条目 = 目录名 | [plugins] 启用位 | 文件尺寸 | 写入时间；目录序由
// FindFirstFile 保证稳定，可作为整体字符串比较。
std::string CPluginHost::BuildPluginSignature()
{
    std::string sig;
    wchar_t dir[MAX_PATH] = { 0 };
    cbGetPluginDataDir(NULL, L"", dir, MAX_PATH);
    CString pattern(dir);
    pattern += _T("*");
    WIN32_FIND_DATA fd = { 0 };
    HANDLE hFind = ::FindFirstFile(pattern, &fd);
    if (hFind == INVALID_HANDLE_VALUE)
        return sig;
    do
    {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0)
            continue;
        if (fd.cFileName[0] == _T('.'))
            continue;
        CString name = fd.cFileName;
        CString dll(dir);
        dll += name;
        dll += _T("\\");
        dll += name;
        dll += _T(".dll");
        WIN32_FILE_ATTRIBUTE_DATA ad = { 0 };
        if (!::GetFileAttributesEx(dll, GetFileExInfoStandard, &ad))
            continue;   // 无 <目录名>.dll：非插件目录，不进签名
        const int enabled = IsPluginEnabled(name) ? 1 : 0;
        CStringA line;
        line.Format("%ls|%d|%u|%u|%u|%u\n",
                    (LPCWSTR)name, enabled,
                    (unsigned)ad.nFileSizeLow, (unsigned)ad.nFileSizeHigh,
                    (unsigned)ad.ftLastWriteTime.dwLowDateTime,
                    (unsigned)ad.ftLastWriteTime.dwHighDateTime);
        sig += line;
    } while (::FindNextFile(hFind, &fd));
    ::FindClose(hFind);
    return sig;
}

// 以当前清单同步基线（成功 LoadAll/ReloadIfDirty 后调用）。
void CPluginHost::SyncRescanBaseline()
{
    std::lock_guard<std::mutex> lk(m_sigMtx);
    m_loadedSig = BuildPluginSignature();
    m_rescanPending = false;
}

void CPluginHost::StartAutoRescan()
{
    if (m_safeMode || m_watchRunning.load())
        return;   // safe-mode 不加载插件，也无须监听
    SyncRescanBaseline();   // 以当前加载态为基线（LoadAll 之后调用）
    m_watchRunning = true;
    m_watchThread = std::thread(&CPluginHost::WatchThreadEntry, this);
    cbLog(NULL, L"auto-rescan: watcher started");
}

void CPluginHost::StopAutoRescan()
{
    if (!m_watchRunning.load())
        return;
    m_watchRunning = false;
    if (m_watchThread.joinable())
        m_watchThread.join();
    std::lock_guard<std::mutex> lk(m_sigMtx);
    m_rescanPending = false;
}

unsigned __stdcall CPluginHost::WatchThreadEntry(void* p)
{
    reinterpret_cast<CPluginHost*>(p)->WatchLoop();
    return 0;
}

void CPluginHost::WatchLoop()
{
    std::string last;        // 上次观测到的签名
    int stableTicks = 0;     // 签名连续不变的轮询周期数（去抖）
    while (m_watchRunning.load())
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(m_watchIntervalMs));
        if (!m_watchRunning.load())
            break;
        const std::string cur = BuildPluginSignature();
        std::string loaded;
        bool pending = false;
        {
            std::lock_guard<std::mutex> lk(m_sigMtx);
            loaded = m_loadedSig;
            pending = m_rescanPending;
        }
        // 去抖：变化需连续稳定 2 个周期才上报（容忍复制 dll 的中间态/半成品）
        if (cur != last)
        {
            last = cur;
            stableTicks = 0;
        }
        else if (stableTicks < 2)
        {
            ++stableTicks;
        }
        if (!pending && stableTicks >= 2 && cur != loaded)
        {
            {
                std::lock_guard<std::mutex> lk(m_sigMtx);
                m_rescanPending = true;
            }
            const HWND h = m_hMainWnd.load();
            if (h != NULL && ::IsWindow(h))
                ::PostMessage(h, WM_ALMRUN_PLUGIN_RESCAN, 0, 0);
        }
    }
}

// 主线程：WM_ALMRUN_PLUGIN_RESCAN 处理器。签名有变化 → UnloadAll+LoadAll。
// 模态 UI 占用期间（SetUiBusy true）跳过：避免把正弹着配置对话框的插件模块
// FreeLibrary；清 pending 后由轮询线程下一稳定周期自动重新上报（重试）。
bool CPluginHost::RescanPlugins(HWND hMainWnd)
{
    if (m_safeMode)
        return false;
    const std::string cur = BuildPluginSignature();
    {
        std::lock_guard<std::mutex> lk(m_sigMtx);
        if (cur == m_loadedSig)
        {
            m_rescanPending = false;   // 与基线一致（重复消息/上次已重载）：无事可做
            return false;
        }
        if (m_uiBusy > 0)
        {
            m_rescanPending = false;   // 对话框开着：本次跳过，下一周期自动重试
            return false;
        }
    }
    cbLog(NULL, L"auto-rescan: plugin inventory changed, reloading");
    const HWND h = hMainWnd ? hMainWnd : m_hMainWnd.load();
    UnloadAll();
    LoadAll(h);
    SyncRescanBaseline();
    return true;
}
