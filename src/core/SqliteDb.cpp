// // // // // // // // // SqliteDb.cpp - SQLite 数据层实现（见 SqliteDb.h）
#include "stdafx.h"
#include "Command.h"
#include "SqliteDb.h"
#include "PinyinFilter.h"

#include <SQLiteCpp/SQLiteCpp.h>

#include <ctime>

// SQLiteCpp 第三方头文件（Level4 下抑制已知告警）
#pragma warning(push)
#pragma warning(disable : 4100)
#pragma warning(disable : 4189)
#include <SQLiteCpp/Transaction.h>
#pragma warning(pop)

namespace
{
    // CString(宽) -> std::string(UTF-8)，空返回空串
    std::string ToUtf8(const CString& s)
    {
        if (s.IsEmpty())
            return std::string();
        int n = ::WideCharToMultiByte(CP_UTF8, 0, s.GetString(), -1, NULL, 0, NULL, NULL);
        if (n <= 1)
            return std::string();
        std::string out;
        out.resize(static_cast<size_t>(n - 1));
        ::WideCharToMultiByte(CP_UTF8, 0, s.GetString(), -1, &out[0], n, NULL, NULL);
        return out;
    }
    // std::string(UTF-8) -> CString
    CString FromUtf8(const std::string& s)
    {
        if (s.empty())
            return CString();
        int n = ::MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, NULL, 0);
        if (n <= 1)
            return CString();
        CString out;
        ::MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, out.GetBuffer(n), n);
        out.ReleaseBuffer(n - 1);
        return out;
    }
    // 生成简拼检索 token 串（空格分隔，FTS5 unicode61 分词），供 abbr 列。
    // token 集 = 各段首字母串（多音组合）+ ASCII 段整串 + 整名连写串，
    // 支持简拼前缀/任意位置召回（见 PinyinFilter::BuildTokens）
    std::string MakeAbbr(const CString& name)
    {
        std::vector<std::string> toks =
            Pinyin::BuildTokens(std::wstring(name.GetString()));
        std::string out;
        for (size_t i = 0; i < toks.size(); ++i)
        {
            if (!out.empty()) out += ' ';
            out += toks[i];
        }
        return out;
    }
}

SqliteDb::SqliteDb() {}

SqliteDb::~SqliteDb() {}

bool SqliteDb::Open(const CString& dbPath)
{
    if (m_db != NULL)
        return true;
    try
    {
        m_db.reset(new SQLite::Database(
            ToUtf8(dbPath),
            SQLite::OPEN_READWRITE | SQLite::OPEN_CREATE));
        m_db->exec("PRAGMA journal_mode=WAL");
        m_db->exec("PRAGMA synchronous=NORMAL");
        m_db->exec("PRAGMA busy_timeout=1000");   // 写锁等待 1s，避免并发写立即 BUSY 静默失败
        m_db->exec("PRAGMA cache_size=-4096");    // 页缓存上限 4MB，防高频重建时内存无限膨胀
        m_path = dbPath;
        CreateSchema();
        return true;
    }
    catch (const SQLite::Exception&)
    {
        m_db.reset();
        return false;
    }
}

// 判断表是否存在指定列（PRAGMA table_info）
bool SqliteDb::ColumnExists(const char* table, const char* col) const
{
    try
    {
        SQLite::Statement st(*m_db, std::string("PRAGMA table_info(") + table + ")");
        while (st.executeStep())
            if (std::string(st.getColumn(1).getText()) == col)
                return true;
    }
    catch (const SQLite::Exception&)
    {
    }
    return false;
}

void SqliteDb::CreateSchema()
{
    // items：原始命令仓库（固定 id + sortId 排序；不做 FTS，搜索走 final_items）
    m_db->exec("CREATE TABLE IF NOT EXISTS items ("
               " id    INTEGER PRIMARY KEY,"
               " sortId INTEGER NOT NULL,"
               " kind  INTEGER NOT NULL DEFAULT 0,"
               " name  TEXT, abbr TEXT, path TEXT,"
               " args  TEXT, hotkey TEXT, desc TEXT, workdir TEXT,"
               " include TEXT, exclude TEXT,"
               " sub   INTEGER DEFAULT 0)");
    m_db->exec("CREATE INDEX IF NOT EXISTS idx_items_kind ON items(kind, sortId)");

    // 老库迁移：旧 items（自增 id + seq）→ 新结构（固定 id + sortId，保留数据）
    if (!ColumnExists("items", "sortId"))
    {
        try {
            m_db->exec("CREATE TABLE items_new ("
                       " id INTEGER PRIMARY KEY, sortId INTEGER NOT NULL,"
                       " kind INTEGER NOT NULL DEFAULT 0,"
                       " name TEXT, abbr TEXT, path TEXT,"
                       " args TEXT, hotkey TEXT, desc TEXT,"
                       " include TEXT, exclude TEXT, sub INTEGER DEFAULT 0)");
            m_db->exec("INSERT INTO items_new(id, sortId, kind, name, abbr, path, args, hotkey, desc, include, exclude, sub)"
                       " SELECT id, COALESCE(seq, id), kind, name, abbr, path, args, hotkey, desc, include, exclude, sub FROM items");
            // 清理旧 FTS/触发器/索引
            for (const char* t : { "items_fts", "items_fts_abbr" })
            { try { m_db->exec((std::string("DROP TABLE ") + t).c_str()); } catch (const SQLite::Exception&) {} }
            for (const char* t : { "items_ai", "items_ad", "items_au" })
            { try { m_db->exec((std::string("DROP TRIGGER ") + t).c_str()); } catch (const SQLite::Exception&) {} }
            try { m_db->exec("DROP INDEX idx_items_kind"); } catch (const SQLite::Exception&) {}
            m_db->exec("DROP TABLE items");
            m_db->exec("ALTER TABLE items_new RENAME TO items");
            m_db->exec("CREATE INDEX idx_items_kind ON items(kind, sortId)");
        }
        catch (const SQLite::Exception&) { /* 迁移失败：保留旧表，功能受限 */ }
    }

    // items 老库可能缺 workdir 列：在线扩容，失败忽略
    if (!ColumnExists("items", "workdir"))
        { try { m_db->exec("ALTER TABLE items ADD COLUMN workdir TEXT"); } catch (const SQLite::Exception&) {} }

    // 鼠标手势（与 hotkey 同级：任一非空即可启动该命令）
    if (!ColumnExists("items", "gesture"))
        { try { m_db->exec("ALTER TABLE items ADD COLUMN gesture TEXT"); } catch (const SQLite::Exception&) {} }

    // final_items：派生只读池（变量展开用户命令 + 目录扫描 + Lua addCommand
    // + 外置插件命令）id 非自增：DoScan 重建时显式写入 1..N，避免自增耗尽
    m_db->exec("CREATE TABLE IF NOT EXISTS final_items ("
               " id    INTEGER PRIMARY KEY,"
               " name  TEXT, abbr TEXT, path TEXT,"
               " args  TEXT, hotkey TEXT, desc TEXT, workdir TEXT,"
               " kind  INTEGER DEFAULT 0,"
               " srcId INTEGER DEFAULT -1,"
               " iconIdx INTEGER DEFAULT -1,"
               " luaRef INTEGER DEFAULT 0,"
               " extPlugin TEXT DEFAULT '', extCmdId TEXT DEFAULT '')");
    // 老库可能缺 iconIdx/luaRef 列：在线扩容，失败忽略
    if (!ColumnExists("final_items", "iconIdx"))
        { try { m_db->exec("ALTER TABLE final_items ADD COLUMN iconIdx INTEGER DEFAULT -1"); } catch (const SQLite::Exception&) {} }
    if (!ColumnExists("final_items", "luaRef"))
        { try { m_db->exec("ALTER TABLE final_items ADD COLUMN luaRef INTEGER DEFAULT 0"); } catch (const SQLite::Exception&) {} }
    if (!ColumnExists("final_items", "workdir"))
        { try { m_db->exec("ALTER TABLE final_items ADD COLUMN workdir TEXT"); } catch (const SQLite::Exception&) {} }
    // 外置插件命令（srcId=-2）的回调凭据：仅 final 缓存用途，items 不写
    if (!ColumnExists("final_items", "extPlugin"))
        { try { m_db->exec("ALTER TABLE final_items ADD COLUMN extPlugin TEXT DEFAULT ''"); } catch (const SQLite::Exception&) {} }
    if (!ColumnExists("final_items", "extCmdId"))
        { try { m_db->exec("ALTER TABLE final_items ADD COLUMN extCmdId TEXT DEFAULT ''"); } catch (const SQLite::Exception&) {} }
    m_db->exec("CREATE INDEX IF NOT EXISTS idx_final_kind ON final_items(kind, id)");
    m_db->exec("CREATE VIRTUAL TABLE IF NOT EXISTS final_items_fts USING fts5("
               " name,"
               " content='final_items', content_rowid='id',"
               " tokenize='trigram')");
    // 注：compareMode=1（前缀）时全字母召回走本表 token 前缀（abbr: 词前缀，
    // 空格分词天然支持任意 token 开头）；compareMode=0 走 abbr LIKE 子串（QueryFinal）
    m_db->exec("CREATE VIRTUAL TABLE IF NOT EXISTS final_items_fts_abbr USING fts5("
               " abbr,"
               " content='final_items', content_rowid='id',"
               " tokenize='unicode61')");
    m_db->exec("CREATE TRIGGER IF NOT EXISTS final_items_ai AFTER INSERT ON final_items BEGIN"
               " INSERT INTO final_items_fts(rowid, name) VALUES (new.id, new.name);"
               " INSERT INTO final_items_fts_abbr(rowid, abbr) VALUES (new.id, new.abbr); END");
    m_db->exec("CREATE TRIGGER IF NOT EXISTS final_items_ad AFTER DELETE ON final_items BEGIN"
               " INSERT INTO final_items_fts(final_items_fts, rowid, name)"
               "   VALUES('delete', old.id, old.name);"
               " INSERT INTO final_items_fts_abbr(final_items_fts_abbr, rowid, abbr)"
               "   VALUES('delete', old.id, old.abbr); END");
    m_db->exec("CREATE TRIGGER IF NOT EXISTS final_items_au AFTER UPDATE ON final_items BEGIN"
               " INSERT INTO final_items_fts(final_items_fts, rowid, name)"
               "   VALUES('delete', old.id, old.name);"
               " INSERT INTO final_items_fts_abbr(final_items_fts_abbr, rowid, abbr)"
               "   VALUES('delete', old.id, old.abbr);"
               " INSERT INTO final_items_fts(rowid, name) VALUES (new.id, new.name);"
               " INSERT INTO final_items_fts_abbr(rowid, abbr) VALUES (new.id, new.abbr); END");

    // favourites：收藏列表（prefix -> name）    // favourites：收藏列表（prefix -> name）
    m_db->exec("CREATE TABLE IF NOT EXISTS favourites ("
               " prefix TEXT PRIMARY KEY,"
               " name   TEXT)");
    // 使用频率统计：key=BuildRunKey（i+dbId / p+path / n+name），
    // 独立于 final_items（后者每次 DoScan 全量重建，计数放里会丢）
    m_db->exec("CREATE TABLE IF NOT EXISTS cmd_stats ("
               " key      TEXT PRIMARY KEY,"
               " count    INTEGER DEFAULT 0,"
               " last_run INTEGER DEFAULT 0)");
}

// ---------------- 命令 ----------------

// 目录探测（供 LoadCommands / LoadFinal 判断 isDir）
// 两个要点：
//  1) INVALID_FILE_ATTRIBUTES 是 0xFFFFFFFF，直接与 FILE_ATTRIBUTE_DIRECTORY 做 &
//     会得到"是目录"的错误结论；必须先判 INVALID。
//  2) UNC 路径（\\server\share）在脱机/失效映射时 GetFileAttributes 会长时间阻塞，
//     而这两个函数运行在主线程，一律跳过探测，按非目录处理（仅影响列表图标显示）。
static bool DetectIsDir(const CString& path)
{
    if (path.IsEmpty())
        return false;
    if (path.GetLength() >= 2 && path[0] == _T('\\') && path[1] == _T('\\'))
        return false;   // UNC：避免主线程卡在网络超时上
    DWORD attr = ::GetFileAttributes(path);
    return (attr != INVALID_FILE_ATTRIBUTES) &&
           (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

bool SqliteDb::LoadCommands(std::vector<CCommand>& out) const
{
    out.clear();
    if (m_db == NULL)
        return false;
    try
    {
        SQLite::Statement st(*m_db,
            "SELECT id, sortId, kind, name, abbr, path, args, hotkey, desc, workdir,"
            " gesture"
            " FROM items WHERE kind=0 ORDER BY sortId, id");
        while (st.executeStep())
        {
            CCommand cmd;
            cmd.dbId   = st.getColumn(0).getInt64();
            cmd.sortId = st.getColumn(1).getInt64();
            cmd.name   = FromUtf8(st.getColumn(3).getString());   // name 列（原误用 col4=abbr）
            cmd.path   = FromUtf8(st.getColumn(5).getString());
            cmd.args   = FromUtf8(st.getColumn(6).getString());
            cmd.hotkey = FromUtf8(st.getColumn(7).getString());
            cmd.desc   = FromUtf8(st.getColumn(8).getString());
            cmd.workdir= FromUtf8(st.getColumn(9).getString());
            cmd.gesture= FromUtf8(st.getColumn(10).getString());
            if (cmd.path.IsEmpty())
                continue;
            if (!cmd.hotkey.IsEmpty())
                cmd.group = _T("命令");
            else
                cmd.group = _T("应用程序");
            cmd.isDir = DetectIsDir(cmd.path);
            out.push_back(std::move(cmd));
        }
        return true;
    }
    catch (const SQLite::Exception&)
    {
        return false;
    }
}

bool SqliteDb::SaveCommands(const std::vector<CCommand>& items)
{
    if (m_db == NULL)
        return false;
    try
    {
        SQLite::Transaction tx(*m_db);
        // 清空 kind=0 用户命令
        m_db->exec("DELETE FROM items WHERE kind=0");
        SQLite::Statement ins(*m_db,
            "INSERT INTO items(id, sortId, kind, name, abbr, path, args, hotkey, desc, workdir,"
            " gesture)"
            " VALUES(?, ?, 0, ?, ?, ?, ?, ?, ?, ?, ?)");
        for (size_t i = 0; i < items.size(); ++i)
        {
            const CCommand& c = items[i];
            if (c.autoScan || c.fromLua)
                continue;   // 只读/自动/Lua 动态命令不写回
            // 新命令（未分配 id）取全局 MAX(id)+1；旧命令保留固定 id
            long long id = c.dbId;
            if (id <= 0)
            {
                SQLite::Statement mx(*m_db, "SELECT COALESCE(MAX(id),0)+1 FROM items");
                mx.executeStep();
                id = mx.getColumn(0).getInt64();
            }
            ins.reset();
            ins.bind(1, id);
            ins.bind(2, c.sortId);
            ins.bind(3, ToUtf8(c.name));
            ins.bind(4, MakeAbbr(c.name));
            ins.bind(5, ToUtf8(c.path));
            ins.bind(6, ToUtf8(c.args));
            ins.bind(7, ToUtf8(c.hotkey));
            ins.bind(8, ToUtf8(c.desc));
            ins.bind(9, ToUtf8(c.workdir));
            ins.bind(10, ToUtf8(c.gesture));
            ins.exec();
        }
        tx.commit();
        DbgLog(_T("[DB] saveCommands: %d written\n"), (int)items.size());
        return true;
    }
    catch (const SQLite::Exception&)
    {
        return false;
    }
}

bool SqliteDb::ClearCommands()
{
    if (m_db == NULL)
        return false;
    try
    {
        SQLite::Transaction tx(*m_db);
        m_db->exec("DELETE FROM items WHERE kind IN (0,2)");
        tx.commit();
        return true;
    }
    catch (const SQLite::Exception&)
    {
        return false;
    }
}

// ---------------- 目录规则（kind=1，行号 = 按 seq,id 排序后的下标） ----------------

void SqliteDb::LoadDirs(int& dirCount,
                        std::vector<int>& sections,
                        std::vector<CString>& paths,
                        std::vector<CString>& includes,
                        std::vector<CString>& excludes,
                        std::vector<int>& subs) const
{
    dirCount = 0;
    sections.clear(); paths.clear(); includes.clear(); excludes.clear(); subs.clear();
    if (m_db == NULL)
        return;
    try
    {
        SQLite::Statement st(*m_db,
            "SELECT path, include, exclude, sub FROM items"
            " WHERE kind=1 ORDER BY sortId, id");
        int row = 0;
        while (st.executeStep())
        {
            CString p = FromUtf8(st.getColumn(0).getString());
            if (p.IsEmpty())
                continue;
            sections.push_back(row++);
            paths.push_back(p);
            includes.push_back(FromUtf8(st.getColumn(1).getString()));
            excludes.push_back(FromUtf8(st.getColumn(2).getString()));
            subs.push_back(st.getColumn(3).getInt());
            ++dirCount;
        }
    }
    catch (const SQLite::Exception&)
    {
    }
}

// 定位 kind=1 第 row 条的 id；失败返回 -1
static long long DirRowId(SQLite::Database& db, int row)
{
    if (row < 0)
        return -1;
    SQLite::Statement st(db,
        "SELECT id FROM items WHERE kind=1 ORDER BY sortId, id");
    int n = 0;
    while (st.executeStep())
    {
        if (n++ == row)
            return st.getColumn(0).getInt64();
    }
    return -1;
}

int SqliteDb::AppendDir(const CString& path, const CString& include,
                        const CString& exclude, int sub)
{
    if (m_db == NULL)
        return -1;
    try
    {
        // 固定 id（全表 MAX(id)+1）与 sortId（kind=1 内 MAX(sortId)+1）
        SQLite::Statement mx(*m_db, "SELECT COALESCE(MAX(id),0)+1 FROM items");
        mx.executeStep();
        long long id = mx.getColumn(0).getInt64();
        SQLite::Statement sx(*m_db, "SELECT COALESCE(MAX(sortId),0)+1 FROM items WHERE kind=1");
        sx.executeStep();
        long long sid = sx.getColumn(0).getInt64();
        SQLite::Statement ins(*m_db,
            "INSERT INTO items(id, sortId, kind, name, path, include, exclude, sub)"
            " VALUES(?, ?, 1, '', ?, ?, ?, ?)");
        ins.bind(1, id);
        ins.bind(2, sid);
        ins.bind(3, ToUtf8(path));
        ins.bind(4, ToUtf8(include));
        ins.bind(5, ToUtf8(exclude));
        ins.bind(6, sub);
        ins.exec();
        // 返回新行号
        SQLite::Statement cnt(*m_db,
            "SELECT COUNT(*) FROM items WHERE kind=1");
        cnt.executeStep();
        return cnt.getColumn(0).getInt() - 1;
    }
    catch (const SQLite::Exception&)
    {
        return -1;
    }
}

bool SqliteDb::EditDir(int row, const CString& path, const CString& include,
                       const CString& exclude, int sub)
{
    if (m_db == NULL)
        return false;
    try
    {
        long long id = DirRowId(*m_db, row);
        if (id < 0)
            return false;
        SQLite::Statement up(*m_db,
            "UPDATE items SET path=?, include=?, exclude=?, sub=? WHERE id=?");
        up.bind(1, ToUtf8(path));
        up.bind(2, ToUtf8(include));
        up.bind(3, ToUtf8(exclude));
        up.bind(4, sub);
        up.bind(5, id);
        up.exec();
        return true;
    }
    catch (const SQLite::Exception&)
    {
        return false;
    }
}

bool SqliteDb::DeleteDir(int row)
{
    if (m_db == NULL)
        return false;
    try
    {
        long long id = DirRowId(*m_db, row);
        if (id < 0)
            return false;
        SQLite::Statement del(*m_db, "DELETE FROM items WHERE id=?");
        del.bind(1, id);
        del.exec();
        return true;
    }
    catch (const SQLite::Exception&)
    {
        return false;
    }
}



// ---------------- 最终命令（final_items） ----------------

void SqliteDb::ClearFinal()
{
    if (m_db == NULL)
        return;
    try
    {
        // 单条 DELETE 本身原子；若外层已有批量事务则并入其中
        m_db->exec("DELETE FROM final_items");
    }
    catch (const SQLite::Exception&)
    {
    }
}

// id 由调用方显式传入（DoScan 重建时 1..N），避免自增耗尽；iconIdx 存系统图标索引
bool SqliteDb::AppendFinal(const CCommand& cmd, int kind, long long srcId, long long id)
{
    if (m_db == NULL)
        return false;
    try
    {
        SQLite::Statement ins(*m_db,
            "INSERT INTO final_items(id, kind, name, abbr, path, args, hotkey, desc, workdir, srcId, iconIdx, luaRef, extPlugin, extCmdId)"
            " VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");
        ins.bind(1, id);
        ins.bind(2, kind);
        ins.bind(3, ToUtf8(cmd.name));
        ins.bind(4, MakeAbbr(cmd.name));
        ins.bind(5, ToUtf8(cmd.path));
        ins.bind(6, ToUtf8(cmd.args));
        ins.bind(7, ToUtf8(cmd.hotkey));
        ins.bind(8, ToUtf8(cmd.desc));
        ins.bind(9, ToUtf8(cmd.workdir));
        ins.bind(10, srcId);
        ins.bind(11, cmd.iconIdx);
        ins.bind(12, cmd.luaRef);
        ins.bind(13, ToUtf8(cmd.extPlugin));
        ins.bind(14, ToUtf8(cmd.extCmdId));
        ins.exec();
        return true;
    }
    catch (const SQLite::Exception&)
    {
        return false;
    }
}

void SqliteDb::LoadFinal(std::vector<CCommand>& out,
                            std::vector<long long>& finalIds,
                            std::vector<int>& kinds) const
{
    out.clear();
    finalIds.clear();
    kinds.clear();
    if (m_db == NULL)
        return;
    try
    {
        SQLite::Statement st(*m_db,
            "SELECT id, kind, name, path, args, hotkey, desc, workdir, srcId, iconIdx, luaRef, extPlugin, extCmdId"
            " FROM final_items ORDER BY id");
        while (st.executeStep())
        {
            CCommand cmd;
            cmd.name   = FromUtf8(st.getColumn(2).getString());
            cmd.path   = FromUtf8(st.getColumn(3).getString());
            cmd.args   = FromUtf8(st.getColumn(4).getString());
            cmd.hotkey = FromUtf8(st.getColumn(5).getString());
            cmd.desc   = FromUtf8(st.getColumn(6).getString());
            cmd.workdir= FromUtf8(st.getColumn(7).getString());
            long long srcId = st.getColumn(8).getInt64();
            cmd.extPlugin = FromUtf8(st.getColumn(11).getString());
            cmd.extCmdId  = FromUtf8(st.getColumn(12).getString());
            cmd.fromExtPlugin = (srcId == -2 && !cmd.extPlugin.IsEmpty() &&
                                 !cmd.extCmdId.IsEmpty());
            // 允许 Lua 函数回调命令（path 为空但 luaRef>0）与外置插件回调命令
            // （path 为空但带 ext 凭据）进入搜索池
            if (cmd.path.IsEmpty() && st.getColumn(10).getInt64() <= 0 &&
                !cmd.fromExtPlugin)
                continue;
            int kind = st.getColumn(1).getInt();
            cmd.dbId = srcId;   // dbId 承载 srcId（编辑回写定位原始命令）
            cmd.iconIdx = st.getColumn(9).getInt();  // 系统图标索引
            cmd.luaRef = st.getColumn(10).getInt();  // Lua 回调引用（>0 表示函数回调）
            cmd.autoScan = (kind == kKindDir) || cmd.fromExtPlugin;   // 扫描/插件命令：只读
            cmd.fromLua = (kind == kKindCmd && srcId == -1);   // Lua 命令（DoScan 写入 srcId=-1；
                                                               // -2 是外置插件命令，不得误标）
            if (!cmd.hotkey.IsEmpty())
                cmd.group = _T("命令");
            else
                cmd.group = _T("应用程序");
            cmd.isDir = DetectIsDir(cmd.path);
            out.push_back(std::move(cmd));
            finalIds.push_back(st.getColumn(0).getInt64());
            kinds.push_back(kind);
        }
    }
    catch (const SQLite::Exception&)
    {
    }
}

void SqliteDb::QueryFinal(const CString& q, std::vector<long long>& ids,
                      bool prefixOnly) const
{
    ids.clear();
    if (m_db == NULL || q.IsEmpty())
        return;
    try
    {
        std::wstring wq(q.GetString());
        bool hasChinese = false;
        for (wchar_t wc : wq)
        {
            if (wc > 0x7F)   // 非 ASCII 视为中文/宽字符
            {
                hasChinese = true;
                break;
            }
        }
        std::string qs = ToUtf8(q);
        // 归一化：小写 + 去空白（abbr token 生成侧不分空格，"bei jing" 与 "beijing" 同效）
        std::wstring lower;
        lower.reserve(wq.length());
        for (size_t i = 0; i < wq.length(); ++i)
        {
            wchar_t c = wq[i];
            if (c == L' ' || c == L'\t' || c == 0x3000)
                continue;
            lower += static_cast<wchar_t>(towlower(c));
        }
        std::string ql = ToUtf8(CString(lower.c_str()));
        // LIKE 通配符转义（% _ 反斜杠），配合 ESCAPE 子句
        std::string esc;
        esc.reserve(ql.size() * 2);
        for (size_t i = 0; i < ql.size(); ++i)
        {
            if (ql[i] == '%' || ql[i] == '_' || ql[i] == '\\')
                esc += '\\';
            esc += ql[i];
        }

        if (!hasChinese)
        {
            if (prefixOnly)
            {
                // compareMode=1 前缀：abbr 任一 token 以查询开头（FTS5 unicode61 词前缀，
                // 空格分词天然覆盖多 token；LIKE 无法表达任意 token 前缀）。
                // 双引号按 FTS 规则成对转义
                std::string escaped = ql;
                std::string::size_type pos = 0;
                while ((pos = escaped.find('"', pos)) != std::string::npos)
                {
                    escaped.insert(pos, "\"");
                    pos += 2;
                }
                SQLite::Statement st(*m_db,
                    "SELECT f.rowid FROM final_items_fts_abbr f"
                    " WHERE final_items_fts_abbr MATCH ?"
                    " ORDER BY f.rowid");
                st.bind(1, "abbr:\"" + escaped + "\"*");
                while (st.executeStep())
                    ids.push_back(st.getColumn(0).getInt64());
            }
            else
            {
                // compareMode=0 任意位置：abbr 简拼 token 子串（LIKE 全扫，实测 5 万行
                // <10ms/键）。搜"系统"的 xt 可命中"报表系统"(bbxt)；token 空格分隔，
                // 跨 token 误拼（如 l+xz）因中间隔空格天然不中。
                SQLite::Statement st(*m_db,
                    "SELECT id FROM final_items"
                    " WHERE abbr LIKE ? ESCAPE '\\'"
                    " ORDER BY id");
                st.bind(1, "%" + esc + "%");
                while (st.executeStep())
                    ids.push_back(st.getColumn(0).getInt64());
            }
        }
        else
        {
            // 含中文 → name/path 匹配
            int cp = 0;
            for (size_t i = 0; i < wq.length(); ++i)
            {
                ++cp;
                if (wq[i] >= 0xD800 && wq[i] <= 0xDBFF && i + 1 < wq.length())
                    ++i;   // 代理对
            }
            std::string escs;   // 中文查询的 LIKE 转义（UTF-8 逐字节；中文不含通配符，仅防御）
            escs.reserve(qs.size() * 2);
            for (size_t i = 0; i < qs.size(); ++i)
            {
                if (qs[i] == '%' || qs[i] == '_' || qs[i] == '\\')
                    escs += '\\';
                escs += qs[i];
            }
            if (prefixOnly)
            {
                // compareMode=1：name 或 path 以查询开头（对齐原版 commandName 前缀比较；
                // UTF-8 前导字节唯一，中文前缀按字节比较语义正确）
                SQLite::Statement st(*m_db,
                    "SELECT id FROM final_items"
                    " WHERE (name LIKE ? ESCAPE '\\' OR path LIKE ? ESCAPE '\\')"
                    " ORDER BY id");
                std::string like = escs + "%";
                st.bind(1, like);
                st.bind(2, like);
                while (st.executeStep())
                    ids.push_back(st.getColumn(0).getInt64());
            }
            else if (cp >= 3)
            {
                // FTS 短语：用户输入中的双引号会破坏查询语法，先按 FTS 规则转义
                std::string qq = qs;
                std::string::size_type pos = 0;
                while ((pos = qq.find('"', pos)) != std::string::npos)
                {
                    qq.insert(pos, "\"");   // 前插一个引号成对转义
                    pos += 2;
                }
                SQLite::Statement st(*m_db,
                    "SELECT f.rowid FROM final_items_fts f"
                    " WHERE final_items_fts MATCH ?"
                    " ORDER BY f.rowid");
                st.bind(1, "\"" + qq + "\"");
                while (st.executeStep())
                    ids.push_back(st.getColumn(0).getInt64());
            }
            else
            {
                // 2 字符中文：trigram 不支持，走 LIKE 子串
                SQLite::Statement st(*m_db,
                    "SELECT id FROM final_items"
                    " WHERE (name LIKE ? ESCAPE '\\' OR path LIKE ? ESCAPE '\\')"
                    " ORDER BY id");
                std::string like = "%" + escs + "%";
                st.bind(1, like);
                st.bind(2, like);
                while (st.executeStep())
                    ids.push_back(st.getColumn(0).getInt64());
            }
        }
    }
    catch (const SQLite::Exception&)
    {
        ids.clear();
    }
}

// ---------------- 收藏（favourites） ----------------

CString SqliteDb::FavGet(const CString& prefix) const
{
    if (m_db == NULL || prefix.IsEmpty())
        return CString();
    try
    {
        SQLite::Statement st(*m_db,
            "SELECT name FROM favourites WHERE prefix=?");
        st.bind(1, ToUtf8(prefix));
        if (st.executeStep())
            return FromUtf8(st.getColumn(0).getString());
    }
    catch (const SQLite::Exception&)
    {
    }
    return CString();
}

bool SqliteDb::FavSet(const CString& prefix, const CString& name)
{
    if (m_db == NULL || prefix.IsEmpty())
        return false;
    try
    {
        SQLite::Statement st(*m_db,
            "INSERT OR REPLACE INTO favourites(prefix, name) VALUES(?, ?)");
        st.bind(1, ToUtf8(prefix));
        st.bind(2, ToUtf8(name));
        st.exec();
        return true;
    }
    catch (const SQLite::Exception&)
    {
        return false;
    }
}

// 使用频率 +1（UPSERT：存在则累加并更新时间戳，否则插入）。
// last_run 为 Unix 秒（::time(NULL)，GetTickCount 不适合做持久时间戳）。
bool SqliteDb::RunOnce(const std::string& key)
{
    if (m_db == NULL || key.empty())
        return false;
    try
    {
        SQLite::Statement st(*m_db,
            "INSERT INTO cmd_stats(key, count, last_run) VALUES(?, 1, ?)"
            " ON CONFLICT(key) DO UPDATE SET"
            "   count = count + 1, last_run = excluded.last_run");
        st.bind(1, key);
        st.bind(2, static_cast<long long>(::time(NULL)));
        st.exec();
        return true;
    }
    catch (const SQLite::Exception&)
    {
        return false;
    }
}

// 全量读取统计表 -> key->count（DoScan 后台线程用独立连接调用）
bool SqliteDb::LoadRunCounts(std::unordered_map<std::string, int>& out) const
{
    out.clear();
    if (m_db == NULL)
        return false;
    try
    {
        SQLite::Statement st(*m_db, "SELECT key, count FROM cmd_stats");
        while (st.executeStep())
            out[st.getColumn(0).getString()] = st.getColumn(1).getInt();
        return true;
    }
    catch (const SQLite::Exception&)
    {
        return false;
    }
}

// 执行裸 SQL（批量事务控制用；失败返回 false，不抛异常）
bool SqliteDb::ExecSQL(const char* sql)
{
    if (m_db == NULL)
        return false;
    try
    {
        m_db->exec(sql);
        return true;
    }
    catch (const SQLite::Exception&)
    {
        return false;
    }
}
