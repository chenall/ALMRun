// LegacyCompat.h - 原版 ALMRun 配置解析层（供命令管理器导入与目录扫描使用）
//   - ShortCutList.txt（管道分隔格式）
//   - ALMRun.ini [cmds/N] / [dirs/N] 段
//   - 目录扫描工具（include/exclude 掩码、路径变量展开）
#pragma once
#include "stdafx.h"
#include "Command.h"
#include <set>
#include <vector>

class CLegacyConfig
{
public:
    // 解析 ShortCutList.txt（管道格式），供命令管理器导入使用
    static void LoadShortCutList(const CString& file,
                                 std::vector<CCommand>& out);

    // 读取目录扫描规则文件（[dirs] 全局默认 + [dirs/N] 各条，已合并默认值），
    // 供命令管理器导入使用（sections 为段号，其余为规则值）
    static void LoadDirRulesFromIni(const CString& file, int& dirCount,
                                    std::vector<int>& sections,
                                    std::vector<CString>& paths,
                                    std::vector<CString>& includes,
                                    std::vector<CString>& excludes,
                                    std::vector<int>& subs);

    // 目录扫描工具（供后台扫描线程调用）：路径变量展开 / 按目录规则扫描
    static void ExpandLegacyPath(CString& path);          // 展开 %Desktop% 等特殊变量
    static void ScanDir(const CString& dir, int subLevel, const CString& include,
                        const CString& exclude, std::vector<CCommand>& out);
    static bool MatchMask(const CString& name, const CString& masks);    // '|' 分隔掩码（供 Lua ListDir 使用）
    static bool WildcardMatch(const CString& name, const CString& mask); // * ? 通配

    // 原版命令格式检测与导入（供命令管理器导入使用）
    static bool IsLegacyCmdFile(const CString& file);                 // 是否为原版 [cmds/N] 格式
    static void LoadLegacyCmdsFromFile(const CString& file,
                                       std::vector<CCommand>& out);   // 解析 [cmds/N] 段

    // 拆分 "命令 + 参数"（命令管理器导入 / Lua addCommand 复用）
    static void SplitCmdLine(const CString& cmd, CString& path, CString& args);

private:
    static void ParseLegacyCmd(const CString& ini, const CString& section,
                               std::set<CString>& seen, std::vector<CCommand>& out);
};
