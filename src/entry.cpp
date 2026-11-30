#include "core/entry.h"
#include "designer_app.h"

int core::entry()
{
    static DesignerApp application;
    WindowInfo window_info;
    window_info.windowName = "Character Designer";
    window_info.windowSize = IVec2{960, 720};
    const Bool initialized = application.Initialize(window_info);
    if (initialized)
    {
        application.Update();
    }

    application.Destroy();
    return initialized ? 0 : 1;
}
