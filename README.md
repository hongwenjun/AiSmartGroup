### [感谢您捐赠 蘭雅CorelVBA工具 蘭雅CPG插件 兰雅AIP插件 开源软件](https://github.com/hongwenjun/corelvba/blob/main/donate.md)

# 兰雅智能群组 · Illustrator 智能群组插件（AIP）

> 作者：**兰雅** · <https://lyvba.com>
> 版本：**1.2.0**（Illustrator 2023 / 27.x / 64 位）
> 新增：**群组面板**（AI 原生浮动面板，窗口菜单一键开关）
> 修复：面板里点按钮没反应（缺少应用上下文）；辅助线物件外框按路径几何精确计算
> 产物：`bin\Release\AiSmartGroup.aip`

一个 Adobe Illustrator 2023 (27.x, 64 位) 的 C++ AIP 插件：按**外框重叠关系**把散落的对象自动群组，
思路和 `boxAutoGroup.cpp`（CorelDRAW 版）一致，但把 O(n²) 的两两比较换成了扫描线剪枝。

```
选中一堆对象 → 每个对象取外框（剪切蒙板后的可见边界，辅助线计入）
            → 按容差外扩/内缩 → Union-Find 合并相交框 → 每组建一个群组
```

## 0. 两种用法，先看这里

| 方式 | 需要装什么 | 得到什么 | 适合 |
| --- | --- | --- | --- |
| **A. 插件版** | Illustrator SDK（本机 `D:\AI2023SDK`） | 常驻菜单的 `AiSmartGroup.aip`，**已经编好了** | 想固定在菜单里、给别人分发 |

算法核心在 `src/Algo.h`（纯 C++，不依赖 SDK，可以单独编译测试）；插件只是把选择和建组接到 Illustrator 上。

### A. 插件版：`bin\Release\AiSmartGroup.aip` 已经编好

只要两步：

1. 双击 `install_aip.bat`（会自己申请管理员权限），把 aip 复制进
   `C:\Program Files\Adobe\Adobe Illustrator 2023\Plug-ins\`；
2. 重启 Illustrator，菜单在 **窗口 → 实用程序 → 兰雅智能群组**，
   里面第一项是 **群组面板**（AI 原生浮动面板，可停靠），其余是对话框式命令。

要重新编译（改了代码之后）：

```bat
build_cl.bat "D:\AI2023SDK"
```

`build_cl.bat` 直接用 `cl.exe`，**不需要 Visual Studio**（用本机的 `C:\MSVC2022`）；
装了完整 VS2022 的话也可以用 `build_aip.bat` 走 MSBuild。

## 1. 功能

| 菜单项 | 说明 |
| --- | --- |
| **群组面板** | 打开 AI 原生浮动面板：容差、单位、四个选项、一键「智能群组」，结果直接显示在面板里 |
| 智能群组… | 弹参数对话框（容差、单位、选项），然后执行 |
| 按上次容差再群组 | 不弹框，直接用上次的参数，适合连续处理 |
| 关于 兰雅智能群组 | 版本信息 |

菜单位置：**窗口 → 实用程序 → 智能群组**（装不上时插件会自动退化为自建菜单组，见 §6）。

参数（会记在 `HKEY_CURRENT_USER\Software\AI Smart Group`）：

- **容差**：正数外扩、负数内缩、0 表示只按实际外框判断。单位可选 mm / pt。
  两个对象外框的间隙 < 2×容差 才会被并到一起。这是最需要调的参数：排版碎元素一般 0.5~2 mm 就够。
- **只在同一图层内群组**：AI 的群组不能跨图层，跨图层群组会把对象搬到第一个对象所在图层；
  勾上这个选项就只在各自图层内部分别成组。
- **辅助线计入外框**（v1.0.5 起默认勾选）：物件/群组里的辅助线——包括
  `视图 → 辅助线 → 建立辅助线`（Ctrl+5）把物件转成的辅助线——都算进外框，
  也就是"以辅助线大小当作物件边界"。取消勾选等于回到 v1.0.4 的老行为（只量看得见的图形）。
- **完成后选中结果** / **完成后显示统计信息**：统计里会给出对象数、组数、碰撞检测次数、耗时，
  以及外框是怎么算出来的（蒙板 / 辅助线生效情况）。

每个命令是一个撤销步（Illustrator 为每次插件调用自动开一个撤销事务）。

## 2. 目录结构

```
AiSmartGroup/
├── AiSmartGroup.sln / .vcxproj       VS2022 工程（x64，输出 .aip）
├── build_cl.bat                      ★ 一键编译（只用 cl.exe，不需要 VS）
├── build_aip.bat                     一键编译（走 MSBuild，需要 VS2022）
├── install_aip.bat                   ★ 装进 AI 的 Plug-ins（自动提权）
├── bin/Release/AiSmartGroup.aip       ★ 已编好的插件
├── src/
│   ├── Algo.h / Algo.cpp             ★ 核心算法，纯 C++，不依赖 SDK，可单独编译测试
│   ├── Plugin.h                      全局声明、选项结构、提示框
│   ├── Plugin.cpp                    PluginMain / 启动关闭 / 菜单安装 / 菜单分发 / DllMain
│   ├── Suites.h / Suites.cpp         AI 各 suite 指针的定义与 Acquire/Release
│   ├── SmartGroup.cpp                ★ 主命令：取选择、取外框、聚类、建组
│   ├── Panel.h / Panel.cpp           ★ AI 原生面板（AIPanelSuite）+ 面板上的动作
│   ├── PanelUI.h / PanelUI.cpp       面板内容区自绘（纯 Win32，不依赖 SDK，可离线截图）
│   ├── Commands.h                    命令声明
│   └── OptionsDialog.h / .cpp        参数对话框（Win32）+ 注册表读写
├── res/
│   ├── SmartGroup.rc                 对话框 + 版本信息
│   ├── resource.h                    控件 ID
│   └── PiPL.r                        PiPL 的 Rez 源（备用方案，默认不用）
├── build/PiPL.res                    ★ 已生成的 PiPL 资源，链接时并进 aip
├── tools/
│   ├── make_pipl.py                  生成 PiPL 资源（不依赖 SDK 的 Rez）
│   └── pe_pipl_dump.py               诊断工具：看任意 .aip 里有哪些资源
└── test/
    ├── algo_test.cpp                 算法自测（对照暴力实现 + 规模测试）
    ├── jsx_algo_test.js              JSX 版算法自测（node test/jsx_algo_test.js）
    ├── panel_preview.cpp             面板版式离线预览（渲染成 panel_*.bmp）
    └── sdkstub/IllustratorSDK.h      离线语法检查用的桩头文件（不是真 SDK）
```

## 3. 编译

### 3.0 准备

- **Illustrator 2023**（27.x，64 位）
- **Adobe Illustrator 2023 SDK**：本机放在 `D:\AI2023SDK`（这个 SDK 是 Build 695）
- 编译器：`cl.exe` 就行。本机用的是精简 MSVC `C:\MSVC2022`，所以 `build_cl.bat` 不需要 VS2022

### 3.1 SDK 目录布局（和网上很多老教程不一样）

这个 SDK 解压后是：

```
AI2023SDK\
├── illustratorapi\
│   ├── illustrator\       ← AI 各套件头文件（AIArt.h / AIMenu.h / ...）
│   ├── pica_sp\           ← SP 基础层（SPBasic.h / SPConfig.h / SPBlocks.h）
│   ├── ate\               ← 文本引擎头
│   └── illustrator\IAIUnicodeString.cpp   ← ai::UnicodeString 的实现（源码）
└── samplecode\common\includes\            ← IllustratorSDK.h 在这里
```

所以头文件目录是**四个**，不是老教程里的 `$(AISDK)\source`：

```xml
$(AISDK)\illustratorapi\illustrator
$(AISDK)\illustratorapi\pica_sp
$(AISDK)\illustratorapi\ate
$(AISDK)\samplecode\common\includes
```

这个 SDK **没有任何 .lib**，`AIPluginLib.lib` 不存在（AI 的 API 全部走 suite 指针）。
工程里已改成 `Exists()` 条件链接，没有这个库也能编。

### 3.2 PiPL 资源（关键一步，别跳过）

`.aip` 本质上就是个 DLL，但 Illustrator **只加载带 `PIPL` 资源的 DLL**；缺了它，插件会被静默忽略
（不报错、菜单里也没有）。本工程已经生成好 `build/PiPL.res`，并通过
"链接器 → 附加依赖项 = `$(ProjectDir)build\PiPL.res`" 并进 aip，开箱可用。

改插件名 / 入口函数名后需要重新生成：

```bat
python tools\make_pipl.py --name "AI Smart Group" --entry PluginMain --out build\PiPL.res
```

`make_pipl.py` 直接按 PiPL 的二进制格式写 `.res`，不依赖 SDK 的 Rez 工具。
格式已用本机 Illustrator 2023 自带的 3 个官方插件逐个字节比对确认，并用 MSVC link 做过
"生成 → 链接 → 回读 DLL 资源"的闭环验证（类型 `PIPL`、名称 `PLUGIN`、内容与预期完全一致）。

> 如果你更习惯官方流程：`res/PiPL.r` 是等价的 Rez 源，用 SDK 的 `Rez` 编译后替换
> `build/PiPL.res` 即可。

### 3.3 生成与安装

```bat
build_cl.bat "D:\AI2023SDK"
install_aip.bat
```

产物 `bin\Release\AiSmartGroup.aip`（98,304 字节，x64，导出 `PluginMain`），
`install_aip.bat` 会自己申请管理员权限复制到 Plug-ins 目录。重启 Illustrator 即可。

卸载：`install_aip.bat /u`。

调试：把 `bin\Release\AiSmartGroup.aip` 配成调试目标，命令填 `Illustrator.exe` 的完整路径，
即可附加调试（Debug 配置要确认用的是 `/MDd`，与 Illustrator 自带的 CRT 无冲突）。

## 4. 算法与代码导读

CDR 版与本插件的对应关系：

| CorelDRAW 版 (`boxAutoGroup.cpp`) | 本插件 | 说明 |
| --- | --- | --- |
| `GET_BOUNDING_BOX` | `sAIArt->GetArtTransformBounds(art, NULL, kVisibleBounds, …)` | AI 返回 `AIRealRect`（Y 向上，单位 pt）；取剪切蒙板后的可见边界，辅助线计入（v1.0.5 起） |
| `expand_bounding_boxes` | `sg::Expand` | 容差 > 0 外扩，< 0 内缩 |
| `isOverlapped` | `sg::Overlaps` | 严格 AABB 相交，仅贴边不算 |
| `find` / `unionSet` | `sg::UnionFind` | 路径压缩 + 按秩合并 |
| `sr->Shapes->Item[i+1]` 取对象 | `sAIArtSet->SelectedArtSet` + `IndexArtSet` | 顺序即文档 z 序（由下到上） |
| `srgp->Group()` | `NewArt(kGroupArt, kPlaceAbove, …)` + `ReorderArt(…, kPlaceInsideOnTop, group)` | 按原 z 序依次移入，保持前后关系 |
| `Box_DrawRectangle` | `SGCmdPreviewBoxes` | 画辅助框，用当前描边样式 |

**唯一实质改动：O(n²) → 扫描线。** 先把所有框按 `left` 排序，外层遍历到框 i 时，
内层一旦发现 `box[j].left > box[i].right` 就整段 break（后面的更靠右，不可能再相交）。
实测（`test/algo_test.cpp`，随机分布 + 2 万对象）：

```
n=20000  组数=16402  相交测试=878790  耗时=10.6 ms
```

同样数据用暴力两两比较是 2×10⁸ 次，按 CDR 注释里提到的经验值会到分钟级。

**其它两处工程处理：**

1. 选择集里"父级也被选中"的对象会被剔除（`SGHasSelectedAncestor`），
   否则把子对象搬进新组会拆散原有的群组结构。
2. 建组顺序按 z 序从小到大依次 `ReorderArt(..., kPlaceInsideOnTop, group)`，
   这样组内堆叠顺序与原来一致，不会出现"群组后图形前后关系变了"。

## 5. 已验证 / 未验证

已验证（本机可复现）：

- **真 SDK 编译通过**：`build_cl.bat "D:\AI2023SDK"` → `bin\Release\AiSmartGroup.aip`，
  98,304 字节，machine = x64，导出表里只有 `PluginMain`。
- **PiPL 资源回读**：`PIPL/PLUGIN` 共 112 字节，内容
  `ADBEivrs=2 / ADBEwx86="PluginMain" / ADBEkind='SPEA' / ADBEpinm="AI Smart Group"`，
  与 Illustrator 2023 自带官方插件的格式逐字节一致。
- 依赖只有 `USER32 / ADVAPI32 / MSVCP140 / VCRUNTIME140* / KERNEL32`，
  本机 `System32` 里都有（AI 也自带一份）。
- `g++ -std=c++17 -O2 src/Algo.cpp test/algo_test.cpp` → 60 轮随机 × 5 种容差，结果与暴力实现
  **完全一致**；链式重叠、容差边界、负容差、网格阵列等场景通过；2 万对象 10.6 ms。
- `rc.exe` 编译 `res/SmartGroup.rc` 通过；对话框资源 `#5/#101`、版本信息 `#16/#1` 都在 aip 里。
- `node test/jsx_algo_test.js` → JSX 版聚类 2800 组用例与暴力实现**完全一致**，2 万对象 42 ms。

真 SDK 编译时才发现并修掉的问题（用桩头文件一次都发现不了）：

| 现象 | 原因 | 修法 |
| --- | --- | --- |
| `SPConfig.h(81): fatal error C1189: #error` | 同时定义了 `MAC_ENV=0`，而它用 `defined()` 判断平台 | 只定义 `WIN_ENV` |
| `error C2375: PluginMain 重定义；不同的链接` | SDK 声明里没有 `__declspec(dllexport)` | 去掉 dllexport，改用链接器 `/EXPORT:PluginMain` |
| `LNK2019: ai::UnicodeString::UnicodeString` | 实现是 SDK 里的 `IAIUnicodeString.cpp` 源码，没编进来 | 加进编译列表 |
| `LNK2019: sSPBlocks` | 上者的 `ai::AutoBuffer` 依赖 SP Blocks 套件 | 定义并在启动时最先 Acquire |
| `GetCurrentPathStyle` 参数个数不对 | 真 SDK 是 4 个参数 | 补 `AIPathStyleMap / advStrokeParams / hasAdvFill` |
| 菜单中文乱码（潜在） | 默认 `kAIPlatformCharacterEncoding` 在中文 Windows 上是 GBK | 显式传 `kAIUTF8CharacterEncoding` |

未验证：

- **在 Illustrator 里实际点一遍菜单**。这台机器没权限往 `Program Files\...\Plug-ins` 写文件
  （`Permission denied`），所以装插件、启动 AI 这一步得你来跑。
- 脚本版的 `executeMenuCommand("group")` 也没在 AI 内实跑过（COM 自动化被安全策略拦了）。

## 6. 常见问题

**Q：编译通过、插件放进 Plug-ins 了，但菜单里没有，也没有任何报错。**
九成是 PiPL 没进 aip。用 `python tools\pe_pipl_dump.py "路径\AiSmartGroup.aip"` 看有没有
`PIPL/PLUGIN` 这一项；没有就说明"附加依赖项"里的 `$(ProjectDir)build\PiPL.res` 没生效。

**Q：菜单不在"窗口 → 实用程序"下。**
`src/Plugin.cpp` 里 `SGAddMenus()` 的 `parentGroup` 决定父组。中文/日文语言包的组名可能不同，
装不上时插件会自动新建一个自己的顶层菜单组（功能不受影响）。想挂到别处就换成对应组名常量。

**Q：选中很多对象后点菜单没反应。**
少于 2 个对象时会直接提示。另外如果在群组内部框选，请先选外层群组或双击进入隔离模式——
插件只处理"选择集里最外层"的对象。

**Q：群组后对象跑到了别的图层。**
AI 的群组不能跨图层。勾上"只在同一图层内群组"，或先把对象整理到同一图层。

**Q：想彻底卸载。**
删掉 `AiSmartGroup.aip` 即可；注册表项 `HKCU\Software\AI Smart Group` 可留可删。

## 7. 和 CDR 版的差异

- 少了 `BeginOpt/EndOpt`、`LogCreateShapeRange` 这类 CDR 专有事务与虚拟对象调用，AI 侧由
  "每次插件调用一个撤销事务" 自动处理。
- 容差单位从 CDR 的内部单位换成 mm/pt，并按文档 72 dpi 换算（`SGOptions::ToleranceInPoints`）。
- 增加了"同图层"、"预览容差框"、"记忆参数"、"统计回报"，以及上面提到的扫描线优化与
  父级剔除两处正确性处理。

## 8. v1.0.1 修了什么（v1.0 为什么"点了一点反应都没有"）

v1.0 是"编译通过但没人真点过菜单"的版本，装上之后点了没反应。逐条查下来是四个问题，
其中前两个任何一个都足以让用户看到"什么也没发生"：

| # | 问题 | 后果 | 修法 |
| --- | --- | --- | --- |
| 1 | 菜单父组用了 `kOtherPalettesMenuGroup`，它等于 `kToolPalettesMenuGroup` = **"Tool Palettes"** —— 这个组根本不在菜单栏里 | 菜单项加进去了，但**用户永远看不到**，表现就是"插件没反应" | 改成 `kWindowUtilsMenuGroup`（窗口 → 实用程序），失败再退到 `kHelpMenuGroup` / `kAboutMenuGroup`，每次尝试都写日志 |
| 2 | 建组后不校验结果：`ReorderArt` 失败（跨图层、锁定、隔离模式）时只留下一个**空群组**，空组在画布上完全看不见 | 看起来"什么都没发生"，且没有任何提示 | 建组后用 `GetArtFirstChild/GetArtSibling` 数组成员数，不足 2 就把成员放回原位、删掉空组，并在统计里报失败数 |
| 3 | 大量 `return kNoErr` 的静默失败（套件为空、建组失败、`showReport` 被关掉时更是彻底沉默） | 无从排查 | 新增 `SGLog()`，所有失败点写 `%TEMP%\AiSmartGroup.log`；组数为 0 或有失败时**强制**弹统计（当时的「诊断信息…」菜单项已在 v1.2.0 移除，排查改成看日志）|
| 4 | AI 的群组不能跨图层，v1.0 却把一个簇里的成员硬塞进同一个组 | 跨图层的成员 `ReorderArt` 必然失败 → 回到问题 2 | 一律按图层分桶聚类、按图层建组；一个簇跨了图层就拆成多组，并在统计里提示 |
| 5 | 群组内部堆叠顺序按"选择集顺序"排，而选择集顺序 ≠ 绘制顺序 | 群组后前后关系会乱 | 先用 `LayerArtSet()` 取图层内文档顺序，再按"下 → 上"依次 `ReorderArt(..., kPlaceInsideOnTop, group)` |
| 6 | 默认容差 0.0 | 对象看着挨着、实际不重叠 → 0 组，"像没反应" | 默认改成 1.0 mm（脚本版本来就是这个默认值） |
| 7 | 脚本版 `SGMergeOneCluster()` 用 `for(...) item.selected = true` 再 `executeMenuCommand("group")` | 逐个设选中在 AI 里不可靠，群组命令会**静默失败** | 改成一次性 `doc.selection = [数组]`，执行后校验返回的群组子对象数 ≥ 2 |

### 现在的排错方式

不管出什么事，先看日志 —— 面板右上角的弹出菜单里有「打开日志文件」，日志在：

```
%TEMP%\AiSmartGroup.log
```

日志里每次点击都有时间戳，包括：菜单点击 → 参数 → 选择集数量 → 每个图层几个对象 →
每个组建了几个成员 / 失败原因（带 Illustrator 返回的错误码）。

### 安装提醒

`install_aip.bat` 现在会：

1. 自己提权（需要管理员）；
2. **检测 Illustrator 是否在运行**（开着的话 `.aip` 被占用，`copy` 会失败——这是
   "装了但没效果"最常见的原因），可以直接帮你关掉；
3. 复制完回读文件大小，确认真的写进去了。

装完菜单在：**窗口 → 实用程序 → 智能群组**（Window → Utilities → 智能群组）。

## 9. v1.0.2 修了什么（"我明明选了 4 个对象，它说只选中 1 个"）

实测截图里的报错是：**智能群组至少需要 2 个对象，当前选中 1 个。**

日志给出了决定性证据：

```
selection: raw=5 top-level=1
```

`raw=5` = 选择集里其实有 5 个 art，`top-level=1` = 剔除"父级也在选择里"的对象后只剩 1 个。
也就是说：**那 4 个方块本身就在一个群组里**，选中群组时 Illustrator 的
`SelectedArtSet()` 会返回「群组 + 4 个子对象」，父级去重之后顶层就只剩下那个群组。
插件判断没错，但对用户完全没用 —— 用户看到的是"4 个方块被选中"。

| # | 问题 | 修法 |
| --- | --- | --- |
| 1 | 只处理"顶层选择"，选到群组时等于无解 | 顶层只剩 **1 个群组**时自动向下展开（最多 8 层），把子对象当作待分组对象；`SGCollectSelection()` 新增 `SGSelectionInfo`，记录 raw/top/展开层数 |
| 2 | 展开后新组会建在外层群组"里面" → 群组套群组 | 若外层群组的**每个子对象都被新组吸收**且没有散件，就把新组抬到外层同级位置，再删掉空壳（`DisposeArt`）；否则保留嵌套并写日志 |
| 3 | 群组内部对象的绘制顺序拿不到（`LayerArtSet()` 只看得到群组本身） | 新增 `SGSiblingOrderMap()`，按兄弟链枚举群组内顺序；每个对象记 `orderKey`，用 `stable_sort` 排序，保证建组后堆叠关系不变 |
| 4 | 拆壳后外层群组句柄已失效，收尾时还会去改它的选择状态 | 选中前先把已销毁的句柄从 `allSelected` 里移除 |
| 5 | 启动阶段 `AIPathSuite` 拿到 NULL（日志里 `path=0000000000000000`），"预览容差框"必然失败 | 新增 `SGEnsureOptionalSuites()`，命令执行时补拿 Undo/Doc/Path/PathStyle/Layer 套件 |
| 6 | 报错文案只有"至少 2 个对象" | 分两种情况：选了群组 → "你选中的是 1 个群组，但里面只有 N 个对象"；没选够 → 提示"直接选中群组，插件会自动展开" |

脚本版 `script/SmartGroup.jsx` 同步修好（v1.0.2）：`SGCollectSelection()` 里用
`GroupItem.pageItems` 展开，收尾时若外层子对象全被吸收就用 `executeMenuCommand("ungroup")`
把外壳解掉。

统计框里现在会多一行，明确告诉你发生过什么：

```
处理对象：4 个
生成群组：2 组（另有 0 个对象单独保留）
...
选择：你选中了 1 个群组，已自动展开为 4 个对象（原群组外壳已去掉）。
```

## 10. v1.0.3 修了什么（"动了没选的东西" + "前后顺序变了"）

这两个 bug 都能直接从日志里看出来。

### bug 1：选了一部分，却把整个群组都分组了

```
[11:27:11] selection: raw=226 top-level=1          <- 只选中了 226 个 art
[11:27:11] expand: group ... -> 445 child art(s)   <- 却把群组的 445 个子对象全拿出来了
```

v1.0.2 的规则是"顶层只剩 1 个群组就整组展开"，太粗暴。而且 `SelectedArtSet()`
在选中群组时本来就返回「群组 + 全部后代」，所以用户用直接选择工具只选了里面几个，
解析出来顶层依然只有那个群组，于是被整组展开。

v1.0.3 改成先数一下"选择集里属于这个群组的后代"有多少个：

| 情况 | 判据 | 处理 |
| --- | --- | --- |
| 整个群组被选中（单击群组） | 后代数 ≥ 群组子对象数 | 展开，处理全部子对象（>200 个时先弹确认） |
| 只选了里面几个（白箭头） | 后代数 < 群组子对象数 | **只处理这几个**，其它一律不碰 |
| 选的是图层组（`IsArtLayerGroup`） | — | 拒绝展开（等于整层，绝不碰） |

另外，整组展开且对象超过 200 个时会弹一次确认框，防止误点。

### bug 2：分组后前后顺序被打乱

根因是绘制顺序的方向搞反了。SDK 的 `AIArtOrder` 写得很明确：

```c
/** Return values from GetArtOrder(). The order in which art objects are
    encountered in a GetArtSibling() tree traversal.
    "Before" means above or in front in the paint order,
    "After" means behind or below in the paint order. */
```

也就是说 **兄弟链遍历的第一个 = 最上层（最前面）**；`AILayer.h` 里
`kPlaceAboveAll (inserts at 0)` 也印证了 index 0 就是最前面。

而 `kPlaceInsideOnTop` 每次都把对象放到**最上层**，所以：

- v1.0.2：按"前→后"正着插 → 每插一个就被顶到最上面 → 整组顺序被翻转；
- v1.0.3：按"后→前"倒着插 → 最终顺序与原来完全一致。

回滚路径同理（按前→后依次放回组前面）。

### 另外去掉了"拆掉外层群组空壳"

v1.0.2 想把新组抬到外层同级再删壳，实测 `ReorderArt(kPlaceAbove, 图层级群组)`
会静默失败（日志里一直是 `removed=0 (err=-1)`），而且这种跨容器搬动本身就有打乱
顺序的风险。v1.0.3 不再搬：新组就留在原群组内部，需要拍平的话自己 `Ctrl+Shift+G`
一次即可（一步可撤销）。

> 注意：如果你之前用 v1.0.2 跑过，文档里可能已经留下了多层嵌套的群组。
> 建议先撤销（`Ctrl+Z`）或重新打开文件，再用 v1.0.3 试。

## 11. v1.0.4 修了什么（"选了一整页，还是说只有 1 个对象"）

实测日志的分水岭是这一行：

```
selection: art 0000020477A8B5F0 is a LAYER group (64 children), refuse to expand
selection: raw=65 top-level=1 expanded=0(final items=1)
```

**`raw=65`** 说明选择集里其实有 65 个 art（那个容器 + 它全部的 64 个子对象），
用户看到的是整页都被选中了。但 v1.0.3 里我加了一条"图层组一律拒绝展开"的保护，
于是容器被原样留下 → 只有 1 个对象 → 报"至少需要 2 个对象"。

问题在于：这个文件的所有内容都放在一个**图层组（子图层）**里。删掉那条保护就行，
但要同时保证"只选了里面一部分"时不能整层乱动。

| # | 问题 | 修法 |
| --- | --- | --- |
| 1 | 容器是图层组（`IsArtLayerGroup`）时直接拒绝展开 | 群组和图层组统一按"容器"处理：整体选中就展开、局部选中就只取选中的那几个 |
| 2 | 判据写在 `if/else` 分支里，图层组的分支把展开逻辑整个跳过了 | 重写成 `while` 循环：先数"选择集里属于该容器的后代数"，< 子对象数 → 局部选择；≥ → 整体展开，最多 8 层 |
| 3 | 多选时若某个 root 是图层组，它会作为一个巨大色块参与聚类，把周围无关对象全并进来（"没选中的也被分组"的另一个来源） | 多选时把图层组**展开成直接子对象**（真群组不动，群组是设计单位） |
| 4 | 一个簇里跨了不同父容器时，`ReorderArt` 跨容器搬动可能失败 → 空组 → 回滚 | 建组前按 **(图层, 父容器)** 二次分桶，跨容器的簇直接拆开建组并计入统计 |

`SGIsLayerGroup()` 现在的语义是"对应图层/子图层的组"（SDK 原文：*a group that
corresponds to a layer or a sublayer*），展开它只是枚举子对象，建组仍发生在这个容器
内部，不会动到容器外面任何东西。

### 怎么判断插件看到的是"你真选的那些"

统计框里会写清楚：

- `选择：你选中了 1 个群组/子图层，已展开为 N 个对象（新组留在这个容器内部）。`
- `选择：在群组内部操作，只处理你选中的 N 个对象。` —— 说明是按局部选择处理的

## 12. v1.0.5 改了什么（蒙板边界 + 辅助线 + 作者信息）

### 作者信息

| 位置 | 内容 |
| --- | --- |
| 版本资源（文件属性 → 详细信息） | `CompanyName` / `Author` = `兰雅 lyvba.com`，`ProductName` = `兰雅智能群组`，`LegalCopyright` = `Copyright (C) 2026 兰雅 lyvba.com` |
| 子菜单 | 窗口 → 实用程序 → **兰雅智能群组**（内部组名仍是 `AI Smart Group Group`，改它等于换插件，不动） |
| 参数对话框 | 标题「兰雅智能群组」，底部一行「外框＝剪切蒙板后的可见边界；  作者：兰雅  lyvba.com」 |
| 关于 / 诊断 / 所有提示框标题 | 兰雅智能群组 1.0.5 |
| 撤销步名称 | 兰雅智能群组 |

改作者信息只需要动 `src/Plugin.h` 里的 `SG_PLUGIN_AUTHOR` / `SG_PLUGIN_SITE`，
和 `res/SmartGroup.rc` 的 `VERSIONINFO` 两处。

### 外框改按"蒙板边界"算

SDK 里 `GetArtBounds()` 的定义（`AIArt.h` 原文）是：

```c
/** This function has the same behavior as GetArtTransformBounds()
    with a null transform and kVisibleBounds|kExcludeGuideBounds. */
AIAPI AIErr (*GetArtBounds) ( AIArtHandle art, AIRealRect *bounds );
```

也就是说它是"**排掉辅助线**的可见框"。而真正能拿到蒙板边界的接口是带 flags 的那个：

```c
AIAPI AIErr (*GetArtTransformBounds) ( AIArtHandle art, AIRealMatrix *transform,
                                       ai::int32 flags, AIRealRect *bounds );
```

| 需求 | flags | 说明 |
| --- | --- | --- |
| 蒙板裁过的可见边界 + 辅助线计入 | `kVisibleBounds`（= 0x0000） | v1.0.5 默认走这条 |
| 只要看得见的图形（老行为） | `kVisibleBounds \| kExcludeGuideBounds` | 选项取消勾选时用 |
| 可见框为空时的兜底 | `kControlBounds` | 忽略蒙板与描边，辅助线仍在里面 |

所以取框变成三级阶梯（`src/SmartGroup.cpp` 的 `SGGetArtRect`）：

```
① GetArtTransformBounds(kVisibleBounds)             ← 蒙板裁剪 + 含辅助线
   └ 若是“剪切蒙版组”，再和蒙板自己的框取交集         ← SGClipMaskRect 兜底
② GetArtTransformBounds(kControlBounds)             ← ① 是空框（例如群组里只剩辅助线）
③ GetArtBounds()                                    ← 最后的兼容兜底
```

空框的判定是“宽和高都不大于 0”，所以横向/纵向的一条线不会被误当成空对象。

### 蒙板兜底：为什么要自己再找一次蒙板

`kVisibleBounds` 按设计就该裁掉蒙板外面的部分，但实际文件里（蒙板是复合路径/文字，
或缓存框没刷新）会返回没裁过的框。所以插件对**剪切蒙版组**额外做一步：

1. 用 `GetArtUserAttr(group, kArtIsClipMask)` 判断这个组是不是剪切蒙版组；
2. 在直接子对象里找带 `kArtIsClipMask` 的蒙板（多个蒙板取交集），取它的 `kControlBounds`；
3. 只有"可见框超出了蒙板框"时才取**交集**——可见框本来就正确时一个点都不改。

也就是说：SDK 裁得对 → 采用 SDK 的结果；SDK 没裁 → 用蒙板框补上。
统计框里 `N 个剪切蒙版对象的外框按蒙板收窄过` 就是这一步真正生效的次数。

### 辅助线处理

`kVisibleBounds` 默认就把辅助线算进边界，只有显式加 `kExcludeGuideBounds` 才排除。
所以：

- 物件本身是路径、旁边/里面挂了一条辅助线 → 外框包含那条辅助线；
- 群组里用 `Ctrl+5`（建立辅助线）把某个物件转成了辅助线 → 这条辅助线的范围同样计入群组外框，
  **"以辅助线大小当作物件边界"**；
- 群组里*只*装着辅助线时，① 可能返回空框，② 会用几何边界补上，不会被当成空对象丢掉。

想确认规则真的生效，看两处：

1. 统计框多了一行：

   ```
   外框：按剪切蒙板后的可见边界计算（辅助线计入），其中 N 个对象的外框因辅助线而变大；M 个剪切蒙版对象的外框按蒙板收窄过
   ```

   `N` 是"含辅助线 / 不含辅助线"两次取框结果不同的对象数——**N > 0 说明确实吃到了辅助线**；
   `M` 是"可见框超出蒙板框、被蒙板收窄"的对象数——**M > 0 说明 SDK 自己没裁干净，是插件的蒙板兜底起了作用**。
2. 日志 `%TEMP%\AiSmartGroup.log`：

   ```
   done: items=.. bounds[visible=.. control=.. legacy=.. guideAffected=.. maskClipped=.. includeGuides=1]
   bounds: art 0000020... has guide(s) in bounds [...] vs no-guide [...]
   bounds: art 0000020... clip group: visible [...] -> mask [...] (masks=1)
   ```

   `guideAffected` / `maskClipped` 和统计框里的 N / M 一一对应；逐条 `bounds:` 行给出了两次框的具体数值，
   怀疑哪个对象判错时可以直接比对。

### 这一版验证到哪一步

已在本机跑通：

- `build_cl.bat "D:\AI2023SDK"` 真 SDK 编译通过，产物 `bin\Release\AiSmartGroup.aip`（x64，98,304 字节），
  `PIPL/PLUGIN` 资源在（`python tools\pe_pipl_dump.py` 检查通过）；
- 版本资源回读：`CompanyName=兰雅 lyvba.com`、`ProductName=兰雅智能群组`、`ProductVersion=1.0.5.0`
  （`(Get-Item xxx.aip).VersionInfo`）；
- 对话框资源用 Win32 真建出来量过（`test/dlgtest.c`）：标题「兰雅智能群组」、新复选框
  `辅助线计入外框（含物件转成的辅助线）` 在选项框内、作者行与两个按钮都不越界，
  中文无乱码。

还需要你在 Illustrator 里点一遍确认（本机没有写 `Program Files\...\Plug-ins` 的权限）：

1. 找一张**带剪切蒙版**的图：蒙板外的图形很长但被裁掉了 → 插件不该再把它和远处对象并在一起；
2. 找一个群组，里面用 `Ctrl+5` 把某个方块转成辅助线 → 分组时该群组的外框应覆盖到辅助线；
3. 打开统计，看「其中 N 个对象的外框因辅助线而变大」这一行的 N 是否符合预期。

## 13. v1.1.0 改了什么（辅助线尺寸修复 + AI 原生浮动面板）

### 13.1 bug 修复：矩形 / 圆转成辅助线后，外框尺寸不对

现象：客户把矩形、圆、路径（甚至整组）用 `视图 → 辅助线 → 建立辅助线`（Ctrl+5）
转成辅助线，插件给它们算出来的外框偏大、偏小、甚至为 0，
于是"该并的没并、不该并的并了"。

原因：转成辅助线之后它仍然是路径对象。SDK 原文（`AIPath.h`）：

```
Some paths are also used as guides. In all other respects they are paths,
with the same contents and attributes.
```

但两个边界接口对辅助线的口径不一致：

- `kVisibleBounds` 把辅助线当成"没有画任何东西"，常常返回空框；
- 退到 `kControlBounds` 又会把描边/效果算进去，或者拿到没有刷新的旧缓存。

v1.0.5 的取框顺序是"先可见框、空了再退几何框"，这两条对辅助线都不靠谱。

现在（`src/SmartGroup.cpp` → `SGGetArtRect` 的第 ⓪ 步）：

1. 用 `AIPathSuite::GetPathGuide()` 判断是不是辅助线 —— 这是官方接口，
   "物件转成的辅助线"同样返回 true；群组/复合路径会递归看里面有没有辅助线。
2. 只要有辅助线就**不再问 SDK 要框**，自己按路径几何算：

   - 三次贝塞尔用**真实极值**（解 `B'(t)=0` 的二次方程），不是控制点包围盒，
     所以圆、椭圆、圆弧不会被放大；
   - 组 / 复合路径递归到叶子取并集；
   - 叶子不是路径（文字、位图、符号）时退回 SDK 边界，保证"辅助线 + 图片"的组不漏图片；
   - 对象同时还挂着剪切蒙版时，再用蒙板自己的框收一道。

3. 选项里取消"辅助线计入外框"时，容器里的辅助线会被跳过（等于老行为）；
   但对象**自己**就是辅助线时始终按它自己的几何量 —— 否则它的尺寸是 0，压根没法参与比较。

怎么确认生效：日志里每个含辅助线的对象会多一行，把"自己算的框"和 SDK 三种口径并排放：

```
bounds: art 0000020... guide geometry [..] (sdk visible=1[..] noguide=0[..] control=1[..] self=0)
```

统计框里也会写「含辅助线的 N 个对象按路径几何算」，N 就是走了这条新路径的对象数。

### 13.2 新功能：AI 原生浮动面板

菜单 **窗口 → 实用程序 → 兰雅智能群组 → 群组面板**（也可以再点一次收起）。

面板不是"用 Win32 仿 AI 的窗口"，而是 SDK 的 `AIPanelSuite` 建的真面板：

| 部分 | 由谁画 | 说明 |
| --- | --- | --- |
| 面板外框 / 标题 / 折叠 / 停靠 / 关闭按钮 | Illustrator | 和 2023 自带面板完全一致，深浅色自动跟主题 |
| 内容区 | 插件（`src/PanelUI.cpp` 自绘） | 一个普通的子窗口，GDI 画圆角按钮、勾选框、输入框边框 |
| 右上角弹出菜单 | `AIPanelFlyoutMenuSuite` | 参数设置 / 打开日志 / 恢复默认 / 关于 |

面板上能做的事：

- 容差输入（`↑`/`↓` 微调 0.1，按住 Shift 是 1；回车直接执行）+ mm/pt 切换；
- 四个选项（同图层 / 选中结果 / 显示统计 / 辅助线计入外框）改了立刻存注册表，
  菜单命令和面板永远共用同一份参数；
- 蓝色主按钮「智能群组」：跑完把结果写在下方状态区（对象数、组数、容差、辅助线数、耗时），
  不再弹统计框；
- 面板被关闭（点 ×）只是隐藏，再点菜单秒开；AI 退出时插件会
  `AIPanelSuite::Destroy()` 把面板和弹出菜单一起销毁（靠 `kAIApplicationShutdownNotifier`），
  不会在窗口菜单里留空壳。

配色来自 `AIUIThemeSuite::GetUIThemeColor(kAIUIThemeSelectorPanel, ...)`，
AI 切换界面亮度时会收到 `kAIUIBrightnessChangedNotifier` 自动重绘，深色/浅色都对。

### 13.3 面板版式怎么自测（不用装进 Illustrator）

`PanelUI` 这一层刻意不引用任何 SDK 符号，所以能单独渲染成图片检查：

```bat
cl /nologo /EHsc /MD /O2 /utf-8 test\panel_preview.cpp src\PanelUI.cpp ^
   /Fetest\panel_preview.exe user32.lib gdi32.lib comctl32.lib
test\panel_preview.exe
```

会输出 `panel_dark.bmp` / `panel_light.bmp`，看版式、间距、有没有裁字。
本机已经跑过：深色 268×280、浅色 244×252（面板最小尺寸）都不裁字、不重叠。

### 13.4 这一版验证到哪一步

- `build_cl.bat "D:/AI2023SDK"` 真 SDK 编译通过（无警告），产物 `bin\Release\AiSmartGroup.aip`；
- 版本资源：`1.1.0.0`，`CompanyName=兰雅 lyvba.com`；
- 面板版式用 `test\panel_preview.exe` 渲染成 bmp 逐张看过（深浅色 / 最小尺寸）；
- **没做**：在 Illustrator 里真点面板（本机对 `Program Files\...\Plug-ins` 没有写权限，
  需要你双击 `install_aip.bat` 提权安装）。装好后请重点确认三件事：
  1. 窗口菜单里能开出面板，拖动/停靠/折叠正常，AI 切深浅色后颜色跟着变；
  2. 面板上点「智能群组」能正常分组，状态区有数字，撤销一步能整体回退；
  3. 找几个 `Ctrl+5` 转成辅助线的矩形/圆，分组时它们的外框应该正好等于图形本身。

## 14. v1.2.0 改了什么（面板里点了没反应 + 去掉预览/诊断 + 面板改名）

### 14.1 「控制面板」改名为「群组面板」

菜单项、安装提示、文档统一改成 **群组面板**。面板在 AI 里的标题仍然是「兰雅智能群组」，
内部标识（`com.lyvba.smartgroup.panel`）没动，所以旧版装过的用户不会多出一个重复面板。

### 14.2 删掉了「预览容差框」和「诊断」

面板上的两个次按钮、面板右上角弹出菜单里的两项、以及主菜单里的两个菜单项**全部移除**，
对应的命令实现（`SGCmdPreviewBoxes` / `SGCmdDiagnostics`）和只给它用的
`SGCreateRectArt()` 也一起删了 —— 不留"菜单没了、代码还在"的死角。

排查问题改为看日志：面板弹出菜单 → **打开日志文件**。

### 14.3 修复：面板里点「智能群组」没反应

**现象**：从菜单跑完全正常，在面板里点同一个按钮却什么都不发生 —— 不建组、不提示，
状态区也停在原来那句话。勾选框倒是能正常点。

**日志证据**（`%TEMP%\AiSmartGroup.log`，同一台机器、同一个文档）：

```
[13:56:25] menu click: item=0000024B23B2B4D0 ...
[13:56:25] selection: raw=11 top-level=1 expanded=1(final items=10)     ← 菜单里正常
[13:56:25] done: items=10 groups=2 solo=2 ...

[13:56:53] ---- 智能群组 start (dialog=0, panel=1) ----                   ← 面板里
[13:56:53] SelectedArtSet/CountArtSet failed (err 1146045247)              ← 1146045247 = 'DOC?'
[13:56:53] selection: raw=0 top-level=0 expanded=0(final items=0)
```

`1146045247` 就是 `kNoDocumentErr`（`AITypes.h` 里的 `'DOC?'`）。也就是说：
**面板按钮是被操作系统直接叫起来的，这时候 Illustrator 没有建立应用上下文**，
`sAIDocument->GetDocument()` 失败、`sAIArtSet->SelectedArtSet()` 也跟着失败，
插件拿到的"选择"永远是 0 个 → 走到"至少需要 2 个对象"的分支，看起来就是没反应。

这不是猜的，SDK 在 `AIContext.h` 里写得很清楚：

> Most plug-ins don't need to use these functions, because Illustrator manages the context.
> In rare situations, however, a plug-in may need to make changes to the context. For example,
> **if a plug-in is called directly by the operating system, Illustrator has not established the
> context. If the plug-in wants to make SDK calls in response, it should use `PushAppContext()`
> and `PopAppContext()`.**

**修法**（`src/Panel.cpp` → `SGAppContextScope`）：

```cpp
{
    SGAppContextScope ctx("smart group");   // 必要时 PushAppContext(gPluginRef, &ctx)
    SGRunSmartGroup(false, &summary);       // 这时 GetDocument / SelectedArtSet 都正常
}                                           // 析构里 PopAppContext
```

- 已经有**有效**上下文（能取到文档）时不重复压栈；有上下文却取不到文档（坏上下文）照样自己建一个；
- 套件缺失 / Push 失败都会写日志，不会静默降级；
- 上下文同时也是"一步可撤销操作"的作用域，所以面板里建组和菜单里一样，**一次 Ctrl+Z 整体回退**。

顺带加的兜底：`SGRunSmartGroup` 开头先确认有文档，没有就明确说
「没有打开的文档。请先打开或新建一个文档，再执行。」，不再用"当前选中 0 个"糊过去。

### 14.4 这一版怎么验证的

- `build_cl.bat` 真 SDK 编译通过（无警告），产物 `bin\Release\AiSmartGroup.aip`（v1.2.0，PiPL OK）；
- 面板版式：`test\panel_preview.exe` 重新渲染 —— 深色 268×280、浅色 244×252（新的最小尺寸），
  没有裁字与重叠（次按钮去掉后状态区自动上移，尺寸也跟着收紧了）；
- 交互自测 6 项全过（勾选框、单位切换、主按钮、回车解析、非法输入回落）；
- 参数对话框：`test\dlgtest.exe` 复量，控件仍不越界、中文正常；
- **需要你确认**（本机对 `Program Files\...\Plug-ins` 没有写权限，装不了）：
  双击 `install_aip.bat` → 重启 Illustrator → 在面板里点一次「智能群组」，
  日志里应该出现：

  ```
  panel: pushed app context for "smart group" (ctx=...)
  selection: raw=N top-level=M expanded=... (final items=K)
  done: items=K groups=... failed=0 ...
  panel: popped app context (smart group)
  ```

  有这几行就说明选择真的读到了；状态区也会显示「N 个对象 → X 组 …」。

---

## 15. v1.2.1 改了什么（重启 AI 后，面板不再自己出现）

### 15.1 现象

关掉 Illustrator 再打开，**群组面板不见了**；在 Window 菜单里点「群组面板」才出来，
而且总是回到默认位置，上次拖到哪儿、拉多大、有没有和「图层」并成一排，全忘了。

### 15.2 原因：以前面板只在"点菜单的那一刻"才被创建

`AIPanelSuite::Create()` 以前写在 `SGPanelCreate()` 里，而 `SGPanelCreate()` 只有菜单被点时才跑。
也就是说 **AI 启动的整个过程中，这个面板根本不存在**：

- AI 读工作区 / 面板布局时找不到它 → 没有"上次的位置"可恢复；
- 插件自己也没有任何"上次是开着的"记录 → 谁都不会去把它打开。

另外 SDK 这边确实只给了"运行时"的接口，没有持久化：
`AIPanelSuite` 里没有 `IsPanelVisible` 的存档项，也没有**停靠组（dock group）的读写接口**；
`Move()` 的文档明确写着 *"Has no effect if the panel is docked."* ——
连"面板现在是不是停靠状态"都问不出来。

### 15.3 做法：把"建面板"和"开面板"拆成两步

| 时机 | 做什么 | 为什么 |
|---|---|---|
| `kSPInterfaceStartupSelector`（插件启动） | `SGPanelCreateFrame()`：只向 AI 登记面板对象，**不显示、不建内容区** | 面板必须在 AI 恢复工作区**之前**就存在，才有机会被放回原来的面板组。SDK 样例 `EmptyPanel` 也是在 `StartupPlugin()` 里建面板的 |
| `kAIApplicationStartedNotifier`（AI 启动完成，只发一次） | 按存档决定 `Show(true/false)`，并还原尺寸 / 位置 / 折叠 | SDK 文档对这条通知的原话就是：*"an opportunity to perform additional setup operations such as **restoring plug-in window positions and visibility**"* |
| `kAIApplicationShutdownNotifier` / 关闭按钮 / 菜单开关 | `SGPanelSavePrefs()` 落盘 | 存的是"这次的样子"，下次照抄 |

存档位置（和参数同一个键）：`HKCU\Software\AI Smart Group`

| 值 | 类型 | 含义 |
|---|---|---|
| `PanelAutoOpen` | DWORD | 启动时自动打开（默认 1） |
| `PanelWasClosed` | DWORD | 上次是用户主动关掉/隐藏的（这时不自动弹） |
| `PanelRect` | BINARY(`RECT`) | 上次的屏幕矩形（含外框） |
| `PanelInnerW/H` | DWORD | 内容区尺寸，恢复时喂给 `SetSize` |
| `PanelMinimized` | DWORD | 上次是折叠状态 |

细节：

- **主动关 ≠ 崩溃**：点面板的 × 或者菜单里关掉，会记 `PanelWasClosed=1`，下次启动就**只登记不弹出**，
  菜单里点一下照样立刻出来（面板对象一直活着，`Show` 一下就显示，不用重建）。
- **换显示器不飞走**：`SGRectOnScreen()` 检查存档矩形还在不在当前工作区内，不在就丢弃、用默认位置。
- **已经被 AI 停靠时不硬拽**：恢复时先 `SetSize` 再 `Move`。`Move` 对停靠中的面板是空操作，
  所以 AI 若把面板放回了原来的组，这一步不会把它从组里拽出来变成浮动窗口。
- **启动阶段套件没就绪的兜底**：`SGPanelCreateFrame()` 失败（`sAIPanel` 为 NULL 等）只写日志，
  `kAIApplicationStartedNotifier` 里会再建一次；弹出菜单套件若那时才可用，也会补挂上去。
- 面板右上角弹出菜单新增一项 **「启动时自动打开面板」**，带勾选状态，可以整体关掉这个行为。

### 15.4 关于"和其他面板并成一排 / 组合"

- **能做的**：面板可以像原生面板一样被拖进任何面板组（比如和「图层」「外观」并排成标签页），
  拖进去后 AI 面板框架自己会在**这一次运行**里保持这个分组；重启后我们保证面板**一定会被重新登记 + 打开**，
  位置/尺寸按存档还原。
- **做不到的**：SDK 没有提供停靠组（dock group）的读写接口，插件无法用代码把面板塞进某个内置面板组，
  也无法在重启后强行复原标签页归属。这一层完全由 Illustrator 自己的面板管理器决定，
  我们只能保证"面板提前存在"，让它有机会被恢复。
- 如果重启后发现分组没保持，把它拖进目标面板组一次即可 —— 位置和开关这一层我们是有存档的。

### 15.5 这一版怎么验证的

- `build_cl.bat` 真 SDK 编译，**零警告**；产物 `bin\Release\AiSmartGroup.aip`（v1.2.1，129,024 字节，x64，导出 `PluginMain`，PiPL OK）；
- 版本资源：`FileVersion 1.2.1.0`、`CompanyName 兰雅 lyvba.com`；
- **需要你确认**（本机对 `Program Files\...\Plug-ins` 没有写权限）：双击 `install_aip.bat` 提权安装 →
  重启 Illustrator，日志 `%TEMP%\AiSmartGroup.log` 里应该依次出现：

```
panel prefs: autoOpen=1 wasClosed=0 rect=...,... inner=268x280 min=0
panel: frame created ahead of startup (flyout=yes)
notifier: application started -> restore panel
app started: autoOpen=1 wasClosed=0 -> create(show=1)
app started: Move to X,Y -> err 0 (docked, ignored)     ← 逗号后这段只在 Move 失败/停靠时出现
```

  然后点面板的 × 关掉、退出 AI、再打开：面板应当**自动回来**在原来的位置；
  再试一次"关掉面板 → 退出 → 重开"，这次不会自动弹（因为上次是主动关的），菜单点一下立刻出来。
