#include "app/kantu_host.h"

#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>

#include <algorithm>
#include <cmath>
#include <string>

#include "app/image_view.h"
#include "qya/ui/ui.h"
#include "render/image.h"

namespace app {

class KantuPage : public ui::Page {
public:
    KantuPage()
    {
        title_ = add<ui::Label>(L"青芽看图", ui::Label::TextType::Title);
        openButton_ = add<ui::Button>(L"打开图片", ui::Button::Kind::Primary);
        zoomOutButton_ = add<ui::Button>(L"缩小", ui::Button::Kind::Ghost);
        zoomResetButton_ = add<ui::Button>(L"适应", ui::Button::Kind::Ghost);
        zoomInButton_ = add<ui::Button>(L"放大", ui::Button::Kind::Ghost);
        editButton_ = add<ui::Button>(L"用图片编辑打开", ui::Button::Kind::Ghost);
        status_ = add<ui::Label>(L"未打开图片", ui::Label::TextType::Caption);
        view_ = add<ImageView>();

        setLayout(std::make_unique<LayoutImpl>(this));
        openButton_->setOnClicked([this] { chooseImage(); });
        zoomOutButton_->setOnClicked([this] { view_->zoomBy(1.0f / 1.25f); });
        zoomResetButton_->setOnClicked([this] { view_->resetZoom(); });
        zoomInButton_->setOnClicked([this] { view_->zoomBy(1.25f); });
        editButton_->setOnClicked([this] { launchEditor(); });
    }

    bool openPath(const std::wstring& path)
    {
        std::shared_ptr<const ui::Image> image = ui::Image::fromFile(path);
        if (!image || !image->valid()) {
            status_->setText(L"无法打开图片：" + fileNameOf(path));
            return false;
        }
        currentPath_ = path;
        view_->setImage(image);
        view_->resetZoom();
        status_->setText(fileNameOf(path) + L"  ·  " + std::to_wstring(image->width()) + L" × " +
                         std::to_wstring(image->height()));
        return true;
    }

private:
    class LayoutImpl : public ui::Layout {
    public:
        explicit LayoutImpl(KantuPage* page) : page_(page) {}
        void apply(ui::Widget& host) const override
        {
            const float w = host.width();
            const float h = host.height();
            page_->title_->setBounds(ui::Rect{ 20.0f, 14.0f, 140.0f, 32.0f });
            page_->openButton_->setBounds(ui::Rect{ 170.0f, 14.0f, 92.0f, 32.0f });
            page_->zoomOutButton_->setBounds(ui::Rect{ 274.0f, 14.0f, 60.0f, 32.0f });
            page_->zoomResetButton_->setBounds(ui::Rect{ 340.0f, 14.0f, 60.0f, 32.0f });
            page_->zoomInButton_->setBounds(ui::Rect{ 406.0f, 14.0f, 60.0f, 32.0f });
            page_->editButton_->setBounds(ui::Rect{ w - 148.0f, 14.0f, 128.0f, 32.0f });
            page_->view_->setBounds(ui::Rect{ 12.0f, 56.0f, w - 24.0f, h - 90.0f });
            page_->status_->setBounds(ui::Rect{ 20.0f, h - 28.0f, w - 40.0f, 22.0f });
        }
        ui::Size measure(const ui::Widget& host) const override { return ui::Size{ host.width(), host.height() }; }

    private:
        KantuPage* page_ = nullptr;
    };

    static std::wstring fileNameOf(const std::wstring& path)
    {
        const std::size_t slash = path.find_last_of(L"\\/");
        return slash == std::wstring::npos ? path : path.substr(slash + 1);
    }

    void chooseImage()
    {
        wchar_t buffer[MAX_PATH] = {};
        OPENFILENAMEW dialog{};
        dialog.lStructSize = sizeof(dialog);
        dialog.hwndOwner = GetActiveWindow();
        dialog.lpstrFilter =
            L"图片文件 (*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.webp)\0*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.webp\0所有文件\0*.*\0";
        dialog.lpstrFile = buffer;
        dialog.nMaxFile = MAX_PATH;
        dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
        if (GetOpenFileNameW(&dialog)) {
            openPath(buffer);
        }
    }

    void launchEditor()
    {
        if (currentPath_.empty()) {
            status_->setText(L"请先打开一张图片");
            return;
        }
        wchar_t modulePath[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, modulePath, MAX_PATH);
        std::wstring baseDir(modulePath);
        const std::size_t slash = baseDir.find_last_of(L"\\/");
        baseDir = slash == std::wstring::npos ? std::wstring() : baseDir.substr(0, slash + 1);
        std::wstring editorPath = baseDir + L"QYaEditor.exe";
        if (GetFileAttributesW(editorPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
            std::wstring root(baseDir);
            if (!root.empty()) {
                root.pop_back();
            }
            const std::size_t parentSlash = root.find_last_of(L"\\/");
            if (parentSlash != std::wstring::npos) {
                const std::wstring sibling = root.substr(0, parentSlash + 1) + L"editor\\QYaEditor.exe";
                if (GetFileAttributesW(sibling.c_str()) != INVALID_FILE_ATTRIBUTES) {
                    editorPath = sibling;
                }
            }
        }
        if (GetFileAttributesW(editorPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
            status_->setText(L"未安装青芽图片编辑");
            return;
        }
        std::wstring args = L"\"" + currentPath_ + L"\"";
        ShellExecuteW(nullptr, L"open", editorPath.c_str(), args.c_str(), nullptr, SW_SHOWNORMAL);
    }

    ui::Label* title_ = nullptr;
    ui::Button* openButton_ = nullptr;
    ui::Button* zoomOutButton_ = nullptr;
    ui::Button* zoomResetButton_ = nullptr;
    ui::Button* zoomInButton_ = nullptr;
    ui::Button* editButton_ = nullptr;
    ui::Label* status_ = nullptr;
    ImageView* view_ = nullptr;
    std::wstring currentPath_;
};


KantuHost::KantuHost() = default;
KantuHost::~KantuHost() { shutdown(); }

bool KantuHost::start(const std::wstring& initialPath)
{
    page_ = std::make_unique<KantuPage>();

    const ui::theme::Tokens& t = ui::theme::tokens();
    ui::platform::WindowDesc desc;
    desc.width = 980.0f;
    desc.height = 680.0f;
    desc.margin = t.windowMargin;
    desc.topMost = false;
    desc.toolWindow = true;
    desc.draggable = true;
    desc.snapToWorkArea = true;
    desc.quitOnDestroy = true;
    desc.title = L"青芽看图";

    window_ = std::make_unique<ui::ext::GlassWindowHost>(desc);
    window_->usePageGlass(true);
    window_->setRoot(page_.get());
    if (!window_->create()) {
        window_.reset();
        page_.reset();
        return false;
    }

    RECT workArea{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
    const float scale = window_->dpiScale();
    const float physicalW = (desc.width + desc.margin * 2.0f) * scale;
    const float physicalH = (desc.height + desc.margin * 2.0f) * scale;
    const float left = static_cast<float>(workArea.left);
    const float top = static_cast<float>(workArea.top);
    const float workW = static_cast<float>(workArea.right - workArea.left);
    const float workH = static_cast<float>(workArea.bottom - workArea.top);
    window_->moveTo(left + std::max(0.0f, (workW - physicalW) * 0.5f),
                    top + std::max(0.0f, (workH - physicalH) * 0.5f));
    window_->show();
    if (!initialPath.empty()) {
        page_->openPath(initialPath);
    }
    return true;
}

void KantuHost::shutdown()
{
    window_.reset();
    page_.reset();
}

} // namespace app