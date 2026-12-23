#pragma once

#include <memory>
#include <string>

#include "qya/ui/ui.h"

namespace app {

class KantuPage;

// 独立看图产品外壳：打开图片、缩放与适应显示。
class KantuHost {
public:
    KantuHost();
    ~KantuHost();

    KantuHost(const KantuHost&) = delete;
    KantuHost& operator=(const KantuHost&) = delete;

    bool start(const std::wstring& initialPath);
    void shutdown();

private:
    std::unique_ptr<ui::ext::GlassWindowHost> window_;
    std::unique_ptr<KantuPage> page_;
};

} // namespace app