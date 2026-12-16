// // // // // // // Command.cpp - 命令模型实现
#include "stdafx.h"
#include "Command.h"
#include "SystemServices.h"
#include "LegacyCompat.h"
#include "AppMessages.h"
#include "GestureSeq.h"    // GestureToArrows（手势查重提示用）

#include <set>

CCommandManager::CCommandManager()
{
}

CString CCommandManager::GetConfigDir()
{
    // 配置目录 = exe 所在目录（绿色免安装）
    TCHAR szPath[MAX_PATH] = { 0 };
    ::GetModuleFileName(NULL, szPath, MAX_PATH);
    CString dir(szPath);
    int pos = dir.ReverseFind(_T('\\'));
    if (pos >= 0)
        dir = dir.Left(pos);
    return dir;
}

CString CCommandManager::GetConfigIniPath()
{
    // ALMRun.ini 优先读 exe\config，其次 exe 根目录（兼容旧部署）
    CString exeDir = GetConfigDir();
    CString cfgDir = exeDir + _T("\\config");
    CString cfgIni = cfgDir + _T("\\ALMRun.ini");
    if (::GetFileAttributes(cfgIni) != INVALID_FILE_ATTRIBUTES)
        return cfgIni;
    CString exeIni = exeDir + _T("\\ALMRun.ini");
    if (::GetFileAttributes(exeIni) != INVALID_FILE_ATTRIBUTES)
        return exeIni;
    return cfgIni;   // 新部署默认 config 目录
}

CString CCommandManager::GetConfigIniPathForWrite()
{
    // ALMRun.ini 写入 exe\config（自动创建 config 目录）
    CString exeDir = GetConfigDir();
    CString cfgDir = exeDir + _T("\\config");
    ::CreateDirectory(cfgDir, NULL);
    return cfgDir + _T("\\ALMRun.ini");
}

CString CCommandManager::GetSkinDir()
{
    // 皮肤目录 = exe\config（与 ALMRun.ini / almrun.db 同目录，绿色免安装一致）
    CString cfgDir = GetConfigDir() + _T("\\config");
    ::CreateDirectory(cfgDir, NULL);   // 写入/复制素材前确保目录存在
    return cfgDir;
}

CString CCommandManager::GetSkinWritePath()
{
    // 写入固定落 exe\config\skin.skn，不回退 exe 根，避免清除/展示语义混淆
    return GetSkinDir() + _T("\\skin.skn");
}

CString CCommandManager::GetSkinLoadPath()
{
    // 加载解析：优先 exe\config\skin.skn，其次 exe\skin.skn（兼容旧部署），
    // 都不存在时返回 exe\config\skin.skn（默认写入位置）
    CString cfgSkin = GetSkinDir() + _T("\\skin.skn");
    if (::GetFileAttributes(cfgSkin) != INVALID_FILE_ATTRIBUTES)
        return cfgSkin;
    CString exeSkin = GetSkinLegacyPath();
    if (::GetFileAttributes(exeSkin) != INVALID_FILE_ATTRIBUTES)
        return exeSkin;
    return cfgSkin;
}

CString CCommandManager::GetSkinLegacyPath()
{
    // 旧部署遗留皮肤 exe\skin.skn：只读兼容，不写入
    return GetConfigDir() + _T("\\skin.skn");
}

CString CCommandManager::GetDbPath()
{
    // SQLite 数据库文件 exe\config\almrun.db（命令/目录统一存储）
    CString exeDir = GetConfigDir();
    CString cfgDir = exeDir + _T("\\config");
    ::CreateDirectory(cfgDir, NULL);
    return cfgDir + _T("\\almrun.db");
}

bool CCommandManager::Load()
{
    // 主命令源：almrun.db items（只读缓存，DB 为唯一权威；
    // 旧版 ALMRun 配置迁移由命令管理器「导入」功能承担，不再自动迁移）
    if (!m_db.Open(GetDbPath()))
    {
        DbgLog(_T("[CMD] load: DB open FAILED\n"));
        return false;   // 数据库不可用：缓存保持为空，调用方可知晓
    }
    ReloadItems();
    DbgLog(_T("[CMD] load: %d items cached\n"), (int)m_items.size());
    return true;
}

// 命令管理器保存编辑缓冲：写 DB（固定 id+sortId）+ 刷新只读缓存 + 请求重建
bool CCommandManager::SaveItems(const std::vector<CCommand>& items)
{
    // 命令统一写入 SQLite items（kind=0）；autoScan / Lua 动态命令不写回
    if (!m_db.Open(GetDbPath()))
    {
        DbgLog(_T("[CMD] saveItems: DB open FAILED\n"));
        return false;   // 数据库不可用：编辑不落库，避免调用方误判保存成功
    }
    bool ok = m_db.SaveCommands(items);
    ReloadItems();   // 刷新只读缓存 + id 映射（保持 GetAll/GetById 一致）
    DbgLog(_T("[CMD] saveItems: ok=%d cached=%d\n"), ok ? 1 : 0, (int)m_items.size());
    RequestRescan();   // 命令变化 → 后台重建索引/扫描
    return ok;
}

// ---- SQLite 目录规则（items kind=1）----
void CCommandManager::LoadDirs(int& dirCount,
                               std::vector<int>& sections,
                               std::vector<CString>& paths,
                               std::vector<CString>& includes,
                               std::vector<CString>& excludes,
                               std::vector<int>& subs)
{
    if (!m_db.Open(GetDbPath()))
    {
        DbgLog(_T("[CMD] loadDirs: DB open FAILED\n"));
        return;
    }
    m_db.LoadDirs(dirCount, sections, paths, includes, excludes, subs);
}

int CCommandManager::AppendDir(const CString& path, const CString& include,
                               const CString& exclude, int sub)
{
    if (!m_db.Open(GetDbPath()))
    {
        DbgLog(_T("[CMD] appendDir: DB open FAILED\n"));
        return -1;
    }
    int row = m_db.AppendDir(path, include, exclude, sub);
    RequestRescan();   // 目录规则变化 → 后台刷新 autoScan 命令
    return row;
}

bool CCommandManager::EditDir(int row, const CString& path,
                              const CString& include, const CString& exclude,
                              int sub)
{
    if (!m_db.Open(GetDbPath()))
    {
        DbgLog(_T("[CMD] editDir: DB open FAILED\n"));
        return false;
    }
    bool ok = m_db.EditDir(row, path, include, exclude, sub);
    RequestRescan();
    return ok;
}

bool CCommandManager::DeleteDir(int row)
{
    if (!m_db.Open(GetDbPath()))
    {
        DbgLog(_T("[CMD] deleteDir: DB open FAILED\n"));
        return false;
    }
    bool ok = m_db.DeleteDir(row);
    RequestRescan();
    return ok;
}

// 对齐原版 DuplicateCMD：检查添加命令的重名/热键重复（静态工具）
// 重名仅在同命名空间内互查且双向对称：Lua(CMDS) 动态命令与普通 items 命令
// 互不冲突（对齐原版 CMDS 规则）；热键无论类型总查全部。
CString CCommandManager::CheckAddConflict(const std::vector<CCommand>& existing,
                                          const CCommand& nc, bool dupOk)
{
    CString key = nc.hotkey;
    key.Trim();
    CString gest = nc.gesture;
    gest.Trim();
    CString name = nc.name;
    name.Trim();
    for (size_t i = 0; i < existing.size(); ++i)
    {
        const CCommand& e = existing[i];
        // 热键重复：总是检查（对齐原版，触发键不区分大小写）
        CString ek = e.hotkey;
        ek.Trim();
        if (!key.IsEmpty() && !ek.IsEmpty() && ek.CompareNoCase(key) == 0)
        {
            CString who = e.name.IsEmpty() ? e.path : e.name;
            CString msg;
            msg.Format(_T("快捷键 [%s] 重复，已用于命令 [%s]。"),
                       (LPCTSTR)key, (LPCTSTR)who);
            return msg;
        }
        // 鼠标手势重复：与热键同理，全局唯一（否则触发时无法判定目标）
        CString eg = e.gesture;
        eg.Trim();
        if (!gest.IsEmpty() && !eg.IsEmpty() && eg.CompareNoCase(gest) == 0)
        {
            CString who = e.name.IsEmpty() ? e.path : e.name;
            CString msg;
            msg.Format(_T("鼠标手势 [%s] 重复，已用于命令 [%s]。"),
                       (LPCTSTR)GestureToArrows(gest), (LPCTSTR)who);
            return msg;
        }
        // 重名检查（DuplicateCMD=false 时）
        if (dupOk || name.IsEmpty())
            continue;
        // 仅与同类型命令互查重名（按 nc.fromLua 判定待添加命令的命名空间）。
        // 注：此前仅单向跳过，普通命令会被运行时 Lua 命令挡住重名而反之不会
        if (e.fromLua != nc.fromLua)
            continue;
        if (e.name.CompareNoCase(name) == 0)
        {
            CString msg;
            msg.Format(_T("命令 [%s] 已经存在。"), (LPCTSTR)name);
            return msg;
        }
    }
    return CString();
}

// 追加到末尾时应使用的 sortId（当前最大 sortId + 1）
long long CCommandManager::NextSortId(const std::vector<CCommand>& items)
{
    long long mx = 0;
    for (size_t i = 0; i < items.size(); ++i)
        if (items[i].sortId > mx)
            mx = items[i].sortId;
    return mx + 1;
}

// 添加命令：写 DB（新固定 id + sortId）+ 刷新只读缓存 + 重建；返回新固定 id（失败 -1）
long long CCommandManager::Add(const CCommand& cmd)
{
    // 记录保存前已存在的 id：重新加载后缓存按 sortId,id 排序，仅凭位置
    // （如 back()）取新命令在排序规则/调用方预设 sortId 变化时会取错，用差集精确定位
    std::set<long long> before;
    for (size_t i = 0; i < m_items.size(); ++i)
        if (m_items[i].dbId > 0)
            before.insert(m_items[i].dbId);

    std::vector<CCommand> next = m_items;   // 只读缓存拷贝
    CCommand nc = cmd;
    nc.dbId = -1;   // 新命令，SaveCommands 分配固定 id
    // 追加到末尾（对齐命令管理器添加/导入的排序行为，避免 sortId=0 排到最前）
    if (nc.sortId <= 0)
        nc.sortId = NextSortId(m_items);
    next.push_back(nc);
    if (!SaveItems(next))
        return -1;

    // 新命令 = 保存后多出来的那条 id（与 sortId 排序无关）
    for (size_t i = 0; i < m_items.size(); ++i)
        if (m_items[i].dbId > 0 && before.find(m_items[i].dbId) == before.end())
            return m_items[i].dbId;

    DbgLog(_T("[CMD] add: new id not found after save\n"));
    return -1;
}

// Lua addCommand 注册：仅进 m_luaCmds（不落库、不碰 items），由 DoScan 注入 final_items
int CCommandManager::AddLuaCommand(const CCommand& cmd)
{
    // 先标记为 Lua 命名空间：重名检查据此与同类命令互查（见 CheckAddConflict）
    CCommand luaCmd = cmd;
    luaCmd.fromLua = true;

    AcquireSRWLockExclusive(&m_scanLock);
    // 对齐原版 DuplicateCMD：Lua 命令重名仅与 Lua 命令互查；热键与 items+Lua 全部查
    std::vector<CCommand> existing = m_items;
    existing.insert(existing.end(), m_luaCmds.begin(), m_luaCmds.end());
    CString err = CheckAddConflict(existing, luaCmd, m_dupCmd);
    if (!err.IsEmpty())
    {
        ReleaseSRWLockExclusive(&m_scanLock);
        DbgLog(_T("[CMD] addLuaCommand REJECTED: %ls\n"), (LPCTSTR)err);
        return -1;
    }
    m_luaCmds.push_back(luaCmd);
    ReleaseSRWLockExclusive(&m_scanLock);
    RequestRescan();                        // 触发后台重建，使其进入 final_items
    DbgLog(_T("[CMD] addLuaCommand #%d name='%ls' path='%ls' key='%ls'\n"),
           (int)m_luaCmds.size() - 1, (LPCTSTR)cmd.name,
           (LPCTSTR)cmd.path, (LPCTSTR)cmd.hotkey);
    return (int)m_luaCmds.size() - 1;
}

// 按 lua 下标取 Lua 命令（热键触发用；锁保护，值拷贝返回避免锁外悬垂）
bool CCommandManager::GetLuaCommandByIdx(int idx, CCommand& out) const
{
    AcquireSRWLockShared(&m_scanLock);
    bool found = false;
    if (idx >= 0 && idx < (int)m_luaCmds.size())
    {
        out = m_luaCmds[idx];
        found = true;
    }
    ReleaseSRWLockShared(&m_scanLock);
    return found;
}

// 按手势序列精确查找 Lua 命令（锁保护；seqNorm 已归一化为大写）
int CCommandManager::FindLuaCommandByGesture(const CString& seqNorm) const
{
    AcquireSRWLockShared(&m_scanLock);
    int found = -1;
    for (size_t i = 0; i < m_luaCmds.size(); ++i)
    {
        CString g = m_luaCmds[i].gesture;
        g.Trim();
        g.MakeUpper();
        if (!g.IsEmpty() && g == seqNorm)
        {
            found = (int)i;
            break;
        }
    }
    ReleaseSRWLockShared(&m_scanLock);
    return found;
}

// 拷贝当前全部 Lua 命令（锁保护；重新注册热键用）
void CCommandManager::GetLuaCommands(std::vector<CCommand>& out) const
{
    AcquireSRWLockShared(&m_scanLock);
    out = m_luaCmds;
    ReleaseSRWLockShared(&m_scanLock);
}

// 清空全部 Lua 命令并返回旧列表（重载脚本前调用；锁保护；调用方负责释放 luaRef）
void CCommandManager::ClearLuaCommands(std::vector<CCommand>& out)
{
    AcquireSRWLockExclusive(&m_scanLock);
    out = m_luaCmds;
    m_luaCmds.clear();
    ReleaseSRWLockExclusive(&m_scanLock);
}

// 外置插件命令集转存（主线程调用；DoScan 在后台线程读取，锁保护）
void CCommandManager::SetExtCommands(std::vector<CCommand> cmds)
{
    AcquireSRWLockExclusive(&m_scanLock);
    m_extCmds = std::move(cmds);
    ReleaseSRWLockExclusive(&m_scanLock);
}

// 按固定 items.id 删除命令（写 DB + 刷新缓存 + 重建）
bool CCommandManager::RemoveById(long long id)
{
    if (id <= 0)
        return false;
    std::vector<CCommand> next;
    bool found = false;
    for (const CCommand& c : m_items)
    {
        if (c.dbId == id)
        {
            found = true;
            continue;
        }
        next.push_back(c);
    }
    if (!found)
        return false;
    return SaveItems(next);
}

// 按固定 items.id 更新命令（保留固定 id 与 sortId；写 DB + 刷新缓存 + 重建）
bool CCommandManager::UpdateById(long long id, const CCommand& cmd)
{
    if (id <= 0)
        return false;
    std::vector<CCommand> next = m_items;
    bool found = false;
    for (size_t i = 0; i < next.size(); ++i)
    {
        if (next[i].dbId == id)
        {
            CCommand c = cmd;
            c.dbId = id;              // 保留固定 id
            c.sortId = next[i].sortId;   // 编辑不改变排序
            next[i] = c;
            found = true;
            break;
        }
    }
    if (!found)
        return false;
    return SaveItems(next);
}

// 按固定 items.id 取命令（热键触发 O(1)）
// 线程约束：m_items/m_itemsById 仅主线程经 ReloadItems 修改，返回指针须在
// 主线程使用（勿在后台线程持指针跨线程调用）
const CCommand* CCommandManager::GetById(long long id) const
{
    std::unordered_map<long long, size_t>::const_iterator it = m_itemsById.find(id);
    if (it == m_itemsById.end() || it->second >= m_items.size())
        return NULL;
    return &m_items[it->second];
}

// 从 DB 刷新只读 items 缓存 + 重建 id 映射
void CCommandManager::ReloadItems()
{
    m_items.clear();
    if (m_db.IsOpen())
        m_db.LoadCommands(m_items);
    BuildIdIndex();
}

// 重建 items.id → m_items 下标映射（供热键 O(1) 触发）
void CCommandManager::BuildIdIndex()
{
    m_itemsById.clear();
    for (size_t i = 0; i < m_items.size(); ++i)
        if (m_items[i].dbId > 0)
            m_itemsById[m_items[i].dbId] = i;
}

// ============ 后台自动扫描（autoScan 命令动态更新） ============

void CCommandManager::StartBackgroundScan()
{
    if (m_workerRunning.load())
        return;
    m_scanDirty = true;
    m_workerRunning = true;
    // 目录变化被动监测：变化实时触发重扫
    m_monitor.SetRescanCallback([this]() { RequestRescan(); });
    m_monitor.Start();
    m_worker = std::thread(&CCommandManager::WorkerLoop, this);
}

void CCommandManager::StopBackgroundScan()
{
    DbgLog(_T("[CMD] StopBackgroundScan enter\n"));
    m_workerRunning = false;
    m_scanCv.notify_all();
    DbgLog(_T("[CMD] StopBackgroundScan notified\n"));
    // 先停目录监听并 join 所有监听线程，再 join 后台扫描线程：
    // 避免 worker 在 DoScan→Sync 里 join 监听线程时，与主线程 join worker 互相等待
    DbgLog(_T("[CMD] StopBackgroundScan before monitor.Stop\n"));
    m_monitor.Stop();
    DbgLog(_T("[CMD] StopBackgroundScan after monitor.Stop\n"));
    if (m_worker.joinable())
    {
        DbgLog(_T("[CMD] StopBackgroundScan before worker.join\n"));
        m_worker.join();
        DbgLog(_T("[CMD] StopBackgroundScan after worker.join\n"));
    }
    DbgLog(_T("[CMD] StopBackgroundScan exit\n"));
}

// 当前 steady_clock 毫秒（供重扫节流判断）
static long long NowMs()
{
    auto now = std::chrono::steady_clock::now().time_since_epoch();
    return std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
}

void CCommandManager::RequestRescan()
{
    // 只置脏标记 + 唤醒；真正的节流/合并由 WorkerLoop 统一处理（用 DoScan
    // 开始时刻硬性保证最小间隔），这里不丢事件，避免漏扫。
    m_scanDirty = true;
    m_scanCv.notify_one();
}

void CCommandManager::GetFinalItems(std::vector<CCommand>& out,
                                        std::vector<long long>& finalIds,
                                        std::vector<int>& kinds) const
{
    out.clear();
    finalIds.clear();
    kinds.clear();
    AcquireSRWLockShared(&m_scanLock);
    out = m_finalItems;
    finalIds = m_finalIds;
    kinds = m_finalKinds;
    ReleaseSRWLockShared(&m_scanLock);
}

void CCommandManager::WorkerLoop()
{
    // worker 线程需要 COM：DoScan 内 LookupSysIcon 走 SHGetFileInfo，处理
    // .lnk / shell 扩展时会隐式使用 COM，未初始化线程上调用行为未定义
    HRESULT hrCo = ::CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    DbgLog(_T("[CMD] WorkerLoop enter\n"));
    // 启动后先立即执行一次（不阻塞 UI），之后周期 + 脏标记唤醒
    m_lastScanMs = NowMs();   // 记录开始时刻，供下方节流判断
    DoScan();
    DbgLog(_T("[CMD] WorkerLoop first DoScan done\n"));
    for (;;)
    {
        std::unique_lock<std::mutex> lk(m_scanMtx);
        // 周期唤醒（m_scanIntervalSec）或脏标记唤醒（目录变化）
        m_scanCv.wait_for(lk, std::chrono::seconds(m_scanIntervalSec), [this] {
            return !m_workerRunning.load() || m_scanDirty.load();
        });
        DbgLog(_T("[CMD] WorkerLoop woken running=%d dirty=%d\n"),
               m_workerRunning.load() ? 1 : 0, m_scanDirty.load() ? 1 : 0);
        if (!m_workerRunning.load())
        {
            DbgLog(_T("[CMD] WorkerLoop break (stopping)\n"));
            break;
        }
        // 节流：距上次 DoScan 开始不足最小间隔则等待剩余时间（用开始时刻判断，
        // 即使 DoScan 本身耗时很长也硬性保证两次重建至少间隔 minInterval，
        // 把 %Desktop%/%Programs% 等高频目录事件风暴合并为低频重建）。
        for (;;)
        {
            long long elapsed = NowMs() - m_lastScanMs.load();
            if (elapsed >= m_scanMinIntervalMs)
                break;
            m_scanCv.wait_for(
                lk, std::chrono::milliseconds(m_scanMinIntervalMs - elapsed),
                [this] { return !m_workerRunning.load(); });
            if (!m_workerRunning.load())
                break;   // 停止：退出内层等待
        }
        if (!m_workerRunning.load())
        {
            DbgLog(_T("[CMD] WorkerLoop break (stopping in throttle)\n"));
            break;
        }
        m_scanDirty = false;
        m_lastScanMs = NowMs();   // 记录本次重建开始时刻
        lk.unlock();
        DoScan();
        DbgLog(_T("[CMD] WorkerLoop DoScan done\n"));
    }
    DbgLog(_T("[CMD] WorkerLoop exit\n"));
    if (SUCCEEDED(hrCo))
        ::CoUninitialize();
}

// 查询系统图标索引（SHGFI_SYSICONINDEX；路径不存在/为空返回 -1）
static int LookupSysIcon(const CString& path)
{
    if (path.IsEmpty())
        return -1;
    // UNC 网络路径（\\server\share）：后台扫描线程对每个路径同步 GetFileAttributes +
    // SHGetFileInfo 会阻塞 SMB 超时（DetectIsDir 已规避同类阻塞），此处遗漏会卡住
    // 网络目录的图标重建、结果不刷新。直接跳过。
    if (path.GetLength() >= 2 && path[0] == _T('\\') && path[1] == _T('\\'))
        return -1;
    if (::GetFileAttributes(path) == INVALID_FILE_ATTRIBUTES)
        return -1;
    SHFILEINFO sfi = { 0 };
    if (::SHGetFileInfo(path, 0, &sfi, sizeof(sfi),
                        SHGFI_SYSICONINDEX | SHGFI_LARGEICON))
        return sfi.iIcon;
    return -1;
}

void CCommandManager::DoScan()
{
    DbgLog(_T("[CMD] DoScan enter\n"));
    SqliteDb scanDb;   // worker 线程独立连接（SQLiteCpp multi-thread 语义）
    if (!scanDb.Open(GetDbPath()))
        return;

    // 1) 原始命令：用户命令（items kind=0）
    std::vector<CCommand> cmds;
    if (!scanDb.LoadCommands(cmds))
        return;   // DB 读取失败：保留旧池，跳过本次重建（避免用户命令被清空）

    // 2) 目录规则扫描生成命令
    int dirCount = 0;
    std::vector<int> secs, subs;
    std::vector<CString> paths, incs, excs;
    scanDb.LoadDirs(dirCount, secs, paths, incs, excs, subs);

    std::vector<CCommand> scan;
    std::vector<CString> monitorPaths;   // 勾选"监测变化"的目录（* 前缀；展开后）
    for (int i = 0; i < dirCount; ++i)
    {
        // paths 用 '|' 分隔多个目录，逐个展开后扫描；'*' 前缀=该目录实时监测
        CString s = paths[i];
        while (!s.IsEmpty())
        {
            int pos = s.Find(_T('|'));
            CString p = (pos >= 0) ? s.Left(pos) : s;
            p.Trim();
            s = (pos >= 0) ? s.Mid(pos + 1) : CString();
            if (p.IsEmpty())
                continue;
            bool monitor = false;
            if (!p.IsEmpty() && p[0] == _T('*'))
            {
                monitor = true;
                p = p.Mid(1);
                p.Trim();
            }
            CLegacyConfig::ExpandLegacyPath(p);
            if (::GetFileAttributes(p) == INVALID_FILE_ATTRIBUTES)
                continue;
            if (monitor)
                monitorPaths.push_back(p);
            CLegacyConfig::ScanDir(p, subs[i], incs[i], excs[i], scan);
        }
    }

    // 去重：多目录规则可能重叠扫描到同一文件，按路径保留第一条（Windows 大小写不敏感）
    std::set<CString> seen;
    std::vector<CCommand> dedup;
    dedup.reserve(scan.size());
    for (size_t i = 0; i < scan.size(); ++i)
    {
        CString key = scan[i].path;
        key.MakeLower();   // 统一小写（Windows 路径不区分大小写）
        if (seen.find(key) != seen.end())
            continue;
        seen.insert(key);
        dedup.push_back(std::move(scan[i]));
    }
    scan.swap(dedup);

    // 3) 全量重建 final_items（单事务：清空 + 插入原子，避免重建窗口查询中间态）
    // 读取运行时 Lua 命令（addCommand 注册的，不落库）与外置插件命令集
    // （主线程已收集转存；此处仅拷贝，不回调插件 —— 插件调用只在主线程）
    std::vector<CCommand> luaCmds;
    std::vector<CCommand> extCmds;
    AcquireSRWLockShared(&m_scanLock);
    luaCmds = m_luaCmds;
    extCmds = m_extCmds;
    ReleaseSRWLockShared(&m_scanLock);

    bool batchOk = scanDb.ExecSQL("BEGIN");
    if (batchOk)
    {
        scanDb.ClearFinal();   // 清空（触发器自动清 FTS；并入外层事务）
        long long finalId = 1;   // final_items.id 显式 1..N（非自增，避免耗尽）
        for (size_t i = 0; i < cmds.size() && batchOk; ++i)
        {
            CCommand fc = cmds[i];
            // 命令路径(lpFile)必须始终提前展开（否则系统无法定位程序）；图标基于展开路径
            fc.path = SystemServices::ExpandEnv(fc.path);
            fc.iconIdx = LookupSysIcon(fc.path);
            int kind = kKindCmd;
            batchOk = scanDb.AppendFinal(fc, kind, fc.dbId, finalId++);
        }
        for (size_t i = 0; i < scan.size() && batchOk; ++i)
        {
            scan[i].iconIdx = LookupSysIcon(scan[i].path);
            batchOk = scanDb.AppendFinal(scan[i], kKindDir, 0, finalId++);   // 扫描命令只读，srcId 暂存 0
        }
        // Lua 函数/脚本命令：运行时态，srcId 用 -1，luaRef 透传以便选中后回调
        for (size_t i = 0; i < luaCmds.size() && batchOk; ++i)
        {
            luaCmds[i].iconIdx = LookupSysIcon(luaCmds[i].path);
            batchOk = scanDb.AppendFinal(luaCmds[i], kKindCmd, -1, finalId++);
        }
        // 外置插件命令（PCF_COMMANDS）：运行时态，srcId 用 -2；
        // 静态命令提取图标，回调命令（path 空）进搜索池靠 ext 列分发
        for (size_t i = 0; i < extCmds.size() && batchOk; ++i)
        {
            if (!extCmds[i].path.IsEmpty())
                extCmds[i].iconIdx = LookupSysIcon(extCmds[i].path);
            batchOk = scanDb.AppendFinal(extCmds[i], kKindCmd, -2, finalId++);
        }
    }
    if (batchOk)
        scanDb.ExecSQL("COMMIT");
    else
        scanDb.ExecSQL("ROLLBACK");   // 任一失败整体回滚，final_items 保持原状
    // 全量重建写入了大量 WAL 记录：合并回主库并截断，防止 WAL 文件与页缓存
    // 无限膨胀（高频重建时内存/磁盘持续增长）。TRUNCATE 尽力而为，失败无妨。
    scanDb.ExecSQL("PRAGMA wal_checkpoint(TRUNCATE);");

    // 4) 读回最终命令池（含 final_items.id / kind）
    std::vector<CCommand> finalPool;
    std::vector<long long> finalIds;
    std::vector<int> finalKinds;
    scanDb.LoadFinal(finalPool, finalIds, finalKinds);

    // 回填使用频率计数（cmd_stats 表）：BuildRunKey 命中则写 runCount，
    // 供 ApplyFilter 的 orderByFrequency 组内降序排序。finalPool 尚为局部变量、
    // 未移交成员缓存，此处填充无并发问题；scanDb 是本线程独立连接，读取安全。
    {
        std::unordered_map<std::string, int> counts;
        if (scanDb.LoadRunCounts(counts) && !counts.empty())
        {
            for (size_t i = 0; i < finalPool.size(); ++i)
            {
                auto it = counts.find(BuildRunKey(finalPool[i]));
                if (it != counts.end())
                    finalPool[i].runCount = it->second;
            }
        }
    }

    AcquireSRWLockExclusive(&m_scanLock);
    m_finalItems = std::move(finalPool);
    m_finalIds = std::move(finalIds);
    m_finalKinds = std::move(finalKinds);
    ReleaseSRWLockExclusive(&m_scanLock);

    // 同步目录变化监测订阅（勾选"监测变化"的目录实时监听）
    DbgLog(_T("[CMD] DoScan before Sync monitorPaths=%d\n"), (int)monitorPaths.size());
    m_monitor.Sync(monitorPaths);
    DbgLog(_T("[CMD] DoScan after Sync\n"));

    // 通知宿主刷新结果列表
    HWND hHost = m_scanHost.load();   // 原子读取，避免与 SetScanHost 的竞争
    if (hHost != NULL)
        ::PostMessage(hHost, WM_ALMRUN_SCAN_DONE, 0, 0);
}
