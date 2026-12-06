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
#include "Commands.h"

#ifndef ASAPI
#define ASAPI
#endif

//------------------------------ 全局对象 -----------------------------------
SPPluginRef      gPluginRef      = nullptr;
HINSTANCE        gInstance       = nullptr;

AIMenuItemHandle gMenuSmartGroup = nullptr;
AIMenuItemHandle gMenuRepeat     = nullptr;
AIMenuItemHandle gMenuPreview    = nullptr;
AIMenuItemHandle gMenuAbout      = nullptr;

SGOptions        gOptions;

namespace {

// 往指定菜单组里塞一个菜单项
ASErr SGAddOneItem(const char* groupName, const char* utf8Text,
                   AIMenuItemOption options, AIMenuItemHandle* out)
{
    if (!sAIMenu) return kNoErr;

    AIPlatformAddMenuItemDataUS data;
    data.groupName = groupName;
    data.itemText  = SGText(utf8Text);
    return sAIMenu->AddMenuItem(gPluginRef, nullptr, &data, options, out);
}

ASErr SGAddMenuItems(const char* groupName)
{
    ASErr err = SGAddOneItem(groupName, "智能群组…", kMenuItemNoOptions, &gMenuSmartGroup);
    if (err != kNoErr) return err;

    err = SGAddOneItem(groupName, "按上次容差再群组", kMenuItemNoOptions, &gMenuRepeat);
    if (err != kNoErr) return err;

    AIMenuItemHandle sep = nullptr;
    SGAddOneItem(groupName, "", kMenuItemIsSeparator, &sep);

    err = SGAddOneItem(groupName, "预览容差框…", kMenuItemNoOptions, &gMenuPreview);
    if (err != kNoErr) return err;

    err = SGAddOneItem(groupName, "关于 智能群组", kMenuItemNoOptions, &gMenuAbout);
    return err;
}

// 安装 “智能群组” 子菜单
ASErr SGAddMenus()
{
    if (!sAIMenu) return kNoErr;

    // 目标位置：窗口 > 实用程序（Window > Utilities）
    // 如果你的 AI 版本语言包里组名不同，改这里的常量即可，
    // 也可以换成 kAboutMenuGroup（帮助 > 关于插件）等已知组名。
#ifdef kOtherPalettesMenuGroup
    const char* parentGroup = kOtherPalettesMenuGroup;
#else
    const char* parentGroup = "Window Utilities";
#endif

    AIPlatformAddMenuItemDataUS data;
    data.groupName = parentGroup;
    data.itemText  = SGText(SG_MENU_GROUP_TITLE);

    AIMenuItemHandle root = nullptr;
    ASErr err = sAIMenu->AddMenuItem(gPluginRef, nullptr, &data,
                                    kMenuItemNoOptions, &root);
    if (err != kNoErr) {
        // 找不到父组名时，退化为自建顶层菜单组，保证功能可用
        data.groupName = SG_MENU_GROUP_NAME;
        err = sAIMenu->AddMenuItem(gPluginRef, nullptr, &data,
                                   kMenuItemNoOptions, &root);
        if (err != kNoErr) return err;
        return SGAddMenuItems(SG_MENU_GROUP_NAME);
    }

    AIMenuGroup group = nullptr;
    err = sAIMenu->AddMenuGroupAsSubMenu(SG_MENU_GROUP_NAME, kMenuGroupNoOptions,
                                         root, &group);
    if (err != kNoErr) return err;

    return SGAddMenuItems(SG_MENU_GROUP_NAME);
}

//------------------------------ 启动 / 关闭 ---------------------------------
ASErr SGStartup(SPInterfaceMessage* message)
{
    if (!message) return kNoErr;

    gPluginRef = message->d.self;

    ASErr err = SGAcquireSuites(message->d.basic);
    if (err != kNoErr) return err;

    SGOptionsLoad();

    err = SGAddMenus();
    if (err != kNoErr) {
        // 菜单装不上不值得让整个插件失效，退一步继续跑
        SGReleaseSuites();
        return kNoErr;
    }

    return kNoErr;
}

void SGShutdown()
{
    gMenuSmartGroup = nullptr;
    gMenuRepeat     = nullptr;
    gMenuPreview    = nullptr;
    gMenuAbout      = nullptr;
    gPluginRef      = nullptr;
    SGReleaseSuites();
}

//------------------------------ 菜单分发 ------------------------------------
ASErr SGHandleMenu(AIMenuMessage* message)
{
    if (!message) return kNoErr;

    const AIMenuItemHandle item = message->menuItem;

    if (item && item == gMenuSmartGroup) return SGCmdSmartGroup(true);
    if (item && item == gMenuRepeat)     return SGCmdSmartGroup(false);
    if (item && item == gMenuPreview)    return SGCmdPreviewBoxes();
    if (item && item == gMenuAbout)      return SGCmdAbout();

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
        }
    } catch (...) {
        // Illustrator 不希望插件把异常抛回宿主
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
