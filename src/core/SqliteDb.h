// // // // SqliteDb.h - SQLite 数据层（基于 SQLiteCpp，单连接单线程使用）
//
// 分两层：
//   - items：原始命令仓库（用户命令/目录规则/ALTRun，kind 区分），不做 FTS，命令管理器编辑对象
//   - final_items：最终命令池（原始命令变量展开 + 目录扫描 + Lua addCommand），FTS5 双索引供搜索
//     - final_items_fts (trigram)：name 列 → 中文任意子串（≥3 字符）
//     - final_items_fts_abbr (unicode61)：abbr 列 → 拼音首字母前缀匹配
// FTS5 索引由触发器在 final_items 增删改时自动同步。
// 每个 SqliteDb 实例持有一个连接，勿跨线程共享（SQLiteCpp multi-thread 语义）。
#pragma once

#include "stdafx.h"

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

struct CCommand;   // 前置声明（避免与 Command.h 循环包含）

// 前置声明（避免头文件互引）
namespace SQLite { class Database; }

// kind 常量：items 表类型
enum SqliteKind
{
    kKindCmd    = 0,   // 用户命令
    kKindDir    = 1,   // 目录扫描规则
};

class SqliteDb
{
public:
    SqliteDb();
    ~SqliteDb();

    // 打开（不存在则创建）并建表/触发器/索引；失败返回 false
    bool Open(const CString& dbPath);
    bool IsOpen() const { return m_db != NULL; }
    CString GetPath() const { return m_path; }

    // ---- 命令（kind=0 用户）----
    // 读取全部命令到 out；返回是否成功
    bool LoadCommands(std::vector<CCommand>& out) const;
    // 全量保存：kind=0 写入 items 中全部可写命令（autoScan 跳过）
    bool SaveCommands(const std::vector<CCommand>& items);
    // 清空命令（kind=0/2）
    bool ClearCommands();

    // ---- 目录规则（kind=1）----
    // paths/includes/excludes 为 '|' 分隔字符串（与旧 INI 一致）；sections 为行号（数组索引）
    void LoadDirs(int& dirCount,
                  std::vector<int>& sections,
                  std::vector<CString>& paths,
                  std::vector<CString>& includes,
                  std::vector<CString>& excludes,
                  std::vector<int>& subs) const;
    // 追加一条目录规则，返回行号（失败 -1）
    int  AppendDir(const CString& path, const CString& include,
                   const CString& exclude, int sub);
    // 修改指定行号（顺序，非 id）
    bool EditDir(int row, const CString& path, const CString& include,
                 const CString& exclude, int sub);
    // 删除指定行号
    bool DeleteDir(int row);

    // ---- FTS5 查询 ----
    // 命中 items 的 id（按 seq 升序）。
    // 语义：全字母→abbr 首字母前缀；含中文→name 子串(trigram/LIKE)；2 字中文回退 LIKE

    // ---- 最终命令（final_items：变量展开版用户命令 + 目录扫描生成 + ALTRun）----
    // 重建流程：BEGIN 事务 -> ClearFinal() -> 循环 AppendFinal() -> COMMIT（见 DoScan）
    void ClearFinal();
    // 执行裸 SQL（批量事务控制用；失败返回 false，不抛异常）
    bool ExecSQL(const char* sql);
    bool AppendFinal(const CCommand& cmd, int kind, long long srcId, long long id);
    // 读取全部最终命令；out 中 cmd.dbId 承载 srcId；
    // finalIds 承载 final_items.id（查询命中映射），kinds 与 out 并行对应
    void LoadFinal(std::vector<CCommand>& out,
                   std::vector<long long>& finalIds,
                   std::vector<int>& kinds) const;
    // FTS5 查询 final_items，返回 final_items.id 列表（按 id 升序）
    // prefixOnly=true：compareMode=1 前缀语义（abbr 任一 token 前缀 / name·path 前缀）
    // prefixOnly=false：compareMode=0 任意位置子串召回（默认）
    void QueryFinal(const CString& q, std::vector<long long>& hitIds,
                    bool prefixOnly = false) const;

    // ---- 收藏（favourites：prefix -> name）----
    CString FavGet(const CString& prefix) const;
    bool FavSet(const CString& prefix, const CString& name);

    // ---- 使用频率统计（cmd_stats：key -> count/last_run）----
    // key 由 BuildRunKey(CCommand) 生成（用户命令用稳定主键 id，其余用 path/name），
    // 独立于 final_items（每次 DoScan 重建会清空该表，计数不能存里面）。
    // 启动成功后调用一次；UPSERT 原子累加。
    bool RunOnce(const std::string& key);
    // 全量读取统计表（供 DoScan 后台线程回填 runCount）
    bool LoadRunCounts(std::unordered_map<std::string, int>& out) const;

    // 底层连接（供扩展，勿跨线程共享）
    SQLite::Database& Raw() { return *m_db; }

private:
    std::unique_ptr<SQLite::Database> m_db;
    CString m_path;

    void CreateSchema();
    bool ColumnExists(const char* table, const char* col) const;
};
