#pragma once

#include <memory>
#include <string>
#include <vector>

#include "qya/ui/ui.h"

namespace app {

class KantuPage;
struct ViewerWindow;

// 独立看图产品外壳：多窗口查看、画布交互与文件关联入口。
class KantuHost {
public:
    KantuHost();
    ~KantuHost();

    KantuHost(const KantuHost&) = delete;
    KantuHost& operator=(const KantuHost&) = delete;

    bool start(const std::vector<std::wstring>& initialPaths);
    void shutdown();
    // Removes windows that have already been destroyed; safe to call from the message loop.
    void pumpCleanup();

private:
    ViewerWindow* createWindow(const std::wstring& path, int cascadeIndex);
    void openNewWindows(const std::vector<std::wstring>& paths);
    void closeAllWindows();
    void onWindowClosed(ViewerWindow* window);
    void toggleMaximize(ViewerWindow* window);
    void toggleFullscreen(ViewerWindow* window);
    void minimizeWindow(ViewerWindow* window);

    std::vector<std::unique_ptr<ViewerWindow>> windows_;
};

} // namespace app