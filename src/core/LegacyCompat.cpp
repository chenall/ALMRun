// LegacyCompat.cpp - 原版 ALMRun 配置解析层实现
#include "stdafx.h"
#include "LegacyCompat.h"
#include "SystemServices.h"
#include "HotkeyManager.h"
#include "IniUtil.h"
#include <set>



bool CLegacyConfig::WildcardMatch(const CString& name, const CString& mask)
{
    int n = 0, m = 0;
    int starIdx = -1, starMark = 0;
    while (n < name.GetLength())
    {
        if (m < mask.GetLength() && (mask[m] == _T('?') || mask[m] == name[n]))
        {
            ++n; ++m;
        }
        else if (m < mask.GetLength() && mask[m] == _T('*'))
        {
            starIdx = m;
            starMark = n;
            ++m;
        }
        else if (starIdx != -1)
        {
            m = starIdx + 1;
            n = ++starMark;
        }
        else
            return false;
    }
    while (m < mask.GetLength() && mask[m] == _T('*'))
        ++m;
    return m == mask.GetLength();
}

bool CLegacyConfig::MatchMask(const CString& name, const CString& masks)
{
    CString s = masks;
    while (!s.IsEmpty())
    {
        int pos = s.Find(_T('|'));
        CString m = (pos >= 0) ? s.Left(pos) : s;
        m.Trim();
        s = (pos >= 0) ? s.Mid(pos + 1) : CString();
        if (m.IsEmpty())
            continue;
        if (WildcardMatch(name, m))
            return true;
    }
    return false;
}

// ============ 路径/命令行工具 ============

void CLegacyConfig::ExpandLegacyPath(CString& path)
{
    // 原版 ALMRun 自定义的特殊变量
    static const struct { LPCTSTR var; int csidl; } s_special[] = {
        { _T("%Desktop%"),         CSIDL_DESKTOP },
        { _T("%CommonDesktop%"),   CSIDL_COMMON_DESKTOPDIRECTORY },
        { _T("%Programs%"),        CSIDL_PROGRAMS },
        { _T("%CommonPrograms%"),  CSIDL_COMMON_PROGRAMS },
        { _T("%StartMenu%"),       CSIDL_STARTMENU },
        { _T("%CommonStartMenu%"), CSIDL_COMMON_STARTMENU },
        { _T("%AppData%"),         CSIDL_APPDATA },
        { _T("%MyDocuments%"),     CSIDL_MYDOCUMENTS },
    };
    for (size_t i = 0; i < sizeof(s_special) / sizeof(s_special[0]); ++i)
    {
        if (path.Find(s_special[i].var) >= 0)
        {
            TCHAR buf[32768] = { 0 };
            if (::SHGetFolderPath(NULL, s_special[i].csidl, NULL, 0, buf) == S_OK)
                path.Replace(s_special[i].var, buf);
        }
    }
    // 标准环境变量
    TCHAR buf[32768] = { 0 };   // MAX_PATH 对超长展开结果会被截断，迁移后保留未展开的 %VAR%
    DWORD len = ::ExpandEnvironmentStrings(path, buf, 32768);
    if (len > 0 && len <= 32768)
        path = buf;
    // 原版约定：路径中反斜杠写为两个，正斜杠也可用；统一还原为单反斜杠
    path.Replace(_T("\\\\"), _T("\\"));
    path.Replace(_T("/"), _T("\\"));
}

// 启发式拆分 "命令 + 参数"（对齐原版 base.lua SplitCmd 规则）：
//   1) ":::" 显式分隔符
//   2) 含 "://" 的 URL 不拆分
//   3) 带引号路径
//   4) 逐空格探测：候选（剥掉 @?*+>| 前缀修饰、展开 %VAR% 后）真实存在或
//      为 PATH 系统命令 → 在该空格处拆分（path 保留前缀原文）
//   5) 探测失败（扫描时目标不在盘上）→ 原版文本规则兜底：
//      先找首个 "空格 + (-|/|) + 字母"，再按"首个含点号 token 结尾"拆分
void CLegacyConfig::SplitCmdLine(const CString& cmd, CString& path, CString& args)
{
    path.Empty();
    args.Empty();
    CString s = cmd;
    s.Trim();
    if (s.IsEmpty())
        return;

    // 规则 1： ":::" 显式分隔符（原版 SplitCmd）
    int sep = s.Find(_T(":::"));
    if (sep > 0)
    {
        path = s.Left(sep);
        path.Trim();
        args = s.Mid(sep + 3);
        args.Trim();
        return;
    }

    // 规则 2：URL 不拆分（http:// https:// ftp:// 等）
    if (s.Find(_T("://")) > 0)
    {
        path = s;
        return;
    }

    // 规则 3：带引号路径："C:\Program Files\x.exe" -arg
    if (s[0] == _T('"'))
    {
        int end = s.Find(_T('"'), 1);
        if (end > 0)
        {
            path = s.Mid(1, end - 1);
            args = s.Mid(end + 1);
            args.Trim();
            return;
        }
    }

    // 规则 3.5：整条本身就是存在的文件 → 不拆分（无参数的带空格路径，如
    // "D:\Program Files (x86)\WXWork\WXWork.exe"）。缺这条时会被下面的
    // 逐空格探测在 "D:\Program" 处误拆（该目录在多数机器上确实存在）。
    {
        CString whole = s;
        CString wholeExp = whole;
        if (whole.Find(_T('%')) >= 0)
        {
            TCHAR exp[MAX_PATH * 4] = { 0 };
            if (::ExpandEnvironmentStrings(whole, exp, MAX_PATH * 4) > 0 &&
                exp[0] != 0)
                wholeExp = exp;
        }
        DWORD wAttr = ::GetFileAttributes(wholeExp);
        if (wAttr != INVALID_FILE_ATTRIBUTES &&
            (wAttr & FILE_ATTRIBUTE_DIRECTORY) == 0)
        {
            path = whole;
            return;   // args 保持空
        }
    }

    // 规则 4：逐空格尝试：候选路径存在（**必须是文件**）或为 PATH 系统命令
    bool hit = false;
    int start = 0;
    while (start < s.GetLength())
    {
        int sp = s.Find(_T(' '), start);
        if (sp < 0)
            break;   // 无更多空格：退出探测，走规则 5 兜底
        CString cand = s.Left(sp);
        // 候选可能带 @?*+>| 等前缀修饰：剥掉后再判定存在性（保留原值，
        // 前缀由后续 Launch 的 ParsePrefix 统一处理）
        SystemServices::CmdModifier mod;
        CString probe = SystemServices::ParsePrefix(cand, mod);
        if (probe.IsEmpty())
            probe = cand;
        // 候选可能含环境变量（如 %WinDir%），展开后再判定存在性
        CString candExp = probe;
        if (probe.Find(_T('%')) >= 0)
        {
            TCHAR exp[MAX_PATH * 4] = { 0 };
            if (::ExpandEnvironmentStrings(probe, exp, MAX_PATH * 4) > 0 &&
                exp[0] != 0)
                candExp = exp;
        }
        DWORD attr = ::GetFileAttributes(candExp);
        // 目录不算命中：目录不可能是可启动命令，只会是路径前缀
        // （"D:\Program Files (x86)\..." 里的 "D:\Program" 就是典型）。
        // 命中目录会导致在第一个空格处错误拆分。
        if (attr != INVALID_FILE_ATTRIBUTES &&
            (attr & FILE_ATTRIBUTE_DIRECTORY) == 0)
        {
            path = cand;
            args = s.Mid(sp + 1);
            args.Trim();
            hit = true;
            break;
        }
        // 系统命令（无扩展名时补 .exe 查 PATH；同样用展开后的候选）
        TCHAR full[MAX_PATH] = { 0 };
        if (::SearchPath(NULL, candExp, _T(".exe"), MAX_PATH, full, NULL) ||
            ::SearchPath(NULL, candExp, NULL, MAX_PATH, full, NULL))
        {
            // 有前缀修饰时保留原文（SearchPath 的绝对路径会丢前缀），
            // 无前缀时用解析后的绝对路径
            path = (probe != cand) ? cand : full;
            args = s.Mid(sp + 1);
            args.Trim();
            hit = true;
            break;
        }
        start = sp + 1;
    }
    if (hit)
        return;

    // 规则 5a：首个 "空格 + (-|/|) + 字母" 处拆分（原版 ^.- %s+[%-|/]%a）
    for (int i = 0; i < s.GetLength() - 2; ++i)
    {
        if (s[i] == _T(' ') &&
            (s[i + 1] == _T('-') || s[i + 1] == _T('/') || s[i + 1] == _T('|')) &&
            ::IsCharAlpha(s[i + 2]))
        {
            path = s.Left(i);
            path.Trim();
            args = s.Mid(i + 1);
            args.Trim();
            return;
        }
    }

    // 规则 5b：首个含点号的 token 结尾处拆分（原版 .-%.[^%s]+）
    start = 0;
    while (start < s.GetLength())
    {
        int sp = s.Find(_T(' '), start);
        if (sp < 0)
            break;   // 已到最后一个 token：整体作为路径
        CString tok = s.Mid(start, sp - start);
        if (tok.Find(_T('.')) >= 0)
        {
            path = s.Left(sp);
            args = s.Mid(sp + 1);
            args.Trim();
            return;
        }
        start = sp + 1;
    }

    // 整体作为路径（无任何可拆分特征）
    path = s;
}

// ============ ShortCutList.txt（管道格式） ============

void CLegacyConfig::LoadShortCutList(const CString& file, std::vector<CCommand>& out)
{
    // 若为 INI 格式（含 [item）则按本程序 [itemN] 读取，避免误解析
    {
        if (!IniReadString(_T("item1"), _T("path"), _T(""), file).IsEmpty())
            return;
    }

    HANDLE h = ::CreateFile(file, GENERIC_READ, FILE_SHARE_READ, NULL,
                            OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return;
    DWORD size = ::GetFileSize(h, NULL);
    std::vector<char> raw(size + 1, 0);
    DWORD rd = 0;
    ::ReadFile(h, &raw[0], size, &rd, NULL);
    ::CloseHandle(h);

    // ShortCutList.txt 固定 ANSI（系统代码页，GBK）编码读取
    int codepage = CP_ACP;
    const char* src = &raw[0];
    int srclen = (int)rd;
    int wlen = ::MultiByteToWideChar(codepage, 0, src, srclen, NULL, 0);
    std::vector<wchar_t> wbuf(wlen + 1, 0);
    ::MultiByteToWideChar(codepage, 0, src, srclen, &wbuf[0], wlen);
    CString whole(wbuf.data());

    // 逐行解析：组标志 | 空 | 名称 | 描述 | 路径/命令
    int pos = 0;
    while (pos < whole.GetLength())
    {
        int eol = whole.Find(_T('\n'), pos);
        CString line = (eol >= 0) ? whole.Mid(pos, eol - pos) : whole.Mid(pos);
        pos = (eol >= 0) ? eol + 1 : whole.GetLength();
        line.Trim(_T(" \t\r\n"));
        if (line.IsEmpty() || line[0] == _T('#'))
            continue;

        // 按 '|' 切分（最多取前 5 段）
        CString parts[5];
        int nParts = 0;
        int p = 0;
        while (nParts < 5 && p <= line.GetLength())
        {
            int bar = line.Find(_T('|'), p);
            CString seg = (bar >= 0) ? line.Mid(p, bar - p) : line.Mid(p);
            seg.Trim();
            parts[nParts++] = seg;
            if (bar < 0) break;
            p = bar + 1;
        }
        if (nParts < 3)
            continue;
        // 字段: 0=组标志 1=空 2=名称 3=描述 4=命令
        CString name = parts[2];
        CString desc = (nParts > 3) ? parts[3] : CString();
        CString cmd  = (nParts > 4) ? parts[4] : CString();
        if (cmd.IsEmpty())
            continue;

        CCommand c;
        SplitCmdLine(cmd, c.path, c.args);
        c.name = name;
        c.desc = desc;
        c.group = _T("应用程序");
        c.isDir = (::GetFileAttributes(c.path) & FILE_ATTRIBUTE_DIRECTORY) != 0;
        out.push_back(c);
    }
}

// ============ [dirs/N] 目录扫描 ============

void CLegacyConfig::ScanDir(const CString& dir, int subLevel, const CString& include,
                            const CString& exclude, std::vector<CCommand>& out)
{
    CString pattern = dir;
    if (pattern.IsEmpty())
        return;
    if (pattern[pattern.GetLength() - 1] != _T('\\'))
        pattern += _T("\\");
    CString base = pattern;
    pattern += _T("*");

    WIN32_FIND_DATA fd = { 0 };
    HANDLE hFind = ::FindFirstFile(pattern, &fd);
    if (hFind == INVALID_HANDLE_VALUE)
        return;
    do
    {
        if (fd.cFileName[0] == _T('.'))
            continue;
        CString full = base + fd.cFileName;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        {
            if (subLevel == -1 || subLevel > 0)
                ScanDir(full, (subLevel == -1) ? -1 : subLevel - 1,
                        include, exclude, out);
            continue;
        }
        // 文件：include/exclude 过滤
        if (!exclude.IsEmpty() && MatchMask(fd.cFileName, exclude))
            continue;
        if (!include.IsEmpty() && !MatchMask(fd.cFileName, include))
            continue;

        CCommand c;
        c.path = full;
        c.name = fd.cFileName;
        c.isDir = false;
        c.autoScan = true;   // 自动扫描命令：仅加入列表，不写回配置
        CString ext = full.Right(4);
        if (ext.CompareNoCase(_T(".lnk")) == 0 ||
            ext.CompareNoCase(_T(".exe")) == 0 ||
            ext.CompareNoCase(_T(".bat")) == 0 ||
            ext.CompareNoCase(_T(".cmd")) == 0 ||
            ext.CompareNoCase(_T(".com")) == 0)
            c.group = _T("应用程序");
        else
            c.group = _T("文件");
        out.push_back(c);
    } while (::FindNextFile(hFind, &fd));
    ::FindClose(hFind);
}

// ============ 目录规则（almrun_dirs.ini） ============

// 读取 almrun_dirs.ini 的 [dirs] 全局默认与 [dirs/N] 各条，返回各数组
// （默认值已合并到各条；paths 保持 '|' 分隔原样，供命令管理器导入使用）
void CLegacyConfig::LoadDirRulesFromIni(const CString& file, int& dirCount,
                                        std::vector<int>& sections,
                                        std::vector<CString>& paths,
                                        std::vector<CString>& includes,
                                        std::vector<CString>& excludes,
                                        std::vector<int>& subs)
{
    dirCount = 0;
    sections.clear(); paths.clear(); includes.clear();
    excludes.clear(); subs.clear();

    // [dirs] 全局默认
    int defSub = _ttoi(IniReadString(_T("dirs"), _T("sub"), _T("0"), file));
    CString defInclude = IniReadString(_T("dirs"), _T("include"), _T(""), file);
    CString defExclude = IniReadString(_T("dirs"), _T("exclude"), _T(""), file);

    // [dirs/N] 各扫描项
    for (int n = 0; n <= 64; ++n)
    {
        CString section;
        section.Format(_T("dirs/%d"), n);
        CString paths_s = IniReadString(section, _T("path"), _T(""), file);
        if (paths_s.IsEmpty())
            continue;
        CString incS = IniReadString(section, _T("include"), _T(""), file);
        CString inc = incS.IsEmpty() ? defInclude : incS;
        CString excS = IniReadString(section, _T("exclude"), _T(""), file);
        CString exc = excS.IsEmpty() ? defExclude : excS;
        CString subS = IniReadString(section, _T("sub"), _T(""), file);
        int sub = subS.IsEmpty() ? defSub : _ttoi(subS);

        sections.push_back(n);
        paths.push_back(paths_s);
        includes.push_back(inc);
        excludes.push_back(exc);
        subs.push_back(sub);
        ++dirCount;
    }
}

// 解析单条原版命令（[cmds/N] 段）：拆出 path/args、转换热键、登记去重
void CLegacyConfig::ParseLegacyCmd(const CString& ini, const CString& section,
                                   std::set<CString>& seen, std::vector<CCommand>& out)
{
    CString cmd = IniReadString(section, _T("cmd"), _T(""), ini);
    if (cmd.IsEmpty())
        return;   // 段不存在或 cmd 为空，跳过

    CString name = IniReadString(section, _T("name"), _T(""), ini);
    CString key  = IniReadString(section, _T("key"),  _T(""), ini);
    CString desc = IniReadString(section, _T("desc"), _T(""), ini);

    CCommand c;
    if (cmd.Left(5).CompareNoCase(_T("--LUA")) == 0)
    {
        // Lua 脚本命令：保留原样
        c.path = cmd;
        c.group = _T("命令");
    }
    else
    {
        SplitCmdLine(cmd, c.path, c.args);
        c.group = _T("命令");
    }
    c.name = name;
    c.desc = desc;
    // 热键格式转换（原版格式 → 本程序格式）
    if (!key.IsEmpty())
    {
        UINT vk = 0, mod = 0;
        if (CHotkeyManager::FromString(key, vk, mod))
            c.hotkey = CHotkeyManager::ToString(vk, mod);
        else
            c.hotkey = key;   // 无法解析则原样保留
    }
    c.isDir = (::GetFileAttributes(c.path) & FILE_ATTRIBUTE_DIRECTORY) != 0;
    if (!c.path.IsEmpty())
        seen.insert(c.path);
    out.push_back(c);
}

// ============ 原版命令格式检测与导入（命令管理器用） ============

bool CLegacyConfig::IsLegacyCmdFile(const CString& file)
{
    if (::GetFileAttributes(file) == INVALID_FILE_ATTRIBUTES)
        return false;
    if (!IniReadString(_T("cmds/0"), _T("cmd"), _T(""), file).IsEmpty())
        return true;
    return !IniReadString(_T("cmds/1"), _T("cmd"), _T(""), file).IsEmpty();
}

void CLegacyConfig::LoadLegacyCmdsFromFile(const CString& file,
                                           std::vector<CCommand>& out)
{
    out.clear();
    std::set<CString> seen;   // 同文件内按 path 去重
    for (int n = 0; n <= 1000; ++n)
    {
        CString section;
        section.Format(_T("cmds/%d"), n);
        ParseLegacyCmd(file, section, seen, out);
    }
}
