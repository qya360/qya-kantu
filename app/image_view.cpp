#include "app/image_view.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include "render/image.h"

namespace app {

namespace {
constexpr ui::Color kCanvas = ui::Color::rgba(16, 18, 22, 255);
constexpr float kMinZoom = 0.02f;
constexpr float kMaxZoom = 16.0f;
}

ImageView::ImageView()
{
    setFocusable(true);
    setCursor(ui::CursorShape::Arrow);
}

bool ImageView::loadFile(const std::wstring& path)
{
    std::shared_ptr<const ui::Image> image = ui::Image::fromFile(path);
    if (!image || !image->valid()) {
        return false;
    }
    path_ = path;
    source_ = image;
    display_ = image;
    rotation_ = 0;
    flipH_ = false;
    flipV_ = false;
    fit_ = true;
    zoom_ = 1.0f;
    offsetX_ = 0.0f;
    offsetY_ = 0.0f;
    pressed_ = false;
    dragging_ = false;
    dragMoved_ = false;
    invalidate();
    notifyChanged();
    return true;
}

void ImageView::clearImage()
{
    source_.reset();
    display_.reset();
    path_.clear();
    rotation_ = 0;
    flipH_ = false;
    flipV_ = false;
    fit_ = true;
    zoom_ = 1.0f;
    offsetX_ = 0.0f;
    offsetY_ = 0.0f;
    pressed_ = false;
    dragging_ = false;
    dragMoved_ = false;
    invalidate();
    notifyChanged();
}

bool ImageView::hasImage() const { return display_ != nullptr && display_->valid(); }

void ImageView::notifyChanged()
{
    if (onChanged) {
        onChanged();
    }
}

void ImageView::setFitToWindow()
{
    if (!hasImage()) {
        return;
    }
    fit_ = true;
    offsetX_ = 0.0f;
    offsetY_ = 0.0f;
    invalidate();
    notifyChanged();
}

void ImageView::setActualSize()
{
    if (!hasImage()) {
        return;
    }
    fit_ = false;
    zoom_ = 1.0f;
    offsetX_ = 0.0f;
    offsetY_ = 0.0f;
    invalidate();
    notifyChanged();
}

void ImageView::setZoomLevel(float scale)
{
    if (!hasImage()) {
        return;
    }
    const float clamped = std::clamp(scale, kMinZoom, kMaxZoom);
    if (!fit_ && std::fabs(zoom_ - clamped) < 0.0001f && offsetX_ == 0.0f && offsetY_ == 0.0f) {
        return;
    }
    fit_ = false;
    zoom_ = clamped;
    offsetX_ = 0.0f;
    offsetY_ = 0.0f;
    invalidate();
    notifyChanged();
}

void ImageView::toggleFitActual()
{
    if (fit_) {
        setActualSize();
    } else {
        setFitToWindow();
    }
}

void ImageView::resetPan()
{
    offsetX_ = 0.0f;
    offsetY_ = 0.0f;
    invalidate();
}

void ImageView::clampOffset()
{
    if (!hasImage() || fit_) {
        offsetX_ = 0.0f;
        offsetY_ = 0.0f;
        return;
    }
    const float scale = effectiveScale();
    const float drawW = imageWidth() * scale;
    const float drawH = imageHeight() * scale;
    const float limitX = std::max(0.0f, (drawW - width()) * 0.5f) + 64.0f;
    const float limitY = std::max(0.0f, (drawH - height()) * 0.5f) + 64.0f;
    offsetX_ = std::clamp(offsetX_, -limitX, limitX);
    offsetY_ = std::clamp(offsetY_, -limitY, limitY);
}

bool ImageView::canPan() const
{
    if (!hasImage() || fit_ || width() <= 0.0f || height() <= 0.0f) {
        return false;
    }
    const float scale = effectiveScale();
    return imageWidth() * scale > width() + 1.0f || imageHeight() * scale > height() + 1.0f;
}

void ImageView::zoomAt(float factor, ui::Point anchor)
{
    if (!hasImage() || factor <= 0.0f) {
        return;
    }
    if (imageWidth() <= 0.0f || imageHeight() <= 0.0f) {
        return;
    }
    const float oldScale = effectiveScale();
    const float newScale = std::clamp(oldScale * factor, kMinZoom, kMaxZoom);
    if (std::fabs(newScale - oldScale) < 0.0001f) {
        return;
    }
    if (anchor.x < 0.0f || anchor.y < 0.0f) {
        anchor = ui::Point{ width() * 0.5f, height() * 0.5f };
    }
    const float centerX = width() * 0.5f + offsetX_;
    const float centerY = height() * 0.5f + offsetY_;
    const float imageX = (anchor.x - centerX) / oldScale;
    const float imageY = (anchor.y - centerY) / oldScale;
    fit_ = false;
    zoom_ = newScale;
    offsetX_ = anchor.x - (width() * 0.5f + imageX * newScale);
    offsetY_ = anchor.y - (height() * 0.5f + imageY * newScale);
    clampOffset();
    invalidate();
    notifyChanged();
}

void ImageView::zoomStep(float factor)
{
    zoomAt(factor, ui::Point{ width() * 0.5f, height() * 0.5f });
}

std::shared_ptr<const ui::Image> ImageView::transform(const std::shared_ptr<const ui::Image>& image, int op) const
{
    if (!image || !image->valid()) {
        return image;
    }
    std::vector<unsigned char> src;
    int w = 0;
    int h = 0;
    if (!image->copyBgra(src, w, h) || w <= 0 || h <= 0) {
        return image;
    }
    const int outW = op == 0 ? h : w;
    const int outH = op == 0 ? w : h;
    std::vector<unsigned char> out(static_cast<std::size_t>(outW) * static_cast<std::size_t>(outH) * 4u);
    if (op == 0) {
        // 顺时针旋转 90°: (x, y) -> (h - 1 - y, x)
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const std::size_t si = (static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)) * 4u;
                const int dx = h - 1 - y;
                const int dy = x;
                const std::size_t di = (static_cast<std::size_t>(dy) * static_cast<std::size_t>(outW) + static_cast<std::size_t>(dx)) * 4u;
                std::memcpy(out.data() + di, src.data() + si, 4);
            }
        }
    } else if (op == 1) {
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const std::size_t si = (static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)) * 4u;
                const std::size_t di = (static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(w - 1 - x)) * 4u;
                std::memcpy(out.data() + di, src.data() + si, 4);
            }
        }
    } else {
        for (int y = 0; y < h; ++y) {
            const std::size_t srcRow = static_cast<std::size_t>(y) * static_cast<std::size_t>(w) * 4u;
            const std::size_t dstRow = static_cast<std::size_t>(h - 1 - y) * static_cast<std::size_t>(w) * 4u;
            std::memcpy(out.data() + dstRow, src.data() + srcRow, static_cast<std::size_t>(w) * 4u);
        }
    }
    return ui::Image::fromBgra(out.data(), outW, outH, false);
}

void ImageView::rotateClockwise()
{
    if (!hasImage()) {
        return;
    }
    auto next = transform(display_, 0);
    if (!next || !next->valid()) {
        return;
    }
    display_ = next;
    rotation_ = (rotation_ + 1) % 4;
    resetPan();
    invalidate();
    notifyChanged();
}

void ImageView::flipHorizontal()
{
    if (!hasImage()) {
        return;
    }
    auto next = transform(display_, 1);
    if (!next || !next->valid()) {
        return;
    }
    display_ = next;
    flipH_ = !flipH_;
    resetPan();
    invalidate();
    notifyChanged();
}

void ImageView::flipVertical()
{
    if (!hasImage()) {
        return;
    }
    auto next = transform(display_, 2);
    if (!next || !next->valid()) {
        return;
    }
    display_ = next;
    flipV_ = !flipV_;
    resetPan();
    invalidate();
    notifyChanged();
}

void ImageView::resetTransform()
{
    if (!source_ || !source_->valid()) {
        return;
    }
    display_ = source_;
    rotation_ = 0;
    flipH_ = false;
    flipV_ = false;
    resetPan();
    invalidate();
    notifyChanged();
}

float ImageView::imageWidth() const
{
    return (display_ && display_->valid()) ? static_cast<float>(display_->width()) : 0.0f;
}

float ImageView::imageHeight() const
{
    return (display_ && display_->valid()) ? static_cast<float>(display_->height()) : 0.0f;
}

float ImageView::effectiveScale() const
{
    if (!hasImage() || width() <= 0.0f || height() <= 0.0f) {
        return 1.0f;
    }
    if (fit_) {
        if (imageWidth() <= 0.0f || imageHeight() <= 0.0f) {
            return 1.0f;
        }
        return std::min(width() / imageWidth(), height() / imageHeight());
    }
    return zoom_;
}

ui::CursorShape ImageView::cursorAt(const ui::Point& point) const
{
    if (dragging_) {
        return ui::CursorShape::SizeAll;
    }
    if (cursorCallback) {
        return cursorCallback(point.x, point.y);
    }
    if (canPan()) {
        return ui::CursorShape::Hand;
    }
    return ui::CursorShape::Arrow;
}

void ImageView::onMouseDown(ui::Event& event)
{
    if (onActivity) {
        onActivity();
    }
    if (isModalOpen && isModalOpen()) {
        event.handled = false;
        return;
    }
    if (isOverlayPoint && isOverlayPoint(event.x, event.y)) {
        // Let the page handle its floating bars and title area.
        event.handled = false;
        return;
    }
    if (event.button == ui::MouseButton::Right) {
        return;
    }
    if (event.button == ui::MouseButton::Middle) {
        setFitToWindow();
        event.handled = true;
        return;
    }
    if (event.button != ui::MouseButton::Left) {
        event.handled = true;
        return;
    }
    pressed_ = true;
    dragMoved_ = false;
    pressStart_ = ui::Point{ event.x, event.y };
    if (hasImage() && canPan()) {
        dragging_ = true;
        dragOrigin_ = ui::Point{ offsetX_, offsetY_ };
    }
    event.handled = true;
}

void ImageView::onMouseMove(ui::Event& event)
{
    if (onActivity) {
        onActivity();
    }
    if (!pressed_) {
        return;
    }
    const float dx = event.x - pressStart_.x;
    const float dy = event.y - pressStart_.y;
    if (!dragMoved_ && (std::fabs(dx) > 3.0f || std::fabs(dy) > 3.0f)) {
        dragMoved_ = true;
    }
    if (!dragging_) {
        // Press-and-drag over a fit image must not become an accidental page turn.
        return;
    }
    if (dragMoved_) {
        offsetX_ = dragOrigin_.x + dx;
        offsetY_ = dragOrigin_.y + dy;
        clampOffset();
        invalidate();
    }
    event.handled = true;
}

void ImageView::onMouseUp(ui::Event& event)
{
    if (onActivity) {
        onActivity();
    }
    if (event.button != ui::MouseButton::Left) {
        return;
    }
    const bool wasPressed = pressed_;
    const bool wasDragging = dragging_;
    const bool moved = dragMoved_;
    pressed_ = false;
    dragging_ = false;
    dragMoved_ = false;
    if (wasDragging || wasPressed) {
        event.handled = true;
    }
    const bool inside = event.x >= 0.0f && event.y >= 0.0f && event.x <= width() && event.y <= height();
    const bool overlay = isOverlayPoint && isOverlayPoint(event.x, event.y);
    if (wasPressed && !moved && inside && !overlay && hasImage() && onHalfClick && width() > 0.0f) {
        onHalfClick(event.x >= width() * 0.5f);
    }
}

void ImageView::onWheel(ui::Event& event)
{
    if (onActivity) {
        onActivity();
    }
    if (!hasImage() || (isModalOpen && isModalOpen())) {
        return;
    }
    const float steps = static_cast<float>(event.wheelDelta) / 120.0f;
    if (std::fabs(steps) < 0.001f) {
        return;
    }
    zoomAt(std::pow(1.12f, steps), ui::Point{ event.x, event.y });
    event.handled = true;
}

void ImageView::onDoubleClick(ui::Event& event)
{
    if (onActivity) {
        onActivity();
    }
    if (isModalOpen && isModalOpen()) {
        event.handled = false;
        return;
    }
    // The canvas double-click intentionally does not toggle fullscreen: half-canvas
    // single clicks turn pages with zero delay, and fullscreen stays on F / F11.
    event.handled = true;
}

void ImageView::paintSelf(ui::Painter& painter)
{
    const ui::Rect area{ 0.0f, 0.0f, width(), height() };
    painter.save();
    painter.clipRect(area);
    painter.fillRoundRect(area, 8.0f, kCanvas);
    if (!hasImage()) {
        painter.restore();
        return;
    }
    const float iw = imageWidth();
    const float ih = imageHeight();
    if (iw <= 0.0f || ih <= 0.0f) {
        painter.restore();
        return;
    }
    const float scale = std::max(0.001f, effectiveScale());
    const float drawW = iw * scale;
    const float drawH = ih * scale;
    const ui::Rect dest{ (width() - drawW) * 0.5f + offsetX_, (height() - drawH) * 0.5f + offsetY_, drawW, drawH };
    const ui::Rect source{ 0.0f, 0.0f, iw, ih };
    painter.drawImageRegion(display_, source, dest, scale < 1.8f);
    painter.restore();
}

} // namespace app