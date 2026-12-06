//----------------------------------------------------------------------------
// PiPL.r -- PiPL 资源定义（Rez 语法）
//
// 只有在你想用 SDK 自带的 Rez 工具时才需要这个文件；
// 默认构建走 tools/make_pipl.py 生成的 build/PiPL.res，二者等价。
//
// 用 Rez 编译：
//   Rez -i "<SDK>\source" -o build\PiPL.rsc res\PiPL.r
// 然后把生成的 .rsc/.res 加入链接器附加依赖项即可。
//----------------------------------------------------------------------------
#include "SPPiPL.r"

resource 'PiPL' (16000)
{
    {
        Kind            { AIPlugin },
        Name            { "AI Smart Group" },
        Version         { 2 },
        CodeWin64X86    { "PluginMain" },
    }
};
