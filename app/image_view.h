#pragma once

#include <functional>
#include <memory>
#include <string>

#include "qya/ui/ui.h"

namespace app {

// 看图画布：画布优先，支持适应/1:1、以鼠标为中心缩放、拖拽平移、旋转与翻转。
class ImageView : public ui::Widget {
public:
    ImageView();

    bool loadFile(const std::wstring& path);
    void clearImage();
    bool hasImage() const;

    void setFitToWindow();
    void setActualSize();
    void setZoomLevel(float scale);
    void toggleFitActual();
    bool fitToWindow() const { return fit_; }
    void zoomAt(float factor, ui::Point anchor);
    void zoomStep(float factor);
    void rotateClockwise();
    void flipHorizontal();
    void flipVertical();
    void resetTransform();
    void resetPan();

    float effectiveScale() const;
    float rotationDegrees() const { return static_cast<float>(rotation_ * 90); }
    bool flippedH() const { return flipH_; }
    bool flippedV() const { return flipV_; }
    const std::wstring& path() const { return path_; }
    std::shared_ptr<const ui::Image> displayImage() const { return display_; }

    std::function<void()> onChanged;
    std::function<void(bool rightHalf)> onHalfClick;
    std::function<void()> onActivity;
    std::function<bool(float, float)> isOverlayPoint;
    std::function<bool()> isModalOpen;
    std::function<ui::CursorShape(float, float)> cursorCallback;
    bool canPan() const;

    void onMouseDown(ui::Event& event) override;
    void onMouseMove(ui::Event& event) override;
    void onMouseUp(ui::Event& event) override;
    void onWheel(ui::Event& event) override;
    void onDoubleClick(ui::Event& event) override;
    ui::CursorShape cursorAt(const ui::Point&) const override;

protected:
    void paintSelf(ui::Painter& painter) override;

private:
    float imageWidth() const;
    float imageHeight() const;
    void clampOffset();
    std::shared_ptr<const ui::Image> transform(const std::shared_ptr<const ui::Image>& image, int op) const;
    void notifyChanged();

    std::shared_ptr<const ui::Image> source_;
    std::shared_ptr<const ui::Image> display_;
    std::wstring path_;
    bool fit_ = true;
    float zoom_ = 1.0f; // effective scale when fit_ is false
    float offsetX_ = 0.0f;
    float offsetY_ = 0.0f;
    int rotation_ = 0; // 0..3, clockwise quarter turns
    bool flipH_ = false;
    bool flipV_ = false;
    bool pressed_ = false;
    bool dragging_ = false;
    bool dragMoved_ = false;
    ui::Point pressStart_{};
    ui::Point dragOrigin_{};
};

} // namespace app