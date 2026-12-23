#include "app/image_view.h"

#include <algorithm>

#include "render/image.h"

namespace app {

void ImageView::setImage(std::shared_ptr<const ui::Image> image)
{
    image_ = std::move(image);
    invalidate();
}

bool ImageView::hasImage() const { return image_ != nullptr && image_->valid(); }

void ImageView::zoomBy(float factor)
{
    zoom_ = std::clamp(zoom_ * factor, 0.1f, 8.0f);
    invalidate();
}

void ImageView::resetZoom()
{
    zoom_ = 1.0f;
    invalidate();
}

void ImageView::paintSelf(ui::Painter& painter)
{
    const ui::Rect area{ 0.0f, 0.0f, width(), height() };
    painter.fillRect(area, ui::Color::rgba(16, 18, 22, 255));
    if (!image_ || !image_->valid()) {
        painter.drawText(L"打开一张图片开始查看", ui::Rect{ 24.0f, 0.0f, width() - 48.0f, height() },
                         ui::Color::rgba(150, 156, 168, 255), 15.0f);
        return;
    }
    const float iw = static_cast<float>(image_->width());
    const float ih = static_cast<float>(image_->height());
    if (iw <= 0.0f || ih <= 0.0f) {
        return;
    }
    const float fit = std::min(width() / iw, height() / ih);
    const float scale = std::max(0.01f, fit * zoom_);
    const float drawW = iw * scale;
    const float drawH = ih * scale;
    const ui::Rect dest{ (width() - drawW) * 0.5f, (height() - drawH) * 0.5f, drawW, drawH };
    painter.drawImage(image_, dest);
}

} // namespace app