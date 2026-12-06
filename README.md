# AI Smart Group · Illustrator 智能群组插件（AIP）

一个 Adobe Illustrator 2023 (27.x, 64 位) 的 C++ AIP 插件：按**外框重叠关系**把散落的对象自动群组，
思路和 `boxAutoGroup.cpp`（CorelDRAW 版）一致，但把 O(n²) 的两两比较换成了扫描线剪枝。

```
选中一堆对象 → 每个对象取外框 → 按容差外扩/内缩 → Union-Find 合并相交框 → 每组建一个群组
```

## 0. 两种用法，先看这里

| 方式 | 需要装什么 | 得到什么 | 适合 |
| --- | --- | --- | --- |
| **A. 插件版** | Illustrator SDK（本机 `D:\AI2023SDK`） | 常驻菜单的 `AiSmartGroup.aip`，**已经编好了** | 想固定在菜单里、给别人分发 |
| **B. 脚本版** | 什么都不用装 | `script/SmartGroup.jsx` | 临时用；或插件装不上时兜底 |

两条路是同一套算法（`SGClusterRects` 与 `sg::ClusterRects` 逐行对应），效果一致。

### A. 插件版：`bin\Release\AiSmartGroup.aip` 已经编好

只要两步：

1. 双击 `install_aip.bat`（会自己申请管理员权限），把 aip 复制进
   `C:\Program Files\Adobe\Adobe Illustrator 2023\Plug-ins\`；
2. 重启 Illustrator，菜单在 **窗口 → 实用程序 → 智能群组**。

要重新编译（改了代码之后）：

```bat
build_cl.bat "D:\AI2023SDK"
```

`build_cl.bat` 直接用 `cl.exe`，**不需要 Visual Studio**（用本机的 `C:\MSVC2022`）；
装了完整 VS2022 的话也可以用 `build_aip.bat` 走 MSBuild。

### B. 脚本版：装不上插件时用它

1. Illustrator 里 **文件 → 脚本 → 其它脚本…**，选中 `script/SmartGroup.jsx`；
2. 想固定到菜单：双击 `script/install_jsx.bat`，之后 **文件 → 脚本 → SmartGroup** 直接点。

和插件版的差别：撤销粒度是"一组一步"（插件是整个命令一步）；没有"按上次容差直接执行"，
每次都会弹参数框。预览容差框、同图层分组、参数记忆都有。

## 1. 功能

| 菜单项 | 说明 |
| --- | --- |
| 智能群组… | 弹参数对话框（容差、单位、选项），然后执行 |
| 按上次容差再群组 | 不弹框，直接用上次的参数，适合连续处理 |
| 预览容差框… | 把每个对象"外扩后的框"画成描边矩形，直观看到谁会和谁并到一起（对应 CDR 版的 `BBox_DrawRectangle`）|
| 关于 智能群组 | 版本信息 |

菜单位置：**窗口 → 实用程序 → 智能群组**（装不上时插件会自动退化为自建菜单组，见 §6）。

参数（会记在 `HKEY_CURRENT_USER\Software\AI Smart Group`）：

- **容差**：正数外扩、负数内缩、0 表示只按实际外框判断。单位可选 mm / pt。
  两个对象外框的间隙 < 2×容差 才会被并到一起。这是最需要调的参数：排版碎元素一般 0.5~2 mm 就够。
- **只在同一图层内群组**：AI 的群组不能跨图层，跨图层群组会把对象搬到第一个对象所在图层；
  勾上这个选项就只在各自图层内部分别成组。
- **完成后选中结果** / **完成后显示统计信息**：统计里会给出对象数、组数、碰撞检测次数、耗时。

每个命令是一个撤销步（Illustrator 为每次插件调用自动开一个撤销事务）。

## 2. 目录结构

```
AiSmartGroup/
├── AiSmartGroup.sln / .vcxproj       VS2022 工程（x64，输出 .aip）
├── build_cl.bat                      ★ 一键编译（只用 cl.exe，不需要 VS）
├── build_aip.bat                     一键编译（走 MSBuild，需要 VS2022）
├── install_aip.bat                   ★ 装进 AI 的 Plug-ins（自动提权）
├── bin/Release/AiSmartGroup.aip       ★ 已编好的插件
├── script/
│   ├── SmartGroup.jsx                脚本版，功能等价，不需要 SDK
│   └── install_jsx.bat               装进 AI 的“文件 → 脚本”菜单
├── src/
│   ├── Algo.h / Algo.cpp             ★ 核心算法，纯 C++，不依赖 SDK，可单独编译测试
│   ├── Plugin.h                      全局声明、选项结构、提示框
│   ├── Plugin.cpp                    PluginMain / 启动关闭 / 菜单安装 / 菜单分发 / DllMain
│   ├── Suites.h / Suites.cpp         AI 各 suite 指针的定义与 Acquire/Release
│   ├── SmartGroup.cpp                ★ 主命令：取选择、取外框、聚类、建组、预览框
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

产物 `bin\Release\AiSmartGroup.aip`（59,904 字节，x64，导出 `PluginMain`），
`install_aip.bat` 会自己申请管理员权限复制到 Plug-ins 目录。重启 Illustrator 即可。

卸载：`install_aip.bat /u`。

调试：把 `bin\Release\AiSmartGroup.aip` 配成调试目标，命令填 `Illustrator.exe` 的完整路径，
即可附加调试（Debug 配置要确认用的是 `/MDd`，与 Illustrator 自带的 CRT 无冲突）。

## 4. 算法与代码导读

CDR 版与本插件的对应关系：

| CorelDRAW 版 (`boxAutoGroup.cpp`) | 本插件 | 说明 |
| --- | --- | --- |
| `GET_BOUNDING_BOX` | `sAIArt->GetArtBounds` | AI 返回 `AIRealRect`（Y 向上，单位 pt） |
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
  59,904 字节，machine = x64，导出表里只有 `PluginMain`。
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
