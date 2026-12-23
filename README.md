# YIM — Windows 中文拼音输入法（MVP）

YIM 是一个从零开发的 Windows x64 TSF（Text Services Framework）中文拼音输入法 MVP。当前版本已经打通了「构建 → 注册 → 在记事本里用拼音打字并上屏中文」的最小闭环，并实现了本地词库层（基础词库 + 热词增量词库 + 个人词频词库）以及独立的后台热词更新服务（通过命名管道 IPC 与 TIP 解耦，TSF DLL 内不含任何联网代码）。

![YIM 内联拼音 + 横向分页候选栏](docs/images/candidate-bar.png)

> 上图：拼音 `nihao` 内联显示在光标处，下方是横向候选栏（每页 **8 个**候选，右侧 `‹ 1/5 ›` 翻页指示）。

---

## 1. 当前功能

- **最小 TSF TIP（x64 DLL）**：COM 类注册（CLSID + `InprocServer32`，Apartment）、TSF 分类注册、zh-CN 语言配置（Profile）注册；实现 `ITfTextInputProcessor` / `ITfTextInputProcessorEx`、`ITfKeyEventSink`、`ITfThreadMgrEventSink`、`ITfCompositionSink`、`ITfComposition` + `ITfEditSession`。
- **内联组合（Inline Composition）**：输入的拼音字母通过 TSF composition 直接显示在宿主应用光标处（见上图 `ni`），而不是只显示在候选窗里；组合期间**文档光标始终停留在拼音末尾**（修复了光标停在组合开头的问题）。
- **横向候选栏**：无焦点弹出窗（`WS_EX_NOACTIVATE`），紧凑尺寸（18px 字、38px 高、更小内边距），每页 **8 个**候选，选中项高亮，多页时右侧显示 `‹ 页码/总页数 ›`；数字键 `1`–`8` 选当前页，不会抢走宿主窗口焦点。
- **输入容错（误打）**：对单字/词/整句支持**单次编辑错误**容忍（漏字、多字、相邻字母颠倒、错一个字母），覆盖高频词（有效权重 ≥ 700，约几千个）。实测：`kandso` → 看到（a 误打成 s）、`nihaoo` → 你好（多一个 o）、`zhognguo` → 中国（ng 顺序颠倒）、`shjie` → 世界（漏 i）、`beijign` → 北京（末尾颠倒）；整句同样生效：`woxiangqubeijin`（漏 g）→ 我想去北京、`jintiantianqizhenha`（漏 o）→ 今天天气真好。容错候选按分数参与排序，不会压过合法全拼前缀/缩写（如 `zhongg` 仍优先 中国、`nhao` 仍优先 你好）。
- **整句 / 长短语转换（全拼 + 缩写混合）**：连续输入整句拼音时自动分词并生成整句候选，支持全拼、句内缩写与混合输入：`woxiangqubeijing` → `我想去北京`、`jintiantianqizhenhao` → `今天天气真好`、`nishuoshishm` → `你说是什么`（`shm` = `sh`+`m` ≈ 什么 `shenme`）、`nishshei` → `你是谁`（`sh` 是「是 shi」的省略前缀，`shei` 是「谁」的口语读音）、`nihaoshijie` → `你好世界`、`wobuzhidao` → `我不知道`、`womenyiqiqu` → `我们一起去`（最多 3 个不同分词候选，空格上屏；整句上屏不写入个人词频）。
- **微软拼音风格的操作**：空格/数字选词、上下键移动高亮、PageUp/PageDown（以及 `-`/`=`）翻页、回车上屏原始字母、退格编辑、Esc 取消、轻按 Shift 切换中英文、Ctrl+Space 切换中英文、Ctrl+. 切换中英文标点、中文全角标点（含成对引号开合）。
- **全拼、缩写、混合输入统一支持**：同一个候选引擎同时支持全拼（`weishenme` / `nihao` / `zhongguo`）、纯首字母缩写（`wsm` / `nh` / `zhg` / `zg` / `bzd` / `zdjd`）以及两者混合（`nhao`、`weism`、`zhguo`、`nhma`、`zhongg`）；按音节前缀做动态规划匹配，能自动处理多音节切分歧义（如 `xian` = `xian` 或 `xi+an`、`fangan` = `fan+gan` 或 `fang+an`）；对长度 ≤2 的输入段支持近似容错（如 `juru` 首选全拼精确词「沮洳」，并给出 进入/加入/假如/卷入/介入/近日… 等多候选）。
- **本地词库层 + 候选排序**：基础词典**共 347,183 条** = `base_dict.json` 481 条人工整理核心词 + `base_dict.tsv` 346,706 条由 **jieba 全量中文词表**（1–6 字，按词频权重；不再只截取前 1.8 万）与 pypinyin/pinyin-pro 读音数据生成（来源与许可证见 `data/THIRD_PARTY_NOTICES.md`）；热词增量快照（`hotwords.json`，由后台服务原子替换）；个人词频（`personal.json`，记录上屏词及次数）。全拼精确匹配优先；其余普通前缀匹配与缩写/混合匹配按分数统一排序（严格缩写比同权重前缀低 40 分，近似缩写每个模糊段再低 150 分），热度与基础权重取 `max` 而不叠加；个人词频会实时提升候选排序（近似匹配不加成），跨进程重启后仍然生效。
- **未知输入始终有候选栏**：没有任何词典/缩写命中时，候选栏显示原始字母作为唯一候选（如 `vvvvv` → `1 vvvvv`），空格/回车直接上屏字母且不写入个人词库。
- **独立后台服务 `yim_service.exe`**：轮询本地文件或 HTTP(S) 热词源，校验后原子写入 `hotwords.json`；通过命名管道 `\\.\pipe\yim_service_v1` 提供 `ping/status/refresh/shutdown` IPC。**WinHTTP 联网只存在于这个 exe 中**。
- **PrtSc 截图保护**：不再拦截 PrtSc，按键原样交给 Windows / 第三方截图工具，因此候选框能被正常截入（实测 Windows 11 PrtSc 截图结果为内联 `kandao` + 8 候选的候选栏）。若截图工具/浮层抢焦点（`OnSetFocus(FALSE)` / `OnCompositionTerminated`），TIP 不会立即隐藏候选栏，而是把候选栏画面**冻结保留 2 秒**（`FreezeForCapture(2000)`，之后自动隐藏，下一次输入立即替换），并用 TSF 给的编辑 cookie 把当前高亮候选提交进文档（如 `kandao` → 看到）避免残留原始拼音。
- **脚本与测试**：`scripts/build.ps1`、`register.ps1`、`unregister.ps1`、`verify.ps1`；核心单测 `tests/core_tests.cpp`；记事本端到端冒烟测试 `tests/gui_smoke.ps1`（会抢占前台键鼠/启动记事本/触发 PrtSc，默认禁用，必须显式加 `-AllowDesktopControl` 才会运行；请不要在有人工作的桌面上执行）。

---

## 2. 架构与边界

```
┌──────────────────────────────────────────────┐
│ 宿主应用进程（记事本、浏览器、Office、IM…）     │
│  ┌────────────────────────────────────────┐  │
│  │ YimIme.dll（x64 TSF TIP，进程内加载）    │  │
│  │  - ITfKeyEventSink / Composition / Edit │  │
│  │  - 横向候选窗（GDI）                     │  │
│  │  - LexiconStore：本地 JSON 读写 + 排序   │  │
│  │  - 仅导入 ole32/user32/gdi32/advapi32/  │  │
│  │    kernel32（不含 winhttp/ws2_32）       │  │
│  └───────┬───────────────────────┬─────────┘  │
└──────────┼───────────────────────┼────────────┘
           │ 读/写本地 JSON 文件     │ 命名管道（fire-and-forget refresh）
           ▼                       ▼
 %LOCALAPPDATA%\YIM\data     \\.\pipe\yim_service_v1
  ├─ base_dict.json           ┌──────────────────────────────────────────┐
  ├─ hotwords.json  ◀──原子───│ yim_service.exe（独立后台进程，按用户运行）  │
  ├─ personal.json            │  - 热词源：本地 seed / 本地文件 / HTTP(S)   │
  └─ service.state.json       │  - 校验 → 版本比较 → 原子替换 hotwords.json │
                              │  - WinHTTP 联网仅在此处                     │
                              └──────────────────────────────────────────┘
```

设计约束与落实方式：

1. **TSF DLL 不联网**：联网（WinHTTP）只在 `src/service/`；`scripts/verify.ps1` 会检查 `YimIme.dll` 不包含 `winhttp.dll` / `ws2_32.dll` / `wininet.dll` 导入。
2. **服务是可选增强**：不启动 `yim_service.exe` 时，输入法仍可用基础/热词/个人词库正常打字；服务只负责更新热词文件。TIP 激活时会通过 IPC 异步（独立线程、300 ms 超时、15 秒节流）请求一次 `refresh`，不阻塞 UI，也不持有 `TextService` 指针（`DllCanUnloadNow` 会等工作线程退出）。
3. **热词发布原子化**：服务先校验 JSON，再写同目录临时文件并 `FlushFileBuffers`，最后 `MoveFileEx(..., MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)` 替换；TIP 每次查询前用文件时间戳/大小检测变化并懒加载，损坏文件不会覆盖上一份可用快照。
4. **自包含构建**：全部二进制使用静态 CRT（`/MT`），`YimIme.dll` 不依赖 VC++ Redistributable，适合被加载进任意宿主进程。

---

## 3. 目录结构

```
yim/
├─ CMakeLists.txt
├─ README.md
├─ LICENSE                         # MIT 许可证
├─ .gitignore                      # 排除 build/、out/、local/、*.user、personal.json 等
├─ data/
│  ├─ base_dict.json               # 人工整理核心词（481 条，UTF-8 JSON，可读可维护）
│  ├─ base_dict.tsv                # jieba 全量中文词表生成的扩展词典（346,706 条，TSV，~8 MB）
│  ├─ THIRD_PARTY_NOTICES.md       # 生成词库所用词频/拼音数据的 MIT 许可声明
│  ├─ hotwords.seed.json           # 热词种子快照（version 1，16 条）
│  └─ hotwords.v2.sample.json      # 增量更新演示源（version 2，21 条）
├─ docs/
│  └─ images/candidate-bar.png
├─ scripts/
│  ├─ build.ps1                    # 定位 VS 自带 CMake → 配置/构建/ctest
│  ├─ register.ps1                 # 安装到 %LOCALAPPDATA%\YIM + regsvr32 + 启动服务
│  ├─ unregister.ps1               # 停服务 + 注销 TIP + 清理注册表（可选删文件/数据）
│  └─ verify.ps1                   # 非 GUI 验证：单测 + 热词更新 + IPC + DLL 边界
├─ src/
│  ├─ common/                      # 无外部依赖的公共库
│  │  ├─ json.{h,cpp}              # 迷你 JSON DOM / 解析 / 序列化（UTF-8）
│  │  ├─ utf.{h,cpp}               # UTF-8 ↔ UTF-16
│  │  ├─ paths.{h,cpp}             # 路径解析、原子写文件、时间、日志
│  │  └─ ipc.{h,cpp}               # 命名管道 JSON 行协议（客户端 + 服务端）
│  ├─ core/
│  │  ├─ lexicon.{h,cpp}           # 三类词库加载/校验/合并/排序/个人词频持久化
│  │  ├─ pinyin.{h,cpp}            # 音节表（411 个）、全拼切分、缩写/混合 DP 匹配
│  │  └─ pinyin_syllables.inc      # 无调拼音音节表（有序，二分查找）
│  ├─ tsf/                         # YimIme.dll
│  │  ├─ guids.h                   # CLSID / Profile GUID / 描述
│  │  ├─ dllmain.cpp, YimIme.def   # COM 导出：DllGetClassObject 等
│  │  ├─ classfactory.{h,cpp}
│  │  ├─ register.{h,cpp}          # COM + 分类 + Profile 注册/注销
│  │  ├─ text_service.{h,cpp}      # TIP 主体：按键、编辑会话、组合、标点、翻页
│  │  ├─ edit_session.{h,cpp}      # ITfEditSession 适配器
│  │  ├─ candidate_window.{h,cpp}  # 横向候选栏 GDI 窗口 + 翻页指示 + 中英 Toast
│  │  └─ module_state.{h,cpp}      # 卸载计数、异步 refresh、调试开关
│  ├─ service/                     # yim_service.exe
│  │  ├─ main.cpp                  # CLI：run/once/status/ping/refresh/shutdown/autostart
│  │  ├─ hotword_source.{h,cpp}    # IHotwordSource：本地文件 / WinHTTP
│  │  └─ hotword_service.{h,cpp}   # 更新流程、状态、IPC 分发
│  └─ tools/
│     └─ yim_tipctl.cpp            # list/info/activate/deactivate/enable/disable Profile 工具
└─ tests/
   ├─ core_tests.cpp               # 268 项断言：JSON、校验、排序、缩写/混合/近似容错、全量词库覆盖、个人词库、热词热加载
   ├─ lexquery.cpp                 # 开发诊断：按 TIP 相同逻辑查询词库并打印分数/匹配类型
   └─ gui_smoke.ps1                # 记事本端到端冒烟（SendInput + UIAutomation）
```

---

## 4. 本机工具链情况

任务开始时本机**没有**：Visual Studio / MSVC、Windows SDK、CMake、Rust（`cl`、`cmake`、`rustc`、`cargo` 均不在 PATH，`Program Files` 下也没有 VS/Windows Kits）。

处理方式：

- 通过 `winget` 下载官方 VS 2022 Build Tools 引导程序，安装以下组件（管理员权限，约数分钟）：
  - `Microsoft.VisualStudio.Component.VC.Tools.x86.x64`（MSVC 14.44.35207，cl 19.44.35230）
  - `Microsoft.VisualStudio.Component.Windows11SDK.26100`（Windows SDK 10.0.26100.0）
  - `Microsoft.VisualStudio.Component.VC.CMake.Project`（随 VS 提供的 CMake，位于 `Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe`）
  - `Microsoft.Component.MSBuild`、`Microsoft.VisualStudio.Component.VC.CoreIde`
- 工具链安装包/日志留在 `C:\ProgramData\yim-tools\`（不在仓库内，未删除）。
- **没有安装 Rust**：TSF TIP 需要直接实现 COM/Win32 接口，C++/Win32 依赖最少、调试最直接，因此选择 C++17 + CMake + MSVC；Rust 不是构建 YIM 的必需项。
- 本机已有 Git、Node.js、PowerShell 5.1；Node.js 仅用于临时起本地 HTTP 服务验证热词拉取，不参与构建。
- 已验证环境：Windows 11（10.0.26300），PowerShell 5.1。`scripts/*.ps1` 使用 UTF-8（部分带 BOM 以兼容 PowerShell 5.1 的中文字面量）。

复现安装 Build Tools 的核心命令（可选）：

```bat
vs_BuildTools.exe --quiet --wait --norestart --nocache ^
  --add Microsoft.VisualStudio.Component.VC.Tools.x86.x64 ^
  --add Microsoft.VisualStudio.Component.Windows11SDK.26100 ^
  --add Microsoft.VisualStudio.Component.VC.CMake.Project ^
  --add Microsoft.Component.MSBuild ^
  --add Microsoft.VisualStudio.Component.VC.CoreIde
```

---

## 5. 构建

```powershell
# 默认 Release + x64，构建后自动运行 ctest（核心单测）
powershell -ExecutionPolicy Bypass -File scripts\build.ps1

# 指定配置 / 清理重配 / 跳过测试
powershell -ExecutionPolicy Bypass -File scripts\build.ps1 -Config Debug
powershell -ExecutionPolicy Bypass -File scripts\build.ps1 -Clean
powershell -ExecutionPolicy Bypass -File scripts\build.ps1 -SkipTests
```

`build.ps1` 会自动按以下顺序查找 CMake：`$env:YIM_CMAKE` → PATH → `vswhere` 定位 VS 安装目录中的自带 CMake。

产物（`build\Release\`）：

| 文件 | 说明 |
|---|---|
| `YimIme.dll` | x64 TSF TIP（无网络导入，静态 CRT） |
| `yim_service.exe` | 后台热词更新 + IPC 服务 |
| `yim_tipctl.exe` | Profile 枚举/激活/诊断工具 |
| `yim_core_tests.exe` | 核心单测 |

也可以直接用 CMake：

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

> x64 优先；当前未构建 Win32（32 位宿主应用不会加载此 TIP）和 ARM64。

---

## 6. 安装、激活与注销

### 6.1 注册（需要管理员权限）

`register.ps1` 会写入 `HKLM/HKCR`（COM CLSID、TSF 分类、语言配置），因此需要**以管理员身份运行 PowerShell**：

```powershell
powershell -ExecutionPolicy Bypass -File scripts\register.ps1
```

脚本做的事：

1. 停掉正在运行的旧 `yim_service.exe`（通过 IPC `shutdown`，必要时按安装路径结束进程）。
2. 计算 `YimIme.dll` 的 SHA-256 前 8 位，安装为 `%LOCALAPPDATA%\YIM\bin\YimIme_<hash>.dll`，并对其调用 `regsvr32 /s`；随后校验 `HKCR\CLSID\{00902698-F97E-4ED9-9BD3-55CCB3CCDAD8}\InprocServer32` 指向该文件（带短暂轮询重试）。
   - **为什么用哈希文件名**：TSF DLL 会被加载进所有有输入焦点的进程（资源管理器、浏览器、终端、IM 等），文件会被锁住。内容哈希命名让新进程立即用上新版本，已运行进程继续用旧 DLL，不必先杀进程；下次注册时会尽力清理未占用的旧哈希文件。
   - 同时会尽力复制一份到 `bin\YimIme.dll` 便于查找；若被占用会跳过（注册表始终指向哈希文件）。
3. 复制 `yim_service.exe`、`yim_tipctl.exe` 到 `%LOCALAPPDATA%\YIM\bin\`。
4. 复制/更新 `data\base_dict.json`、`data\base_dict.tsv`（全量扩展词典）、`hotwords.seed.json`、`hotwords.v2.sample.json`；**不覆盖**已有的 `hotwords.json` 和 `personal.json`。
5. 可选 `-NoStartService` 不启动服务；`-Autostart` 写入 `HKCU\...\Run\YIMService` 实现登录自启。
6. 默认启动后台服务并等待 `ping` 成功。

注册内容：

- CLSID：`{00902698-F97E-4ED9-9BD3-55CCB3CCDAD8}`，`InprocServer32` = `...\YimIme_<hash>.dll`，`ThreadingModel` = `Apartment`
- TSF 分类：`GUID_TFCAT_TIP_KEYBOARD`、`GUID_TFCAT_TIPCAP_UIELEMENTENABLED`、`GUID_TFCAT_TIPCAP_IMMERSIVESUPPORT`
- zh-CN 语言配置：Profile GUID `{DCE18A93-AC73-40DE-A7F5-B3FFAB174CE8}`，描述 `YIM 中文输入法`，默认启用

### 6.2 激活 YIM

- 在任意应用里按 `Win+Space`，选择 **YIM 中文输入法**（或任务栏输入指示器里选择）；或者：
- 命令行激活当前会话 Profile：

```powershell
& "$env:LOCALAPPDATA\YIM\bin\yim_tipctl.exe" activate
& "$env:LOCALAPPDATA\YIM\bin\yim_tipctl.exe" info     # 查看 profile 是否 enabled / active
& "$env:LOCALAPPDATA\YIM\bin\yim_tipctl.exe" list     # 枚举 zh-CN 的所有 TSF 语言配置
```

> 说明：profile 变更后，**已经运行的宿主进程**（例如一直开着的浏览器/聊天软件）可能仍加载着旧 DLL 或旧 Profile 状态，重启这些应用即可（无需重启系统）。本次验证时新启动的记事本进程正常加载了最新注册的 DLL。

### 6.3 注销

```powershell
powershell -ExecutionPolicy Bypass -File scripts\unregister.ps1
powershell -ExecutionPolicy Bypass -File scripts\unregister.ps1 -PurgeData     # 另删个人词库、热词快照、状态、日志
powershell -ExecutionPolicy Bypass -File scripts\unregister.ps1 -RemoveFiles   # 另删安装目录（被占用的旧 DLL 会提示重启后删）
```

注销会停止服务、移除自启动项、调用已注册 DLL 的 `DllUnregisterServer`（通常被已加载的 DLL 锁住而无法删除文件，所以注册表清理会作为幂等兜底直接执行），并删除 `HKCR\CLSID\...`、`HKLM/HKCU\SOFTWARE\Microsoft\CTF\TIP\{CLSID}`。

---

## 7. 在记事本里测试

1. 管理员 PowerShell 运行 `scripts\build.ps1`，再运行 `scripts\register.ps1`。
2. 打开（或新开）记事本，激活 YIM：`Win+Space` 选 YIM，或运行 `yim_tipctl.exe activate`。
3. 输入 `nihao`：光标处直接显示内联 `nihao`，下方出现横向候选栏：

   ```
   1 你好   2 拟好   3 泥号   4 你好吗
   ```

4. 按 `Space` 上屏「你好」。
5. 输入 `pinyin`，按 `2` 选择「品饮」；再输入一次 `pinyin`，由于个人词频 +1000，「品饮」会排到「拼音」前面，按空格上屏「品饮」。
6. 输入 `ni`：候选栏每页 8 个，第 1 页 `1 你 2 尼 3 呢 4 暱 5 腻 6 孴 7 霓 8 倪 ‹ 1/10 ›`；按 `PageDown` 翻到第 2 页，按 `8` 上屏该页第 8 个候选，按 `PageUp` 可翻回；`↑/↓` 在当前全部候选中连续移动并自动跨页。
7. 输入 `shi`，按 `PageDown` 再按 `Down`，高亮从「使」移动到「世」，按空格上屏「世」。
8. 输入 `zhongguo`，按 `Enter`：上屏原始字母 `zhongguo`（微软拼音行为）；按空格则上屏「中国」。
9. 轻按一下 `Shift`：右上角弹出「英」提示，之后 `abc` 直接输入字母；再轻按 `Shift` 切回中文。
10. 输入 `nihao` 后直接按 `,`：先上屏「你好」，再输出全角「，」。直接按 `.` `;` `Shift+;` `Shift+1` `Shift+9/0` `Shift+,` `Shift+.` `Shift+/` 会输出 `。；：！（）《》？`；`[ ] \ ' "` 输出 `【】、‘’“”`（引号自动开合）。按 `Ctrl+.` 切换英文标点后再按 `,` 输出半角 `,`。
11. 缩写与混合输入（上屏后重新打开任意新进程；旧进程可能需要重启）：
    - 纯缩写：`wsm` → 为什么，`nh` → 你好，`zhg` / `zg` → 中国，`bzd` → 不知道，`nhm` → 你好吗，`zd` → 知道，`zdjd` → 尊嘟假嘟，`bbql` → 芭比Q了。
    - 混合：`nhao` → 你好（首字母 + 全拼），`weism` → 为什么（全拼 + 首字母 + 首字母），`zhguo` → 中国，`zhongg` → 中国（全拼前缀，微软式渐进输入）。
    - 输入 `vvvvv` 等无匹配内容时，候选栏仍会弹出 `1 vvvvv`，空格/回车按原始字母上屏（`zzzzz` 会近似命中「自治州」）。
    - 缩写/混合与全拼共用候选排序：如 `sh` 同时有全拼前缀（是/时/…）和缩写（上海 shanghai、时候 shihou），按权重统一排序；`nh` 下「你好」排第一，后面还有南海、南湖、女孩等。
    - 全拼精确 + 近似容错：`juru` 的精确词是 `沮洳`（ju+ru），排第 1；随后是 `卷入`（严格 juan+ru）以及容错给出的 `进入`、`加入`、`居然`、`军人`、`假如`、`尖锐`、`介入`… 等多页候选（`ju` 作为 2 字母短段还容错匹配 `jia`/`jin`/`jie` 等，`ru` 匹配 `ru`/`ran`/`ren` 等）。
12. 全量词库效果：输入 `kandao` → `看到`（后面还有砍刀、砍倒、砍到等）；输入 `sm` → 第 1 页 `1 什么 2 甚么 3 说明 4 生命 5 上面`，右侧显示 `‹ 1/10 ›`，翻页可见 `市民、声明、沙漠、神秘、睡眠、数码、扫描` 等；输入 `yh`/`yy` 可看到 `银行`/`音乐`。
13. PrtSc 截图与焦点丢失：组合 `kandao` 时直接按 `PrtSc`，按键不再被 YIM 拦截，Windows 11 截图工具能正常截到候选栏（实测截图内容为内联 `kandao` + 8 个候选的横向候选栏）。截图浮层抢走焦点（`OnSetFocus(FALSE)`）或组合被外部终止时，YIM 不会立即隐藏候选栏，而是把候选栏画面冻结保留 2 秒后自动隐藏，方便先抢焦点再截屏的第三方工具；同时把当前高亮候选「看到」提交进文档（不残留原始拼音）。关闭浮层/完成截图后即可继续输入；组合中切换窗口或点击别处也按同样方式处理。
14. 整句 / 长短语：在记事本中连续输入 `woxiangqubeijing` → 候选栏出现整句候选 `我想去北京`（以及 `我想区北京`、`我想去背景` 等备选），空格上屏整句；`jintiantianqizhenhao` → `今天天气真好`；`nishuoshishm` → `你说是什么`（句内缩写 `shm` → 什么）；`nishshei` → `你是谁`（`sh` → 是，`shei` → 谁）；`nihaoshijie` → `你好世界`；`wobuzhidao` → `我不知道`；`womenyiqiqu` → `我们一起去`。输入过程中未打完时仍显示字母，打完最后一个字母后出现整句候选（句内缩写要求该词是高频词且整句至少有两个完整全拼词）。
15. 误打容错：`kandso` → 看到、`nihaoo` → 你好、`zhognguo` → 中国、`shjie` → 世界、`beijign` → 北京；整句 `woxiangqubeijin`（漏 g）→ 我想去北京、`woxiangqubeijign`（g/n 颠倒）→ 我想去北京、`jintiantianqizhenha`（漏 o）→ 今天天气真好。合法的全拼/缩写仍然优先：`zhongg` → 中国、`nhao` → 你好、`zhguo` → 中国。

### 按键与行为（对齐 Microsoft 拼音的常用操作）

| 按键 | 行为 |
|---|---|
| `a`–`z` | 追加拼音；内联组合显示在光标处；最多 64 个字母。支持全拼、首字母缩写、全拼+缩写混合 |
| `Space` | 上屏当前高亮候选；无匹配候选时上屏原始字母 |
| `1`–`8` | 上屏当前页第 1–8 个候选（小键盘 1–8 同样支持） |
| `↑` / `↓` | 在当前全部候选中移动高亮，跨页时自动切页 |
| `PageUp` / `PageDown` | 上/下翻页；`-` / `=` 也可翻页（仅组合中生效） |
| `Enter` | 上屏原始字母（即使有候选），不记入个人词库 |
| `Backspace` | 删除最后一个拼音字母；删空即取消组合 |
| `Esc` | 取消组合，不修改文档 |
| `PrtSc` | 不被 YIM 拦截，交给系统/截图工具；候选栏可被截入。若浮层抢焦点，候选栏画面冻结保留 2 秒并提交当前高亮候选 |
| 轻按 `Shift` | 中/英文切换（Toast 显示「中」/「英」）；`Ctrl+Space` 同样切换 |
| `Ctrl+.` | 切换中文标点 / 英文标点（Toast 显示「中文标点」/「英文标点」） |
| `, . ; : ! ? ( ) [ ] < > \ ' "` | 中文标点模式下输出全角标点；组合中按标点会先上屏当前候选再插入标点 |
| 其他键（组合中） | 先上屏当前候选/原始字母，再把原按键交给宿主应用 |
| `Ctrl/Alt` + 其他键 | 不拦截（复制/粘贴/撤销等快捷键正常透传） |

> 候选栏当前仅支持键盘选择（不可鼠标点击）；引号配对状态为简单开合切换，鼠标移动光标后不会重新感知上下文。

---

## 8. 词库层设计（本地版）

### 8.1 数据文件与路径

默认目录 `%LOCALAPPDATA%\YIM\data`，可用环境变量覆盖：

| 变量 | 作用 |
|---|---|
| `YIM_HOME` | 覆盖根目录（默认 `%LOCALAPPDATA%\YIM`） |
| `YIM_DATA_DIR` | 覆盖数据目录（默认 `<root>\data`） |
| `YIM_LOG_DIR` | 覆盖日志目录（默认 `<root>\logs`） |

| 文件 | 写入方 | 说明 |
|---|---|---|
| `base_dict.json` | 安装包 | 人工整理的基础词：`entries[{pinyin, word, weight}]`（481 条，JSON） |
| `base_dict.tsv` | 安装包 | 全量扩展词典：每行 `pinyin<TAB>word<TAB>weight`，`#` 开头为注释；由 jieba 全量中文词表生成（346,706 条，可选；缺失时只用 JSON 核心词） |
| `hotwords.json` | **仅 `yim_service.exe`** | 热词快照：`{schema:1, version, updated_at, source, entries[{pinyin, word, weight, source}]}` |
| `personal.json` | TIP | 个人词频：`{schema:1, updated_at, entries[{pinyin, word, count, last_used}]}` |
| `service.state.json` | 服务 | 最近一次检查/更新结果快照，供诊断 |

`base_dict.json`、`base_dict.tsv` 与 `hotwords.json` 加载时去重同 `(pinyin, word)` 的条目（取较大 weight）；同一词同时有基础权重与热词权重时按 `max(baseWeight, hotWeight)` 计算，不重复叠加（避免长词热词双倍权重压过核心单字）。热词文件缺失是合法状态（只用基础词库）；热词文件损坏时保留上一份可用快照并在 `Stats().hotError` / 日志中报告。

### 8.2 查询与排序（全拼 / 缩写 / 混合）

- 输入标准化：仅保留小写 `a-z`。
- 词典的 `pinyin` 键不带音节分隔符（如 `zhongguo`、`weishenme`）；引擎用 411 个无调音节对键做**全部分割可能性**的动态规划匹配。
- 对每个词条键 `key`，按输入 `input` 分类：

| 类别 | 判定 | 例子 |
|---|---|---|
| 精确 `exact` | `key == input` | `nihao`→你好；`weishenme`→为什么；`zhongguo`→中国 |
| 普通前缀 `prefix` | `key` 以 `input` 开头（可能停在音节中间） | `n` / `ni` / `nih`→你好；`zhongg`→中国 |
| 缩写/混合 `abbreviation` | 存在一种音节分割，使 `input` 可拆成「每个音节一个非空前缀」；每个输入段可以是该音节的任意长度前缀（1 个字母即首字母，全部字母即全拼） | `nh`（n+h）、`nhao`（n+hao）、`weism`（wei+s+m）、`zhg`（zh+g）、`zg`（z+g）、`bzd`（b+z+d）、`zdjd`（z+d+j+d）、`bbql`（b+b+q+l） |
| 近似缩写（容错） | 在缩写/混合规则下，允许长度 ≤2 的输入段与音节**首字母相同但第二字母不同**（fuzzy part）；单音节词条不启用模糊；DP 取 fuzzy 段数最少的切分 | `juru` 的精确词是「沮洳」(ju+ru)；容错还给出 进入（`ju`≈jin + `ru`）、加入（`ju`≈jia + `ru`）、假如、介入、甚至 `ru`≈ren 的居然 等 |
| 不匹配 | 以上都不是 | `vvvvv`（没有音节以 v 开头；候选栏回退为原始字母候选） |

  - 若一个词条同时满足「普通前缀」和「缩写」（如 `sh` 之于 `shanghai` 上海、`shihou` 时候），取调整分更高的一种；`sh` 对上海/时候按缩写（-40）优于普通前缀（-12×6=-72）。
  - 非纯拼音的热词键（如 `yyds`、`shuanq`、`babiqle`、`citywalk`）整体无法按音节切分时，退化为逐字母音节，保证完整拼写仍可精确/前缀命中，`shuanq` 还能按 `shuan+q` 匹配 `sq`。
  - 同 `(pinyin, word)` 合并基础/热词/个人三类来源；基础权重与热词权重取 `max(baseWeight, hotWeight)`，不叠加。

- **排序规则**：全拼精确匹配（`exact`）整体排在所有非精确匹配之前；其余候选（普通前缀、严格缩写/混合、近似缩写）按分数统一降序，同分时普通前缀优先，其次严格匹配优先于近似匹配。近似匹配（`fuzzyParts > 0`）**不计个人词频加成**（避免宽松匹配压过精确缩写，如 `nhm` 仍优先「你好吗」而非模糊命中的「你好」）；每个模糊段罚 150 分，使精确前缀/严格缩写（如 `bbql` → 芭比Q了）保持领先，模糊候选只作补充：

```text
score = max(baseWeight, hotWeight)
      + (approximate ? 0 : 1000 * log2(1 + personalCount))
      + exact        ? +120
      : abbreviation ? -(40 + 150 * fuzzyParts)
      :                -12 * (len(canonicalPinyin) - len(input))
```

- 例（全新词库/无个人词频时）：
  - `nihao`：精确层 `你好(1120)`、`拟好(240)`、`泥号(200)`，之后是前缀 `你好吗`；上屏过「拟好」一次后它得到 +1000，下一轮精确层中超过「你好」。
  - `nh`：`你好(1000-40=960)`、`南海`、`南湖`、`女孩` 等 100+ 个 n+h 首字母词；`你好` 第一。
  - `wsm`：`为什么(1000-40=960)`；`weism`、`weishenme` 同样命中「为什么」。
  - `zg`：`中国(1100-40=1060)` 排在 `这个(1000-40=960)` 前面。
  - `sh`：`是(1000-12=988)`、`上海(1000-40=960，缩写)`… 统一排序（热词不叠加权重）。
  - `juru`：精确层 `沮洳(480+120=600)`（全拼 ju+ru，精确候选优先于缩写）；严格缩写 `卷入(656-40=616)`；近似容错 `进入(806-40-150=616，与卷入同分但严格优先)`、`加入(756-190=566)`、`居然(740-190=550)`、`军人(734-190=544)`、`假如(708-190=518)`、`尖锐(696-190=506)`、`介入(683-190=493)`… 无论全拼、缩写还是混合都能命中，不再只剩一个候选。
  - `sm`：`什么(1000-40=960)`、`甚么`、`说明`、`生命`、`上面`、`市民`、`声明`、`沙漠`、`神秘`…（TIP 每次最多取 80 个、每页 8 个，即 10 页）。
  - `n`：`你(1000-12=988)` 排第一；热词「内卷」权重不叠加（`max(480,820)-72=748`）。
- TIP 一次最多取 80 个候选（`kMaxQueryCandidates`），每页展示 8 个（`kPageSize`）；`LexiconStore::Query` 默认上限 9，便于单测。大词库通过首字母桶索引只扫描匹配首字母的词条，冷加载约 0.1 秒（每进程一次）。
- 测试覆盖：精确、前缀、缩写、混合、歧义切分（`xian`/`fangan`）、近似容错（`juru`/`nhm`）、整句/长短语分词（全拼 `woxiangqubeijing`/`jintiantianqizhenhao`/`nihaoshijie`/`wobuzhidao`/`womenyiqiqu`，混合 `nishuoshishm` → 你说是什么、`nishshei` → 你是谁）、误打容错（`kandso`/`nihaoo`/`zhognguo`/`shjie`/`beijign` 及整句 `woxiangqubeijin`/`jintiantianqizhenha`）、全量词库覆盖、热词非拼音键、缩写下的个人词频提升与近似匹配不享受个人加成、原始拼音噪音过滤。

### 8.2.2 误打容错（单次编辑距离）

- 索引：在 `EnsureSentenceAbbrevIndexLocked()` 中同时为高频词（有效权重 ≥ 700）建立**单字符删除索引**（`sentenceTypoIndex_`）：每个词条拼音键本身以及删除其中任意 1 个字符得到的串都指向该词。查询 `input` 时枚举 `input` 本身及删除 1 个字符的所有串去查索引，再用 Damerau-Levenshtein（允许相邻字符交换）距离**严格校验必须等于 1**，因此可覆盖：漏字（`beijin`→`beijing` 北京）、多字（`nihaoo`→`nihao` 你好）、错字（`kandso`→`kandao` 看到）、相邻颠倒（`zhognguo`→`zhongguo` 中国）。
- 单字/词查询：当没有精确全拼命中，且没有整句候选时，把容错候选按 `wordWeight - 330`（`kTypoPenalty`）加入结果并按统一排序比较。它不会强行置顶：`zhongg`（合法前缀 中国 1088）仍高于 typo 候选「中」(1000-330=670)，`nhao`（缩写 你好 960）仍高于 typo 候选「好」(670)，`zhguo`（缩写 中国 1060）高于 typo 候选「祖国」(413)；而 `kandso`、`nihaoo`、`zhognguo`、`shjie`、`beijign` 的正常匹配都很弱或为空，容错候选自然排第一。
- 整句分词：每个片段在精确词、缩写/前缀之外也查询同一容错索引（`kSentenceTypoPenalty = 330`，每个词仍扣 1080），例如 `beijin` 片段同时有弱精确词「被巾/被禁」(480) 与容错候选「北京」(1000-330=670)，后者胜出；`zhenha` 中 `ha` 有精确「哈」(731) 与单音节前缀「好」(1000-30=970)，后者胜出。为避免容错压倒正常全拼，单片段容错惩罚设为 330：`jintiantianqizhenhao` 不会被误纠成「很好」、`woxiangqubeijing` 不会被误纠成「我项目北京」，同时 `woxiangqubeijin` 仍能纠成「我想去北京」。
- 限制：只支持 **1 次**编辑错误；只索引高频词（≥700），生僻词不纠错；拼音过短（<4 个字母）不做独立纠错，避免大量误召回；同音/近音候选按词频排序，可能给出多个备选但不保证语义最优；英文/乱码（如 `citywalk`）不会被拼成中文句子。

### 8.2.1 整句 / 长短语转换

- 触发：输入长度 ≥ 5 时，在正常单词查询之外运行一次整句分词 DP；若覆盖整个输入的最优分词由 ≥2 个词组成，则把整句候选放到候选栏最前面（最多 3 个不同分词，如 `woxiangqubeijing` → `我想去北京`、`我想区北京`、`我想去背景`）。若存在单个词条精确覆盖整个输入（如 `nihao`→你好、`kandao`→看到），仍走正常精确匹配，不额外重复。
- 分词方式：设 `best[pos]` 为输入前 `pos` 个字符的最佳若干条路径；从 `pos` 枚举结束位置 `end`，对片段 `input[pos..end)`：
  1. 先按**完整全拼**在基础/热词词典里精确查词；
  2. 没有完整词条且片段长度 ≤ 8 时，按**首字母/混合缩写**查找：按音节首字母建立高频词索引（有效权重 ≥ 700 的词，约几千条；同一拼音键的所有可能音节切分都会生成签名，如 `xian` 同时有 `x`、`xa`），枚举片段的所有首字母子序列（如 `shm` → `sh`、`sm`、`shm`）取出候选，再用 `MatchPinyinAbbreviationFuzzy` 校验；缩写词扣 400 分、每个模糊段再扣 150 分（`shm` 严格匹配 `shen+me` → 什么；`shm` 模糊匹配 `shang+hai` → 上海 会低 150 分）。另外对**单音节词**支持省略末尾字母的前缀（`sh` → 是 `shi`，扣 100 分；单音节词按首字母单独索引），因此 `sh` 选择「是」而不是同样能缩写匹配的「上海/时候」。口语异读词通过人工别名进入词库（如 `shei` → 谁，与 `shui` → 谁并存）。
  3. 每个片段最多保留权重最高的 2 个词，路径得分：

  ```text
  wordScore  = fullPinyin ? wordWeight : wordWeight - 400 - 150 * fuzzyParts
  pathScore += wordScore - 1080   // kSentenceWordPenalty，每个词扣 1080
  ```

  每词固定扣 1080 使分词偏向**更少、更长的常见词**：`我想+去+北京` 优于拆成单字，也避免少见的双字词（如「相去」）压过「想+去」；句内缩写的 400 分额外惩罚让有完整全拼的路径优先（避免 `jintiantianqizhenhao` 被拆成「今天天气这+你好」）。每个位置保留得分最高的 3 条不同中文结果。
- 结果过滤：整句候选至少包含 **2 个完整全拼词**（避免 `citywalk` 这类英文/噪声被缩写链拼成中文）；`Candidate.sentence = true`，上屏后**不写入个人词频**（避免整句撑爆 `personal.json`）。
- 实测：`nishuoshishm` → `1 你说是什么`（备选 `你硕士什么`、`你说时什么`）；`nishshei` → `1 你是谁`（`2 你手谁`、`3 尼是谁`），`shei` 单独输入 → `谁`；`jintiantianqizhenhao` → `今天天气真好`；`woxiangqubeijing` → `我想去北京`；`nishishui` → `你是谁`；`womenzoule` → `我们走了`。
- 限制：句内缩写只对高频词（权重大于 700）生效，且整句必须至少有两个完整全拼词；最后一个词未打完时不触发（仍显示字母候选）；无上下文语言模型，同音字/同音词可能选错（如「想/向」「他/她」只能靠词频与人工权重），会列出多个整句备选供数字键选择；输入上限仍为 64 个字母（约 20–30 个汉字的一句话）。

### 8.3 个人词库

- 只有**真正选中词典候选**（空格/数字/方向键/标点触发上屏）才写入 `personal.json`；无候选时的原始拼音上屏（Space 无候选 / Enter）不写入，避免污染词频。
- 旧版本可能写入的 `pinyin == word` 原始拼音记录在加载时自动忽略。
- 每次上屏立刻原子写回 `personal.json`；`count` 上限 1,000,000。
- **并发限制（MVP）**：TSF TIP 在每个宿主进程中各有一份 `LexiconStore`，若多个应用同时上屏，可能互相覆盖 `personal.json`（last-writer-wins）。生产版建议把个人词库写入收口到 `yim_service.exe`（IPC + SQLite 单写者），见第 11 节。

### 8.4 热词增量更新

热词更新只发生在 `yim_service.exe`：

```powershell
$svc = "$env:LOCALAPPDATA\YIM\bin\yim_service.exe"
& $svc run                          # 默认命令：启动 IPC 服务 + 周期轮询
& $svc run --interval 60 --source-url "https://example.com/yim/hotwords.json"
& $svc run --source-file "D:\feeds\hotwords.json"
& $svc once --source-file "$env:LOCALAPPDATA\YIM\data\hotwords.v2.sample.json"
& $svc status | ping | refresh | shutdown
& $svc install-autostart | uninstall-autostart
```

- 源选择优先级：`--source-url` / `--source-file` → 环境变量 `YIM_HOTWORD_URL` / `YIM_HOTWORD_SOURCE` → 默认 `<data>\hotwords.seed.json`（本地种子，仅用于离线开发；**默认不会联网**）。
- 环境变量 `YIM_POLL_INTERVAL` 可设轮询秒数（默认 300s，`--interval` 可覆盖）。
- HTTP(S) 源：WinHTTP GET，`Accept: application/json`，连接/发送/接收超时各 5s，最大 4 MB；支持 `http`/`https`（系统证书校验）。
- 更新规则：取回 JSON 必须通过 `LexiconStore::ValidateHotwordsText`（`schema=1`、正整数 `version`、非空 `entries`、合法拼音 `[A-Za-z']+` 且含字母、非空 UTF-8 `word`、可选 `weight ∈ [0, 1e6]`、不合法 JSON 拒绝）。
  - 目标文件不存在/损坏，或新 `version` 更大 → 原子替换 `hotwords.json`；
  - 手动 `refresh` 且版本相同但 `updated_at` 不同 → 替换（修复/同日重新发布）；
  - 版本更旧或相同且 `updated_at` 相同 → 保持现状（不会降级）；
  - 拉取失败/校验失败 → 记录 `last_error`，**不修改**已有 `hotwords.json`。
- 更新完成后记录到 `service.state.json` 与 `logs\service.log`；TIP 在下一次按键查询时通过文件时间戳发现变化并懒加载，不需要重启应用。
- **本机演示**（把热词从 v1 更新到 v2 示例源）：

```powershell
& "$env:LOCALAPPDATA\YIM\bin\yim_service.exe" once --source-file "$env:LOCALAPPDATA\YIM\data\hotwords.v2.sample.json"
# 然后在记事本输入：citywalk -> 城市漫步；qingxu -> 情绪价值；chengshi -> 城市 / 城市漫步
```

> 注：示例源 v2 里的 `chengshi` 同时有「城市」(500) 与「城市漫步」(900)，两者都是精确匹配，所以「城市漫步」会排在「城市」前面；如果热词与基础词库同词，权重相加。

### 8.5 IPC 协议（DLL ↔ 服务）

- 管道：`\\.\pipe\yim_service_v1`，字节模式，单行 UTF-8 JSON（以 `\n` 分隔），单实例顺序处理；客户端带连接重试与超时（`PeekNamedPipe` 轮询），服务端未运行时快速失败。
- 请求/响应示例：

```json
{"cmd":"ping"}      -> {"ok":true,"service":"yim_service","service_version":"0.1.0","pid":1234}
{"cmd":"status"}    -> {"ok":true,"hotword_version":2,"last_result":"updated","source":"...","...":"..."}
{"cmd":"refresh"}   -> {"ok":true,"refresh_ok":true,"updated":false,"hotword_version":2,"message":"..."}
{"cmd":"shutdown"}  -> {"ok":true,"service":"yim_service","message":"shutting down"}
```

- TIP 侧只在激活时异步发一次 `refresh`（`FireHotwordRefreshAsync`，15s 节流、300ms 超时，独立线程不接触 `TextService` 实例）；其余时间只读本地文件，不依赖服务在线。

---

## 9. 验证结果（2026-12-23，开发机）

| 验证项 | 命令 | 结果 |
|---|---|---|
| 核心单测（JSON/UTF、热词校验、排序、个人词库、热词热加载、噪音过滤、音节切分、全拼/缩写/混合匹配、近似容错、整句分词/句内缩写、单音节前缀、误打容错、歧义切分、热词非拼音键、全量词库 `kandao`/`sm`/`juru` 覆盖） | `build\Release\yim_core_tests.exe` | **327 项检查，0 失败** |
| 非 GUI 集成验证（单测 + 服务 v1→v2、同版本 no-op、旧版本不降级、非法/缺失源回滚、IPC ping、DLL 无网络导入） | `powershell -File scripts\verify.ps1` | **19 项检查，0 失败** |
| 记事本端到端冒烟（内联拼音、光标后追加、空格/数字上屏、Shift 中英切换、Esc/退格、Enter 原始字母、个人词频提升、横向分页、PageUp/PageDown、上下键跨页、中文标点、Ctrl+. 切换、缩写/混合、未知输入原始候选栏、`sm` 多候选、`kandao` + PrtSc 提交当前候选） | `powershell -File tests\gui_smoke.ps1 -AllowDesktopControl`（默认禁用，会抢占前台键鼠/启动记事本/PrtSc，仅在无人使用的测试桌面运行） | 5 候选/页版本 **33 项检查，0 失败**；改为 8 候选/页后通过核心单测、词库查询、截图与 PrtSc 实拍验证（未在真实桌面重新整套运行） |
| PrtSc 候选框截图 | 记事本输入 `kandao` → `PrtSc` → 框选一线区域 → 读取剪贴板/截图文件 | 截图中包含内联 `kandao` 与 8 候选横向候选栏（`1 看到 … 8 看点 ‹ 1/3 ›`）；浮层抢焦点后文档提交「看到」，候选栏保留 2 秒 |
| Chromium/Electron 宿主抽查 | Edge app 模式打开本地 `contenteditable` 测试页，`SendInput` 输入 `nihao` → 空格上屏 → `ni` + PageDown + 数字 | 组合期间页面收到 `compositionupdate` / `insertCompositionText: nihao`，文本在光标处内联显示，空格上屏「你好」，横向候选栏定位正确 |
| HTTP 热词源 | 本地 Node HTTP 服务提供 `hotwords.v2.sample.json`，`yim_service.exe once --source-url http://127.0.0.1:18765/hotwords.json` | 成功拉取并更新 v1 → v2（21 条） |
| 注册与 Profile | `regsvr32 /s` + `yim_tipctl info` | `InprocServer32` 指向 `%LOCALAPPDATA%\YIM\bin\YimIme_<hash>.dll`；`YIM 中文输入法` profile `enabled=1`；激活后 `active=1`；服务 `ping/status/refresh/shutdown` 正常 |
| 构建 | `scripts\build.ps1`（VS 2022 Build Tools / MSVC 14.44 / SDK 10.0.26100 / CMake VS 生成器 x64） | 0 error / 0 warning（`/W4`） |

说明：

- GUI 冒烟脚本会用 `SendInput` 接管前台窗口/键盘约 20 秒并打开记事本；已在独立的临时 `YIM_DATA_DIR` 中运行，不会污染真实的 `personal.json`。运行前请勿在桌面上打字或切换焦点。
- **已在运行的宿主进程不会热更新 TSF DLL**：Windows 把 `YimIme_*.dll` 加载进每个应用进程后，旧进程会一直持有旧版本。安装新构建后，新开的进程（如新打开的记事本/记事本新窗口）立即使用最新 DLL；已在运行的浏览器、终端、聊天/办公应用需要重启（或注销/重新登录）才会加载新 DLL。`yim_tipctl info` / 任务管理器可确认当前进程加载的 DLL 路径。
- 安装/卸载脚本见第 3 节；本仓库不包含运行时生成的 `personal.json`、`hotwords.json`、`service.state.json` 和日志（已由 `.gitignore` 排除）。
- 注意：**任何已启动的宿主进程（浏览器、终端等）仍持有其启动时加载的旧版 DLL**，必须重启应用（或注销重新登录）才能加载最新构建；新启动的进程（例如新开的记事本）立即生效。

---

## 10. 日志

- `%LOCALAPPDATA%\YIM\logs\ime.log`：注册、激活/停用、组合/提交元数据（如 `commit ok: candidate canonicalLen=5 index=1 candidateCount=4`）、错误码、模式切换；**不记录上屏的中文词内容**；单文件超过 1 MiB 会自动截断。
- `%LOCALAPPDATA%\YIM\logs\service.log`：服务启停、热词源、刷新结果与错误。
- 调试按键细节：在启动宿主应用前设置环境变量 `YIM_VERBOSE_LOG=1`，会额外记录 `letter: inputLen=... candidates=...`。

---

## 11. 已知限制与后续工作

### 输入法能力

- **拼音引擎是词典级匹配**：现已支持全拼、首字母缩写、全拼+缩写混合、渐进前缀以及整句/混合句内缩写分词，词典约 **34.7 万条**（人工 481 + jieba 全量中文词表生成 346,706，覆盖 1–6 字词条），但没有语言模型/上下文消歧（如 `sm` 靠词频排序、整句同音字靠权重，长句可能出现同音错字）、没有声调、模糊音（z/zh、n/l 等）、ü/v 输入处理；词表之外的网络新词/专有名词仍会缺失，需要人工补录或扩充词源。
- **整句转换限制**：句内缩写只索引高频词（有效权重 ≥ 700），且整句要求至少 2 个完整全拼词（`woxiangqubj` 这类只有缩写/单全拼词的句子不转换）；末尾词未打完不会提前转换；无标点自动切分（标点需上屏后再按）；候选栏一次最多 80 候选、每页 8 个；整句候选数量 3 个。<br>
- **当前 UI/TSF 修复记录**：组合期间光标保持在拼音末尾；候选栏已缩小（18px 字、38px 高、更小边距）；PrtSc 不再被拦截，候选栏在失去焦点时冻结 2 秒以便截图。
- **缩写规则由音节表驱动**：按 411 个无调音节对词典 `pinyin` 键做分割匹配；非纯拼音热词键退化为逐字母匹配。未收录词的缩写不会命中；没有「首字母 + 部分全拼」之外的特殊简拼语法（如双拼、九宫格）。
- **近似容错范围有限**：仅当输入段长度 ≤2 且首字母相同、第二字母不同才作为 fuzzy part（`juru` → `ju`≈`jia`/`jin` 等），单音节词条不做模糊；这能召回 `juru` → 进入/加入/假如/卷入/介入 等多候选，但也可能带来少量拼写相近的噪音候选（例如 `zzzzz` 可近似命中「自治州」；无任何候选时仍回退原始字母，如 `vvvvv` → `vvvvv`）。近似候选不享受个人词频加成。
- **自动生成词库的拼音质量**：由 jieba 词频 + pypinyin/pinyin-pro 词组读音生成，常见多音字词组已用词组词典覆盖，但仍有少量多音字/异读词可能取错读音；正式发布前需要人工抽检与扩充专用词库。相关数据均为 MIT 许可，详见 `data/THIRD_PARTY_NOTICES.md`，仍建议法务确认分发合规。
- **PrtSc 的系统级限制**：PrtSc 不再被 YIM 吞掉，会正常触发系统/第三方截图工具；实测 Windows 11 PrtSc 截图包含内联拼音与 8 候选候选栏。Windows 截图浮层会抢走焦点并让 TSF 终止组合——YIM 在 `OnSetFocus(FALSE)` 和 `OnCompositionTerminated` 时都把候选栏画面冻结保留 2 秒（不再立即隐藏），并在外部终止时提交当前高亮候选（不残留原始拼音）；但无法让“仍可交互的拼音组合”跨截图浮层一直存活。鼠标点击/Alt+Tab 等外部焦点切换同样按“提交当前高亮候选 + 候选栏保留 2 秒”处理（若 TSF 编辑 cookie 不可用则保留原文并记录日志）。
- **候选栏不可鼠标点击**；不是 UIless TSF 候选（未注册 `GUID_TFCAT_TIPCAP_UIELEMENTENABLED` 之外的 UILess 模式，未处理 `TF_ES_*` 异步编辑冲突的复杂场景）。
- **未实现 TSF 组合下划线样式**（Display Attribute Provider）：内联拼音目前沿用宿主默认样式，未画微软拼音式下划线/点线。
- **中文标点按 US 键盘布局映射**，`-`/`=` 在组合中用于翻页，组合外的符号映射有限；没有全角字母/数字模式、符号大全、简繁切换、软键盘、颜文字。
- **无状态栏/语言栏按钮**，中英文切换 Toast 是简单的 800ms 小浮窗；`Ctrl+.` 标点模式与个人设置不持久化（每次激活重置）。
- 端到端验证以 **Windows 11 记事本** 为主，另外对 Chromium（Edge）`contenteditable` 做了内联组合与候选栏抽查；Office、终端（Windows Terminal 等）、UWP、密码框/安全模式等宿主尚未逐一验证。
- 只构建 **x64**；32 位宿主应用、ARM64 设备暂不支持。

### 词库与后台服务

- **个人词库多进程写冲突**：每个宿主进程各自持有 `LexiconStore`，并发上屏可能 last-writer-wins 覆盖 `personal.json`。建议下一阶段把上屏事件/个人词库写入收口到 `yim_service.exe`（IPC + SQLite 单写者，或服务内合并后原子落盘），TIP 通过 IPC 异步上报或在查询时按需读取。
- **个人排序只按词频**，没有上下文/二元语言模型、时间衰减、用户调序、置顶/删除、导入导出。
- **词库生成脚本未入库**：本次扩充用的 `build_full_tsv.js`、`build_lexicon.js` 与下载的原始数据放在工作区 `local/`（被 `.gitignore` 忽略），生成结果 `data/base_dict.tsv`（全量 34.6 万条）、`data/base_dict.json`（481 条人工核心词）与许可证说明已入库；如需长期维护词库，应把生成脚本与数据源版本化或建立自有词库维护流程。首次加载全量 TSV 约 0.1 秒、常驻内存增加（仅在实际输入中文的宿主进程中惰性加载），8 MB 数据文件随安装包分发。
- **热词源默认离线**：默认只读取本机 `hotwords.seed.json`；远程 URL、鉴权、签名校验、增量协议、灰度/回滚策略、合规审核均未实现；服务提供的是 HTTP(S) GET + 整包 JSON 替换。
- **服务不是 Windows SCM 服务**：是当前用户的普通后台进程（可用 `install-autostart` 写 HKCU Run 登录自启），没有崩溃守护/自动重启/单实例互斥（管道用单实例顺序服务；多开会启动失败并回退为无服务可用）。当前以管理员运行 `register.ps1` 启动时，服务进程会继承管理员令牌；正式分发时应改为非提权自启。
- **安装需要管理员权限**（HKLM/HKCR 注册）；是否能改为完全 per-user（HKCU）注册、免 UAC，需要验证与决策。

---

## 12. 需要决策的点

1. **拼音引擎路线**：继续自研（当前已有音节表 + 全拼/缩写/混合匹配；下一步是语言模型上下文消歧、模糊音、双拼、大词库）还是引入成熟开源拼音库/词库？涉及工期、效果上限与开源许可证合规。
2. **个人词库写入架构**：是否同意把个人词库写入收口到后台服务（SQLite/单写者 + IPC），解决多应用并发覆盖并支撑后续“同步/个人词库更新”？这会让个人词库变得依赖服务在线（或需要 TIP 侧本地队列 + 重试）。
3. **热词源契约与词库版权**：远程热词接口的 URL、更新频率、鉴权/签名方式、数据格式与审核流程；是否默认开启自动联网更新、是否可以静默更新程序自身；基础词库（含本次由 jieba/pypinyin/pinyin-pro 生成的部分）与热词内容的版权、署名、合规审核与长期维护流程。
4. **优先适配的宿主应用**：是否优先保证 Office、浏览器、聊天/办公类 Electron/Chromium 应用、终端、UWP 的兼容与候选框定位？是否需要 32 位 / ARM64 版本？
5. **分发与安装**：是否要做成 MSI/Exe 安装包（含卸载、登录自启、免管理员 per-user 注册）并补上应用图标/品牌名；是否保留当前 PowerShell 脚本方式作为开发/内部测试通道。
6. **与微软拼音对齐的范围**：除已实现的内联字母、横向 8 候选、上下翻页、数字/空格/回车、Shift/Ctrl+. 外，是否还需要：组合下划线样式、鼠标点选候选、全角/半角切换、简繁切换、符号大全、状态栏/语言栏按钮、设置界面（词库管理/个人词库导入导出/热词开关）。
7. **隐私与日志策略**：是否允许匿名遥测/崩溃上报；本地个人词库是否允许云同步及加密要求；日志保留周期。

---

## 13. 开发与提交说明

- 仓库已 `git init`（`main` 分支），`.gitignore` 排除 `build/`、`out/`、`local/`、`*.user`、`personal.json`、`hotwords` 运行时状态与日志等。
- 提交按阶段组织：核心/脚手架 → 后台服务 → TSF TIP/词库排序 → 脚本/测试/文档 → 全拼/缩写/混合匹配与原始候选回退。
- 提交前检查：`scripts\verify.ps1` 通过、`tests\gui_smoke.ps1` 通过。
- 重新构建后升级本机：运行 `scripts\build.ps1` 再运行（管理员）`scripts\register.ps1`；已运行的宿主应用（浏览器、终端等）必须重启后才会加载新 DLL，新启动的进程立即生效。

---

## 14. 许可证

- 本项目源代码与文档采用 **MIT License**，详见 [LICENSE](LICENSE)。
- `data/base_dict.tsv` 及生成词库所用的第三方词频/拼音数据遵循各自许可证，详见 `data/THIRD_PARTY_NOTICES.md`。
