#include <windows.h>
#include <shellapi.h>

#include <string>

#include "app/kantu_host.h"
#include "qya/ui/ui.h"

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    std::wstring initialPath;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv != nullptr) {
        if (argc >= 2) {
            initialPath = argv[1];
        }
        LocalFree(argv);
    }

    ui::platform::GdiplusSession session;
    if (!session.ok()) {
        return 1;
    }

    app::KantuHost host;
    if (!host.start(initialPath)) {
        return 2;
    }

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    host.shutdown();
    return 0;
}