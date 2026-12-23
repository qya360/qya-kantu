#pragma once

#include <memory>

#include "qya/ui/ui.h"

namespace app {

// 看图画布：按比例适应窗口，支持缩放。
class ImageView : public ui::Widget {
public:
    void setImage(std::shared_ptr<const ui::Image> image);
    bool hasImage() const;
    void zoomBy(float factor);
    void resetZoom();

protected:
    void paintSelf(ui::Painter& painter) override;

private:
    std::shared_ptr<const ui::Image> image_;
    float zoom_ = 1.0f;
};

} // namespace app