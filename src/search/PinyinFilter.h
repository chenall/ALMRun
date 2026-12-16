//------------------------------------------------------------------------------
// PinyinFilter.h - 中文简拼（首字母）过滤（表驱动，见 PinyinTable.h）
// 覆盖 CJK 扩展A + 基本区全部有读音字符；多音字全组合，检索只用简拼
#pragma once

#include "stdafx.h"
#include <string>
#include <vector>

namespace Pinyin
{
    // 单个字符 → 拼音首字母（汉字返回 a-z，ASCII 字母转小写，数字/其他原样）
    // 多音字取主读音；无读音生僻字：宽字符返回 '?'，窄字符原样（旧行为保持）
    TCHAR CharToInitial(wchar_t wc);

    // 单个字符的首字母候选（多音字全部，主读音在前；无读音返回空）
    std::vector<wchar_t> CharInitialOptions(wchar_t wc);

    // 生成字符串的拼音首字母串（非汉字字符转小写保留，'?' 丢弃）
    std::wstring ToInitials(const std::wstring& text);

    // 生成简拼检索 token 集：ASCII 连续段各字符 / 汉字段首字母串（多音组合）/
    // ASCII 段整串组合 / 整名连写串（跨段，旧版 ToInitials 语义）
    std::vector<std::string> BuildTokens(const std::wstring& text);

    // 匹配模式
    enum MatchMode
    {
        CM_ANYWHERE = 0,   // 任意位置匹配
        CM_PREFIX   = 1,   // 前缀匹配
        CM_CUSTOM   = 2,   // 自定义 Lua（暂用任意位置）
    };

    // 过滤匹配：名称直接包含/前缀（大小写不敏感），
    // 或任一简拼 token 前缀/包含查询（查询去空白，非 ASCII 查询不走 token）
    bool Match(const std::wstring& name, const std::wstring& query,
               int mode = CM_ANYWHERE);
}
