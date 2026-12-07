//----------------------------------------------------------------------------
// Plugin.cpp -- 插件入口、启动/关闭、菜单安装、消息分发
//
// Illustrator 插件的生命周期：
//   PluginMain(kSPInterfaceCaller, kSPInterfaceStartupSelector)   -> 启动
//   PluginMain(kCallerAIMenu,      kSelectorAIGoMenuItem)         -> 菜单被点
//   PluginMain(kSPInterfaceCaller, kSPInterfaceShutdownSelector)  -> 关闭
// 每个 selector 都会自动生成一个撤销事务，所以不用手动开启撤销。
//----------------------------------------------------------------------------
#include "Plugin.h"
#include "Suites.h"
#include "Panel.h"

#include <cstring>

#ifndef ASAPI
#define ASAPI
#endif

//------------------------------ 全局对象 -----------------------------------
SPPluginRef      gPluginRef      = nullptr;
HINSTANCE        gInstance       = nullptr;

// v1.2.4 起菜单只剩“群组面板”一项：智能群组 / 再群组 / 关于都只从面板里进。
AIMenuItemHandle gMenuPanel      = nullptr;

// 通知器（主题变化重绘面板、AI 启动完成后还原面板、退出时销毁面板）
AINotifierHandle gNotifyBrightness = nullptr;
AINotifierHandle gNotifyAppStarted = nullptr;
AINotifierHandle gNotifyShutdown   = nullptr;

SGOptions        gOptions;

namespace {

// 菜单里只留一个“群组面板”：它是打开面板的唯一入口（面板被关掉后要靠它叫回来）。
// 智能群组 / 参数设置 / 关于都在面板里，菜单里再来一套是重复入口，v1.2.4 删掉了。
ASErr SGAddPanelMenuItem(const char* groupName)
{
    if (!sAIMenu || !gPluginRef) return kNoErr;

    AIPlatformAddMenuItemDataUS data;
    data.groupName = groupName;
    data.itemText  = SGText("群组面板");

    AIMenuItemHandle item = nullptr;
    const ASErr err = sAIMenu->AddMenuItem(gPluginRef, nullptr, &data,
                                           kMenuItemNoOptions, &item);
    if (err != kNoErr || !item) {
        SGLog("AddMenuItem(group=\"%s\") -> err %d (item=%p)",
              groupName, (int)err, (void*)item);
        return (err != kNoErr) ? err : kNoErr;
    }

    gMenuPanel = item;
    return kNoErr;
}

ASErr SGAddMenus()
{
    if (!sAIMenu) {
        SGLog("menu suite is null, skip menu install");
        return kNoErr;
    }

    // 目标位置：窗口 > 实用程序（Window > Utilities）
    //
    // 坑（v1.0 的实际 bug）：不能用 kOtherPalettesMenuGroup，
    // 它 == kToolPalettesMenuGroup == "Tool Palettes"，那个组不在菜单栏里，
    // 菜单项加进去用户根本看不见，表现就是“插件好像没反应”。
    // 所以这里按优先级依次尝试真正出现在菜单栏里的组。
    const char* candidates[] = {
        kWindowUtilsMenuGroup,     // 窗口 > 实用程序  （推荐，和官方示例一致）
        kHelpMenuGroup             // 帮助菜单
    };

    for (const char* parent : candidates) {
        if (SGAddPanelMenuItem(parent) == kNoErr && gMenuPanel) {
            SGLog("menu installed: \"群组面板\" under \"%s\"", parent);
            return kNoErr;
        }
    }

    SGLog("!! menu install FAILED on every candidate group");
    return kNoErr;   // 菜单装不上不让整个插件失效，但日志里会留下记录
}

//------------------------------ 通知器 --------------------------------------
// 面板要跟三件事同步：
//   1) AI 切深浅色（kAIUIBrightnessChangedNotifier）→ 重画面板
//   2) AI 启动完成（kAIApplicationStartedNotifier）→ 按上次的样子打开面板
//      （SDK 文档说这个通知就是给“恢复插件窗口位置和可见性”用的；
//        在 startup 阶段建面板太早，AI 的 UI 还没准备好）
//   3) AI 退出（kAIApplicationShutdownNotifier）→ 存状态 + 销毁面板
void SGRegisterNotifiers()
{
    SGEnsureOptionalSuites();

    if (!sAINotifier || !gPluginRef) {
        SGLog("notifier: suite or pluginRef missing (suite=%p ref=%p)",
              (void*)sAINotifier, (void*)gPluginRef);
        return;
    }

    ASErr e1 = sAINotifier->AddNotifier(gPluginRef, "LanYaSmartGroup.Brightness",
                                        kAIUIBrightnessChangedNotifier, &gNotifyBrightness);
    if (e1 != kNoErr) SGLog("notifier: brightness add failed (err %d)", (int)e1);

    ASErr e3 = sAINotifier->AddNotifier(gPluginRef, "LanYaSmartGroup.AppStarted",
                                        kAIApplicationStartedNotifier, &gNotifyAppStarted);
    if (e3 != kNoErr) SGLog("notifier: app-started add failed (err %d)", (int)e3);

    ASErr e2 = sAINotifier->AddNotifier(gPluginRef, "LanYaSmartGroup.Shutdown",
                                        kAIApplicationShutdownNotifier, &gNotifyShutdown);
    if (e2 != kNoErr) SGLog("notifier: shutdown add failed (err %d)", (int)e2);
}

ASErr SGHandleNotify(AINotifierMessage* message)
{
    if (!message || !message->type) return kNoErr;

    if (std::strcmp(message->type, kAIUIBrightnessChangedNotifier) == 0) {
        SGLog("notifier: UI brightness changed -> repaint panel");
        SGPanelRefresh();
        return kNoErr;
    }

    if (std::strcmp(message->type, kAIApplicationStartedNotifier) == 0) {
        SGLog("notifier: application started -> restore panel");
        SGPanelOnAppStarted();
        return kNoErr;
    }

    if (std::strcmp(message->type, kAIApplicationShutdownNotifier) == 0) {
        SGLog("notifier: application shutdown -> save state + destroy panel");
        SGPanelDestroy();
        return kNoErr;
    }

    return kNoErr;
}

//------------------------------ 启动 / 关闭 ---------------------------------
ASErr SGStartup(SPInterfaceMessage* message)
{
    if (!message) {
        SGLog("startup: message is null");
        return kNoErr;
    }

    gPluginRef = message->d.self;
    SGLog("==== startup: %s %s ====", SG_PLUGIN_NAME, SG_PLUGIN_VERSION);

    if (!message->d.basic) {
        SGLog("startup: message->d.basic is null -> cannot acquire suites");
        return kNoErr;
    }

    ASErr err = SGAcquireSuites(message->d.basic);
    if (err != kNoErr) {
        SGLog("startup: SGAcquireSuites failed (err %d)", (int)err);
        return err;
    }

    SGLog("suites: art=%p artSet=%p menu=%p undo=%p doc=%p path=%p pathStyle=%p layer=%p",
          (void*)sAIArt, (void*)sAIArtSet, (void*)sAIMenu, (void*)sAIUndo,
          (void*)sAIDocument, (void*)sAIPath, (void*)sAIPathStyle, (void*)sAILayer);

    SGOptionsLoad();
    SGLog("options: tol=%.3f unit=%d report=%d guides=%d merge=%d",
          gOptions.tolerance, gOptions.unit, (int)gOptions.showReport,
          (int)gOptions.includeGuides, gOptions.mergeLayers);

    // 面板上次的开关/位置（真正建面板要等 kAIApplicationStartedNotifier）
    SGPanelLoadPrefs();

    // 菜单装不上也继续跑（日志里能看到），但不要再释放套件 ——
    // v1.0 在这里释放了套件，菜单若是失败，后续命令就全成了空指针空转。
    SGAddMenus();
    SGRegisterNotifiers();

    // 先把面板对象登记进 AI（这一步不显示、不建内容区）：
    // 面板必须在 AI 恢复工作区之前就存在，AI 才有可能把它放回上次的面板组。
    // 真正的“打开 + 还原尺寸/位置”在 kAIApplicationStartedNotifier 里做。
    SGPanelCreateFrame();
    return kNoErr;
}

void SGShutdown()
{
    SGLog("==== shutdown ====");
    SGPanelDestroy();          // 面板必须在套件释放之前销毁
    gMenuPanel      = nullptr;
    gPluginRef      = nullptr;
    SGReleaseSuites();
}

//------------------------------ 菜单分发 ------------------------------------
// 现在只有一个菜单项（群组面板），其余命令都从面板上走。
ASErr SGHandleMenu(AIMenuMessage* message)
{
    if (!message) return kNoErr;

    if (message->menuItem && message->menuItem == gMenuPanel) {
        SGLog("menu click: panel toggle");
        SGPanelToggle();
        return kNoErr;
    }

    SGLog("menu click: unknown item, ignore");
    return kNoErr;   // 不是自己的菜单项
}

} // namespace

//----------------------------------------------------------------------------
// 插件入口
//----------------------------------------------------------------------------
// 入口签名必须和 SDK 的声明逐字一致（Plugin.hpp:52）
//     extern "C" ASAPI ASErr PluginMain(char* caller, char* selector, void* message);
// 这里不加 __declspec(dllexport)：声明里没有，加了 MSVC 会报 C2375（不同的链接）。
// 导出由链接器的 /EXPORT:PluginMain 完成（vcxproj 里同名配置）。
extern "C" ASErr ASAPI PluginMain(char* caller,
                                  char* selector,
                                  void* message)
{
    if (!caller || !selector) return kNoErr;

    try {
        if (std::strcmp(caller, kSPInterfaceCaller) == 0) {
            if (std::strcmp(selector, kSPInterfaceStartupSelector) == 0)
                return SGStartup(reinterpret_cast<SPInterfaceMessage*>(message));

            if (std::strcmp(selector, kSPInterfaceShutdownSelector) == 0) {
                SGShutdown();
                return kNoErr;
            }
        } else if (std::strcmp(caller, kCallerAIMenu) == 0) {
            if (std::strcmp(selector, kSelectorAIGoMenuItem) == 0)
                return SGHandleMenu(reinterpret_cast<AIMenuMessage*>(message));
        } else if (std::strcmp(caller, kCallerAINotify) == 0) {
            if (std::strcmp(selector, kSelectorAINotify) == 0)
                return SGHandleNotify(reinterpret_cast<AINotifierMessage*>(message));
        }
    } catch (...) {
        // Illustrator 不希望插件把异常抛回宿主。
        // 但静默吞掉异常会变成“点了没反应”，所以至少留一行日志。
        SGLog("!! exception escaped PluginMain (caller=%s selector=%s)", caller, selector);
    }

    return kNoErr;
}

//----------------------------------------------------------------------------
// DLL 入口：只为了拿到 HINSTANCE（对话框资源要用）
//----------------------------------------------------------------------------
BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID /*reserved*/)
{
    if (reason == DLL_PROCESS_ATTACH) {
        gInstance = reinterpret_cast<HINSTANCE>(hModule);
        ::DisableThreadLibraryCalls(hModule);
    }
    return TRUE;
}
