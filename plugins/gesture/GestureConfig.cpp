// GestureConfig.cpp - 手势插件配置读写 + 宿主旧配置自动迁移
#include "stdafx.h"
#include "GestureConfig.h"

// ---- 规则表序列化（[gesture_rules] 段；与宿主旧格式完全一致，可无损往返）----

static CString EncodeRule(const CGestureRule& r)
{
    CString s;
    s.Format(_T("%s|%s|%s|%d|%d"),
             (LPCTSTR)r.process, (LPCTSTR)r.cls, (LPCTSTR)r.title,
             r.action, r.enabled ? 1 : 0);
    return s;
}

static bool DecodeRule(const CString& line, CGestureRule& r)
{
    // 进程名|类名|标题|action|enabled
    CString fields[5];
    int n = 0, start = 0;
    while (n < 5)
    {
        int pos = line.Find(_T('|'), start);
        if (pos < 0)
        {
            fields[n++] = line.Mid(start);
            break;
        }
        fields[n++] = line.Mid(start, pos - start);
        start = pos + 1;
    }
    if (n < 5)
        return false;
    r.process = fields[0];  r.process.Trim();  r.process.MakeLower();
    r.cls     = fields[1];  r.cls.Trim();
    r.title   = fields[2];  r.title.Trim();
    r.action  = _ttoi(fields[3]);
    r.enabled = _ttoi(fields[4]) != 0;
    if (r.action < GRULE_DISABLE || r.action > GRULE_ENABLE)
        r.action = GRULE_DISABLE;
    return !r.process.IsEmpty() || !r.cls.IsEmpty() || !r.title.IsEmpty();
}

void GestureConfig::MigrateBlacklist()
{
    if (!rules.empty() || blacklist.IsEmpty())
        return;   // 已有规则 / 无旧字段：无需迁移
    int start = 0;
    for (;;)
    {
        CString tok = blacklist.Tokenize(_T(";,"), start);
        if (tok.IsEmpty())
            break;
        tok.Trim();
        tok.MakeLower();
        if (tok.IsEmpty())
            continue;
        CGestureRule r;
        r.process = tok;
        r.action  = GRULE_DISABLE;
        r.enabled = true;
        rules.push_back(r);
    }
}

bool GestureConfig::Load(LPCTSTR file)
{
    rules.clear();
    enabled    = ::IniReadInt(_T("gesture"), _T("Enable"), 0, file) != 0;
    button     = ::IniReadInt(_T("gesture"), _T("Button"), 0, file);
    if (button < 0 || button > 2)
        button = 0;
    modifier   = ::IniReadInt(_T("gesture"), _T("Modifier"), 0, file);
    if (modifier < GMOD_NONE || modifier > GMOD_XBTN2)
        modifier = GMOD_NONE;
    int rawDist = ::IniReadInt(_T("gesture"), _T("MinDistance"), 20, file);
    minDist = rawDist < 4 ? 4 : (rawDist > 200 ? 200 : rawDist);
    timeoutMs  = ::IniReadInt(_T("gesture"), _T("TimeoutMs"), 3000, file);
    if (timeoutMs < 0)
        timeoutMs = 0;
    showTrail  = ::IniReadInt(_T("gesture"), _T("ShowTrail"), 1, file) != 0;
    trailColor = ::IniReadString(_T("gesture"), _T("TrailColor"), _T(""), file);
    int rawW = ::IniReadInt(_T("gesture"), _T("TrailWidth"), 3, file);
    trailWidth = rawW < 1 ? 1 : (rawW > 12 ? 12 : rawW);
    matchMode  = ::IniReadInt(_T("gesture"), _T("MatchMode"), 0, file) != 0 ? 1 : 0;
    inMainWnd  = ::IniReadInt(_T("gesture"), _T("InMainWindow"), 0, file) != 0;
    blacklist  = ::IniReadString(_T("gesture"), _T("Blacklist"), _T(""), file);
    ruleMode   = ::IniReadInt(_T("gesture_rules"), _T("Mode"), 0, file) != 0 ? 1 : 0;
    int count  = ::IniReadInt(_T("gesture_rules"), _T("Count"), 0, file);
    for (int i = 0; i < count && i < 256; ++i)
    {
        CString key;
        key.Format(_T("%d"), i);
        CString line = ::IniReadString(_T("gesture_rules"), key, _T(""), file);
        if (line.IsEmpty())
            continue;
        CGestureRule r;
        if (DecodeRule(line, r))
            rules.push_back(r);
    }
    MigrateBlacklist();
    return true;
}

void GestureConfig::Save(LPCTSTR file) const
{
    ::IniWriteInt(_T("gesture"), _T("Enable"), enabled ? 1 : 0, file);
    ::IniWriteInt(_T("gesture"), _T("Button"), button, file);
    ::IniWriteInt(_T("gesture"), _T("Modifier"), modifier, file);
    ::IniWriteInt(_T("gesture"), _T("MinDistance"), minDist, file);
    ::IniWriteInt(_T("gesture"), _T("TimeoutMs"), timeoutMs, file);
    ::IniWriteInt(_T("gesture"), _T("ShowTrail"), showTrail ? 1 : 0, file);
    ::IniWriteString(_T("gesture"), _T("TrailColor"), trailColor, file);
    ::IniWriteInt(_T("gesture"), _T("TrailWidth"), trailWidth, file);
    ::IniWriteInt(_T("gesture"), _T("MatchMode"), matchMode ? 1 : 0, file);
    ::IniWriteInt(_T("gesture"), _T("InMainWindow"), inMainWnd ? 1 : 0, file);
    // blacklist 不再写回（已迁移为规则；旧键在迁移时随段改名一并消失）
    ::IniWriteInt(_T("gesture_rules"), _T("Mode"), ruleMode ? 1 : 0, file);
    CString s;
    s.Format(_T("%d"), (int)rules.size());
    ::IniWriteString(_T("gesture_rules"), _T("Count"), s, file);
    for (size_t i = 0; i < rules.size(); ++i)
    {
        CString key;
        key.Format(_T("%d"), (int)i);
        ::IniWriteString(_T("gesture_rules"), key, EncodeRule(rules[i]), file);
    }
    // 清掉多余的旧规则键（规则被删除后残留）
    int loaded = ::IniReadInt(_T("gesture_rules"), _T("Count"), 0, file);
    for (int i = (int)rules.size(); i < loaded; ++i)
    {
        CString key;
        key.Format(_T("%d"), i);
        ::IniWriteString(_T("gesture_rules"), key, NULL, file);
    }
}

// ---- 宿主旧配置自动迁移 ----

bool GestureConfig::MigrateFromHostIni(LPCTSTR hostIni, LPCTSTR pluginIni)
{
    DWORD attr = ::GetFileAttributes(pluginIni);
    if (attr != INVALID_FILE_ATTRIBUTES)
        return false;   // 插件 ini 已存在：绝不覆盖

    // 宿主 ini 是否真的有旧 [gesture] 段（Enable 键存在与否作为判据）
    CString probe = ::IniReadString(_T("gesture"), _T("Enable"), _T(""), hostIni);
    if (probe.IsEmpty())
        return false;

    // 逐键搬运 [gesture] 段
    static const TCHAR* kKeys[] =
    {
        _T("Enable"), _T("Button"), _T("Modifier"), _T("MinDistance"),
        _T("TimeoutMs"), _T("ShowTrail"), _T("TrailColor"), _T("TrailWidth"),
        _T("MatchMode"), _T("InMainWindow"), _T("Blacklist"),
    };
    for (int i = 0; i < (int)(_countof(kKeys)); ++i)
    {
        CString v = ::IniReadString(_T("gesture"), kKeys[i], _T(""), hostIni);
        if (!v.IsEmpty())
            ::IniWriteString(_T("gesture"), kKeys[i], v, pluginIni);
    }
    // [gesture_rules] 段
    int count = ::IniReadInt(_T("gesture_rules"), _T("Count"), 0, hostIni);
    if (count > 0)
    {
        CString mode = ::IniReadString(_T("gesture_rules"), _T("Mode"), _T("0"), hostIni);
        ::IniWriteString(_T("gesture_rules"), _T("Mode"), mode, pluginIni);
        CString c;
        c.Format(_T("%d"), count);
        ::IniWriteString(_T("gesture_rules"), _T("Count"), c, pluginIni);
        for (int i = 0; i < count && i < 256; ++i)
        {
            CString key;
            key.Format(_T("%d"), i);
            CString line = ::IniReadString(_T("gesture_rules"), key, _T(""), hostIni);
            if (!line.IsEmpty())
                ::IniWriteString(_T("gesture_rules"), key, line, pluginIni);
        }
    }

    // 宿主 ini 旧段改名保留备份（[gesture] → [gesture_migrated]），避免
    // 老版本回滚丢配置；不直接删除，尊重用户数据。
    for (int i = 0; i < (int)(_countof(kKeys)); ++i)
    {
        CString v = ::IniReadString(_T("gesture"), kKeys[i], _T(""), hostIni);
        if (!v.IsEmpty())
            ::IniWriteString(_T("gesture_migrated"), kKeys[i], v, hostIni);
        ::IniWriteString(_T("gesture"), kKeys[i], NULL, hostIni);
    }
    count = ::IniReadInt(_T("gesture_rules"), _T("Count"), 0, hostIni);
    if (count > 0)
    {
        CString mode = ::IniReadString(_T("gesture_rules"), _T("Mode"), _T("0"), hostIni);
        ::IniWriteString(_T("gesture_rules_migrated"), _T("Mode"), mode, hostIni);
        CString c;
        c.Format(_T("%d"), count);
        ::IniWriteString(_T("gesture_rules_migrated"), _T("Count"), c, hostIni);
        for (int i = 0; i < count && i < 256; ++i)
        {
            CString key;
            key.Format(_T("%d"), i);
            CString line = ::IniReadString(_T("gesture_rules"), key, _T(""), hostIni);
            if (!line.IsEmpty())
                ::IniWriteString(_T("gesture_rules_migrated"), key, line, hostIni);
            ::IniWriteString(_T("gesture_rules"), key, NULL, hostIni);
        }
        ::IniWriteString(_T("gesture_rules"), _T("Mode"), NULL, hostIni);
        ::IniWriteString(_T("gesture_rules"), _T("Count"), NULL, hostIni);
    }
    return true;
}
