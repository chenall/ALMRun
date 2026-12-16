# ALMRun（重构版）

*******
  `ALMRun` 是一个快速启动工具——小巧、绿色、随叫随到。常驻托盘，热键唤起，输入即筛选，回车即运行；开启后可以完全不在意它的存在，需要时按一下热键它就出现。

   基本功能：　快速启动，热键管理．  
   扩展功能：　使用LUA脚本来进行功能扩展，程序内置一些常用的API可直接调用（比如模拟键盘或鼠标输入、窗口管理、自动登录等），使用[luajit]作为LUA引擎，功能强大。
     
   出生日期：　2013-03-31
   当前版本:   V2.0（完整版本号 2.0.<yyMM>.<dHH>，构建时自动生成）
   
   灵感源自[Merry]，结合了[ALTRun]的优点，经过多次改进增强，现在 [ALTRun] 上面可以实现的功能，使用`ALMRun`都可以实现了，并且`ALMRun`直接支持`ALTRun`的配置文件，并保持和`ALTRun`一样的使用使用习惯，很容易就可以直接上手。
   V1 版直接在 `Merry` 基础上修改增强，因考虑跨平台而使用较重的 wxWidgets 框架；V2 版借助 AI 完全使用 C++ 原生重写，在尽量保持与旧版兼容的前提下大幅精简依赖。体积对比：**V1 末版主程序 4.6 MB → V2 仅 2.96 MB（不到 3 MB）**，且内置 Lua / Everything 支持、无需任何额外 DLL，更加轻量。

目录
---------------------------------------

* [基本功能](#基本功能)
* [扩展功能](#扩展功能)
* [配置](#配置)
* [编译](#编译)
* [下载](#下载)
* [相关资源](#相关资源)
* [许可与致谢](#许可与致谢)

基本功能
======================================

### 程序快捷键

| 按键 | 功能 |
|---|---|
| `Alt+R` | 显示 / 隐藏主窗口（全局，可配置） |
| `Alt+L` | 运行上一个命令（全局，可配置） |
| `Alt+C` | 打开参数配置 |
| `Alt+S` | 打开命令管理器 |
| `Alt+X` | 退出程序 |
| `Tab` | 进入参数输入模式（选定当前条目） |
| `Ctrl+1..9` | 启动结果列表中对应序号的命令 |
| `Enter` | 运行选中的命令 |
| `↑ / ↓` | 在结果列表中移动选择 |
| `Esc` | 清空搜索 → 再按隐藏窗口 |
| `F2` | 编辑当前命令 |
| `Insert` | 添加新命令 |
| `Ctrl+D` | 定位到所选命令文件所在位置（快捷方式解析到目标） |
| `F5` | 刷新命令列表 |
| `F1` | 关于窗口 |

> 上表中 `Alt+R/L/C/S/X` 为默认值，均可在参数配置中录制修改（支持 `A-R`、`Alt+Ctrl+Y`、`F9`、`Ctrl+Space` 等写法，留空可禁用）。全局热键以 `RegisterHotKey` 实现。

### 基本操作

输入要启动的程序名即可实时筛选列表，支持**任意位置匹配**与**中文拼音首字母**（如输入 `jsb` 命中「记事本」）。选中后回车启动；需要参数时按 `Tab` 进入参数模式。若勾选「仅剩一项时立即执行」，唯一命中时直接运行。

- **主窗口 / 托盘图标**：右键菜单可打开参数配置、命令管理器、刷新命令、退出。
- **命令管理器**：`Alt+S` 打开，支持添加 / 编辑 / 删除 / 定位 / 拖放排序 / 导入导出；采用编辑缓冲（保存才落库），支持 Ctrl/Shift 多选批量删除。
- **拖放 / 发送到**：把文件、文件夹拖到主窗口或程序图标上即可批量添加为命令；也支持资源管理器右键「发送到」。
- **搜索扩展**：安装 Everything 后，本地命中不足时自动兜底搜索文件，或用 `e:` 前缀强制搜索（见 [扩展功能](#everything-搜索)）。

### 命令特殊参数

写在命令中的占位符，执行时自动替换为对应内容：

| 参数 | 含义 |
|---|---|
| `{%p}` | 用户输入的参数（可选） |
| `{%p+}` | 强制型参数：含此占位符的命令执行时必须输入参数 |
| `{%c}` | 剪贴板内容 |
| `{%wt}` | 当前窗口标题 |
| `{%wd}` | 当前窗口句柄 |

### 命令前缀(使用 ALTRUN 习惯的用户可参考使用)

写在命令最前面（可组合，如 `>@notepad.exe` 表示以管理员权限隐藏运行记事本）：

| 前缀 | 含义 |
|---|---|
| `?` | 唯一进程：目标已在运行则激活已有窗口，不重复启动（per-command） |
| `@` | 隐藏运行 |
| `*` | 强制管理员运行（无条件） |
| `>` | 管理员运行（NT6 及以上） |
| `+` | 强制参数：运行前弹出参数输入框 |
| `|` | 前缀结束分隔符（其后的内容属于命令本身） |

### 内置环境变量

| 变量 | 含义 |
|---|---|
| `%ALMRUN_SYS%` | 操作系统原生架构，`x86` 或 `x64` |
| `%ALMRUN_HOME%` | 程序所在目录 |
| `%ALMRUN_DRIVE%` | 程序所在磁盘（如 `C:`） |
| `%ALMRUN_ROOT%` | 默认根目录（等于程序目录） |
| `%ALMRUN_EXPLORER%` | 默认文件管理器（`explorer`） |
| `%ALMRUN_CONFIG_PATH%` | 配置 / exe 根路径（Lua 脚本可用） |
| `%Desktop%` / `%Programs%` | 当前用户桌面 / 程序文件夹 |
| `%CommonDesktop%` / `%CommonPrograms%` | 所有用户桌面 / 程序文件夹 |

### 原版配置兼容

ALTRun / 旧版 ALMRun 用户可以无缝过渡：

- 把 `ALTRun` 的 `ShortCutList.txt` 复制到程序目录即可读取原版命令；也可在命令管理器用「导入」把它合并进 SQLite 命令库。
- 原版 `ALMRun.ini` 自动识别并**一次性迁移**到 `config\almrun.db`。
- 热键格式兼容原版写法（`A-R`、`A-C-c`、`Alt + Ctrl + Y`、`F9` 等），自动转换。

扩展功能
======================================

### Lua 脚本扩展

使用 [LuaJIT]（已静态链接进 exe，无需 `lua51.dll`），把脚本放到 `LuaEx\sample\*.lua` 即可扩展功能，内置 60+ API 可直接调用（模拟键鼠、窗口管理、文件操作、剪贴板、配置读写、定时器、手势注册等）。启动链为 `LuaEx\ALMRun.lua` → `LuaEx\base.lua` → `LuaEx\sample\*.lua`（下划线开头的文件 / 目录跳过）。脚本**同时支持 GBK 与 UTF-8 编码**，原版 GBK 脚本无需改动即可运行。

```lua
-- 动态添加一条命令（带热键与手势）
addCommand {
    name = "记事本",
    cmd  = "notepad.exe",
    key  = "Ctrl+Alt+N",
    gesture = "RDL",
}

-- 执行钩子：返回 true 自行接管命令，返回 false/nil 放行给主程序
function CmdCallFunc(exe, args, workDir, show)
    -- ... 自定义执行逻辑
    return false
end
```

> 调用 API 建议用 `xpcall(addCommand, error_hook, {...})` 包裹，避免脚本出错中断后续加载。完整 API 签名见 [`doc/lua_api.txt`](dist/doc/lua_api.txt)。

### 插件系统

宿主提供统一的插件框架（契约头 [`plugin_api/AlmrunPluginApi.h`](plugin_api/AlmrunPluginApi.h)，**纯 C ABI，`apiVer` 强绑定 = 3**）。插件是 `plugins\<name>\<name>.dll`，配置自持于同目录的 `<name>.ini`。通过能力位（kinds）声明能力：

| 能力位 | 含义 |
|---|---|
| `ALMRUN_PCF_GESTURE` | 鼠标手势 |
| `ALMRUN_PCF_COMMANDS` | 命令列表提供者 |
| `ALMRUN_PCF_QUERY` | 动态查询 |
| `ALMRUN_PCF_PAGE` | 宿主内嵌配置页（推荐） |
| `ALMRUN_PCF_CONFIG` | 弹窗式配置（已废弃，仅为兼容旧插件保留） |

仓库内含两个示例插件：`plugins\cmdsample`（命令提供者 + 内嵌配置页，可作开发模板）与 `plugins\gesture`（鼠标手势）。插件与宿主同仓库、同版本构建分发。

### 鼠标手势

全局鼠标手势由 `plugins\gesture\gesture.dll` 提供（删除该目录即完全关闭手势）。在任意窗口按住触发键拖出方向序列（如上→右→下 = `URD`）即可执行绑定的命令，手势与热键同级，都是命令的一个属性。

- **绑定**：添加 / 编辑命令时点击「鼠标手势」行录制；或用 Lua `RegisterGesture("RDL", function() ... end)`。
- **默认关闭**：首次启用需到插件设置页勾选 `Enable`；可配置触发键、辅助键、最小距离、轨迹显示、超时等。
- **冲突处理**：支持程序例外规则（按进程名 / 窗口类名 / 标题子串匹配，支持通配），对浏览器、全屏游戏等自带手势的程序让位；管理员权限窗口自动放行。

### Everything 搜索

集成 [Everything] 索引实现文件快速搜索（WM_COPYDATA IPC 直连，**零外部 DLL 依赖**）。需安装并运行 Everything（1.4 / 1.5 均可）。输入 `e:xxx` 强制搜索，或本地命令命中不足时自动兜底；结果置底显示并带 `[E]` 标记。

配置
======================================

**绿色部署**：所有用户数据都在 exe 目录下的 `config\`（首次运行自动创建），无需安装、不写注册表（自启动除外）。

| 文件 | 用途 |
|---|---|
| `config\ALMRun.ini` | 主配置：热键、行为开关、Everything、皮肤等，固定 UTF-8 无 BOM |
| `config\almrun.db` | SQLite 命令库（`items` 原始命令 + `final_items` 展开命令，含 FTS5 索引） |
| `config\skin.skn` | Executor 风格皮肤（可选）；无皮肤时使用内置深浅主题 |
| `LuaEx\sample\*.lua` | 用户 Lua 扩展脚本 |
| `plugins\<name>\` | 外置插件目录 |

常用配置可直接在参数配置界面（`Alt+C`）修改并即时生效；更多高级键（扫描周期、环境变量展开、排序策略等）可编辑 `config\ALMRun.ini`。


编译
======================================

### 环境要求

- **Visual Studio 2022**（勾选「使用 C++ 的桌面开发」及 **C++ ATL** 组件）
- WTL 10.0.10320、SQLiteCpp / SQLite3、LuaJIT 源码均已 vendor 在 `third_party\`，**无需 NuGet、无需联网**
- 无需 CMake / wxWidgets（与原版编译方式不同）

### 编译步骤

```bat
:: 方式一：已配置 VS2022 x64 环境的终端
msbuild ALMRun.sln /m /p:Configuration=Release /p:Platform=x64
```

也可直接双击 `ALMRun.sln`，选 `Release` + `x64` 生成。

- 工程：`ALMRun.sln`（宿主 + `gesture` / `cmdsample` 两个插件工程）
- C++17 / v143 工具集 / 静态 CRT（`/MT`），无第三方 DLL 依赖


下载
=======================================

- 原版（wxWidgets 版）Release：[github.com/chenall/ALMRun/releases](https://github.com/chenall/ALMRun/releases)
- 本重构版（V2）：源码在仓库 `master` 分支，按上文「编译」自行构建；如已上传 GitHub，则以项目 Releases 页为准。

相关资源
======================================

* 旧版主页：<http://almrun.chenall.net>
* 源码：<https://github.com/chenall/ALMRun>
* 本版 Lua API 参考：[`doc/lua_api.txt`](doc/lua_api.txt)
* 原版 API 文档：[config_api.md](https://github.com/chenall/ALMRun/blob/master/doc/config_api.md)
* Merry：<https://github.com/name5566/merry>
* ALTRun 介绍：<http://xbeta.info/altrun.htm>
* Executor（ALMRun 使用其皮肤格式）：<http://executor.dk/>
* LuaJIT：<http://luajit.org/>

[Merry]: https://github.com/name5566/merry/
[ALTRUN]: https://github.com/etworker/ALTRun
[LuaJIT]: http://luajit.org/
[Everything]: https://www.voidtools.com/

许可与致谢
======================================

第三方组件按其各自许可分发：WTL（MIT / CPL）、SQLiteCpp（MIT）、SQLite3（Public Domain）、LuaJIT（MIT），许可文本随 `third_party\` 一同分发。感谢 Merry / ALTRun / Executor 社区。
