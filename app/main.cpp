#include <windows.h>
#include <shellapi.h>

#include <string>
#include <vector>

#include "app/kantu_host.h"
#include "qya/ui/ui.h"

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    std::vector<std::wstring> initialPaths;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv != nullptr) {
        for (int i = 1; i < argc; ++i) {
            if (argv[i] != nullptr && argv[i][0] != L'\0') {
                initialPaths.emplace_back(argv[i]);
            }
        }
        LocalFree(argv);
    }

    ui::platform::GdiplusSession session;
    if (!session.ok()) {
        return 1;
    }

    app::KantuHost host;
    if (!host.start(initialPaths)) {
        return 2;
    }

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
        host.pumpCleanup();
    }
    host.shutdown();
    return 0;
}