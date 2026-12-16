//------------------------------------------------------------------------------
// PinyinFilter.cpp - 中文简拼（首字母）过滤实现（表驱动，见 PinyinTable.h）
// CharToInitial/ToInitials: 首字母（覆盖 CJK 扩展A + 基本区全部有读音字符，多音取主读音）
// BuildTokens:  生成简拼检索 token 集（汉字段首字母串多音变体 + ASCII 段字符 + 整名连写）
// Match:        名称直配 + 简拼 token 前缀/包含，支持缩写、混排
#include "stdafx.h"
#include "PinyinFilter.h"
#include "PinyinTable.h"

#include <algorithm>
#include <cwctype>

namespace Pinyin
{
    namespace
    {
        // 首字母编码（0-25=a-z，26-35=0-9）→ ASCII 字符
        char EncToChar(unsigned short enc)
        {
            return (enc < 26) ? static_cast<char>('a' + enc)
                              : static_cast<char>('0' + (enc - 26));
        }

        // kPolyData 升序二分：命中返回行号，否则 -1
        int PolyFind(unsigned short off)
        {
            int lo = 0, hi = static_cast<int>(kPolyCount) - 1;
            while (lo <= hi)
            {
                int mid = (lo + hi) / 2;
                if (kPolyData[mid][0] == off) return mid;
                if (kPolyData[mid][0] < off) lo = mid + 1;
                else hi = mid - 1;
            }
            return -1;
        }

        // 表查询：单字符 → 编码列表（0xFFFF 项跳过）。多音全部，主读音在前。
        unsigned LookupEncodes(wchar_t wc, unsigned short* out, unsigned cap)
        {
            unsigned n = 0;
            unsigned cp = static_cast<unsigned>(wc);
            if (cp < 128)
            {
                unsigned short v = kAsciiSyl[cp];
                if (v != kPinNone && n < cap) out[n++] = v;
                return n;
            }
            unsigned off = cp - kPinBase;
            if (off >= kPinSpan)
                return 0;
            unsigned short v = kMain[off];
            if (v != kPinNone)
            {
                if (n < cap) out[n++] = v;
                return n;
            }
            int row = PolyFind(static_cast<unsigned short>(off));
            if (row >= 0)
            {
                unsigned cnt = kPolyData[row][1], start = kPolyData[row][2];
                for (unsigned i = 0; i < cnt && n < cap; ++i)
                    out[n++] = kPolySyl[start + i];
            }
            return n;
        }
    }

    std::vector<wchar_t> CharInitialOptions(wchar_t wc)
    {
        std::vector<wchar_t> out;
        unsigned short buf[8];
        unsigned n = LookupEncodes(wc, buf, 8);
        for (unsigned i = 0; i < n; ++i)
            out.push_back(static_cast<wchar_t>(EncToChar(buf[i])));
        return out;
    }

    TCHAR CharToInitial(wchar_t wc)
    {
        if (wc >= L'A' && wc <= L'Z')
            return static_cast<TCHAR>(wc + 32);
        if (wc < 0x80)
            return static_cast<TCHAR>(wc);   // a-z/0-9 及其他 ASCII 原样
        unsigned short buf[8];
        unsigned n = LookupEncodes(wc, buf, 8);
        if (n > 0)
            return static_cast<TCHAR>(EncToChar(buf[0]));   // 主读音首字母
        return static_cast<TCHAR>(wc > 0xFF ? _T('?') : wc);
    }

    std::wstring ToInitials(const std::wstring& text)
    {
        std::wstring result;
        result.reserve(text.length());
        for (size_t i = 0; i < text.length(); ++i)
        {
            TCHAR c = CharToInitial(text[i]);
            if (c != _T('?'))
                result += c;
        }
        return result;
    }

    namespace
    {
        bool IsAsciiUnit(wchar_t wc)
        {
            return (wc >= L'0' && wc <= L'9')
                || (wc >= L'a' && wc <= L'z')
                || (wc >= L'A' && wc <= L'Z');
        }

        const size_t kCap = 64;        // 多音笛卡尔积组合上限（防爆）

        void AddToken(std::vector<std::string>& toks, std::vector<std::string>& seen,
                      const std::string& s)
        {
            if (s.empty() || s.size() > 128)
                return;
            if (std::find(seen.begin(), seen.end(), s) != seen.end())
                return;
            seen.push_back(s);
            toks.push_back(s);
        }

        // cur × opts 笛卡尔展开，总量受 cap 限制
        void ProductExpand(std::vector<std::string>& cur,
                           const std::vector<std::string>& opts, size_t cap)
        {
            std::vector<std::string> nxt;
            for (size_t a = 0; a < cur.size() && nxt.size() < cap; ++a)
                for (size_t b = 0; b < opts.size() && nxt.size() < cap; ++b)
                    nxt.push_back(cur[a] + opts[b]);
            cur.swap(nxt);
        }
    }

    std::vector<std::string> BuildTokens(const std::wstring& text)
    {
        // 段 = 最大连续 ASCII 字母数字串 或 最大连续汉字串，其他字符断段；
        // 每段产出各单元首字母笛卡尔积组合（多音变体），
        // 另附整名连写串（旧版 ToInitials 语义，跨段），AddToken 去重。
        std::vector<std::string> toks, seen;
        size_t i = 0, n = text.length();
        while (i < n)
        {
            wchar_t wc = text[i];
            // 收集本段各单元的候选首字母（每个候选一个单字符 string）
            std::vector<std::vector<std::string> > units;
            if (IsAsciiUnit(wc))
            {
                while (i < n && IsAsciiUnit(text[i]))
                {
                    units.push_back(std::vector<std::string>(
                        1, std::string(1, static_cast<char>(towlower(text[i])))));
                    ++i;
                }
            }
            else
            {
                unsigned short buf[8];
                while (i < n && !IsAsciiUnit(text[i]))
                {
                    unsigned cnt = (text[i] >= 0x80)
                        ? LookupEncodes(text[i], buf, 8) : 0;
                    if (cnt == 0)
                        break;   // 分隔符断段
                    std::vector<std::string> opts;
                    for (unsigned k = 0; k < cnt; ++k)
                    {
                        std::string ch(1, EncToChar(buf[k]));
                        if (std::find(opts.begin(), opts.end(), ch) == opts.end())
                            opts.push_back(ch);
                    }
                    std::sort(opts.begin(), opts.end());
                    units.push_back(opts);
                    ++i;
                }
            }
            if (units.empty())
            {
                ++i;
                continue;
            }
            // 段内笛卡尔积 → 该段全部首字母缩写串（长度=段长，多音变体受 cap 截断）
            std::vector<std::string> cur(1, std::string());
            for (size_t u = 0; u < units.size(); ++u)
            {
                ProductExpand(cur, units[u], kCap);
                if (cur.empty())
                    break;
            }
            for (size_t k = 0; k < cur.size(); ++k) AddToken(toks, seen, cur[k]);
        }
        // 整名连写串：跨段首字母拼接（"报表2024"→"bb2024"，搜"bb2"可命中）
        {
            std::string cont;
            for (size_t k = 0; k < text.length(); ++k)
            {
                wchar_t cw = text[k];
                if (IsAsciiUnit(cw))
                    cont += static_cast<char>(towlower(cw));
                else if (cw >= 0x80)
                {
                    unsigned short buf[8];
                    if (LookupEncodes(cw, buf, 8) > 0)
                        cont += EncToChar(buf[0]);   // 主读音首字母
                }
            }
            AddToken(toks, seen, cont);
        }
        return toks;
    }

    namespace
    {
        // 归一化查询：转小写 + 去所有空白
        std::wstring NormalizeQuery(const std::wstring& s)
        {
            std::wstring out;
            out.reserve(s.length());
            for (size_t i = 0; i < s.length(); ++i)
            {
                wchar_t c = s[i];
                if (c == L' ' || c == L'\t' || c == 0x3000)
                    continue;
                out += static_cast<wchar_t>(towlower(c));
            }
            return out;
        }
    }

    bool Match(const std::wstring& name, const std::wstring& query, int mode)
    {
        if (query.empty())
            return true;

        std::wstring n = name, q = query;
        std::transform(n.begin(), n.end(), n.begin(),
            [](wchar_t c){ return static_cast<wchar_t>(towlower(c)); });
        std::transform(q.begin(), q.end(), q.begin(),
            [](wchar_t c){ return static_cast<wchar_t>(towlower(c)); });
        // 名称直接匹配：保留查询原样（含空格），沿用旧语义
        if (mode == CM_PREFIX)
        {
            if (n.rfind(q, 0) == 0)
                return true;
        }
        else if (n.find(q) != std::wstring::npos)
            return true;

        // 简拼 token 匹配：token 全 ASCII，仅当查询为 ASCII 才有意义；比对前去空白
        std::wstring nq = NormalizeQuery(query);
        bool qAscii = true;
        for (size_t i = 0; i < nq.length(); ++i)
            if (nq[i] > 0x7F) { qAscii = false; break; }
        if (!qAscii)
            return false;
        std::string aq;
        for (size_t i = 0; i < nq.length(); ++i)
            aq += static_cast<char>(nq[i]);

        std::vector<std::string> toks = BuildTokens(name);
        for (size_t i = 0; i < toks.size(); ++i)
        {
            const std::string& t = toks[i];
            if (mode == CM_PREFIX)
            {
                if (t.size() >= aq.size()
                    && std::equal(aq.begin(), aq.end(), t.begin()))
                    return true;
            }
            else if (t.find(aq) != std::string::npos)
                return true;
        }
        return false;
    }
}
