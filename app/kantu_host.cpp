#include "app/kantu_host.h"

#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <cwctype>
#include <iomanip>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "app/image_view.h"
#include "qya/ui/ui.h"
#include "render/font_cache.h"
#include "render/image.h"
#include "../../qya-common/win/default_image_assoc.h"

namespace app {

namespace {

constexpr float kTopHeight = 44.0f;
constexpr float kBottomHeight = 46.0f;
constexpr float kViewerWidth = 1040.0f;
constexpr float kViewerHeight = 700.0f;
constexpr UINT_PTR kViewerTimerId = 41;
constexpr std::uint64_t kChromeIdleMs = 2000;
constexpr float kFadeInSeconds = 0.09f;
constexpr float kFadeOutSeconds = 0.17f;
constexpr float kSideZoneWidth = 40.0f;

constexpr const wchar_t* kIconApp =
    L"M4 5.5a1.5 1.5 0 0 1 1.5-1.5h13A1.5 1.5 0 0 1 20 5.5v13a1.5 1.5 0 0 1-1.5 1.5h-13A1.5 1.5 0 0 1 4 18.5z "
    L"M4 16l4.5-4.5 4 4 3-3L20 16 M9 9.2a1.2 1.2 0 1 0 0-2.4 1.2 1.2 0 0 0 0 2.4z";
constexpr const wchar_t* kIconFit =
    L"M5 6h14v12H5z M8 9l2.8 2.8 M10.8 9.2V11.8H8.2 M16 15l-2.8-2.8 M13.2 14.8V12.2H15.8";
constexpr const wchar_t* kIconRotate = L"M19.5 12a7.5 7.5 0 1 1-2.2-5.3 M19.5 4.5v4.8h-4.8";
constexpr const wchar_t* kIconFullscreen = L"M4 9V4h5 M15 4h5v5 M20 15v5h-5 M9 20H4v-5";
constexpr const wchar_t* kIconExitFullscreen = L"M9 4v5H4 M20 9h-5V4 M15 20v-5h5 M4 15h5v5";
constexpr const wchar_t* kIconMinimize = L"M5 12H19";
constexpr const wchar_t* kIconMaximize = L"M5.5 5.5h13v13h-13z";
constexpr const wchar_t* kIconRestore = L"M8 8h11v11H8z M5 16V5h11";
constexpr const wchar_t* kIconClose = L"M6 6l12 12 M18 6L6 18";
constexpr const wchar_t* kIconTrash =
    L"M5.5 7.5h13 M9.5 7.5V5.5h5v2 M7 7.5l.8 10.2A1.8 1.8 0 0 0 9.6 19.5h4.8a1.8 1.8 0 0 0 1.8-1.8L17 7.5 "
    L"M10.2 10.8v5.4 M13.8 10.8v5.4";
constexpr const wchar_t* kIconInfo = L"M12 4a8 8 0 1 0 0 16 8 8 0 1 0 0-16z M12 11v5 M12 7.5v1.2";

ui::Color alphaWhite(std::uint8_t alpha) { return ui::Color::rgba(255, 255, 255, alpha); }

ui::Color fadeColor(ui::Color color, float alpha)
{
    const float clamped = std::clamp(alpha, 0.0f, 1.0f);
    return color.withAlpha(static_cast<std::uint8_t>(std::lround(static_cast<float>(color.a) * clamped)));
}

std::wstring toLower(std::wstring value)
{
    for (wchar_t& ch : value) {
        ch = static_cast<wchar_t>(std::towlower(ch));
    }
    return value;
}

std::wstring fileNameOf(const std::wstring& path)
{
    const std::size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

std::wstring folderOf(const std::wstring& path)
{
    const std::size_t slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) {
        return {};
    }
    if (slash == 2 && path.size() > 2 && path[1] == L':') {
        return path.substr(0, 3);
    }
    return path.substr(0, slash);
}

std::wstring normalizePath(const std::wstring& input)
{
    DWORD needed = GetFullPathNameW(input.c_str(), 0, nullptr, nullptr);
    if (needed == 0) {
        return input;
    }
    std::wstring out(needed, L'\0');
    DWORD written = GetFullPathNameW(input.c_str(), needed, out.data(), nullptr);
    if (written == 0 || written >= needed) {
        return input;
    }
    out.resize(written);
    return out;
}

bool isSupportedExtension(const std::wstring& path)
{
    const std::size_t dot = path.find_last_of(L'.');
    if (dot == std::wstring::npos) {
        return false;
    }
    const std::wstring ext = toLower(path.substr(dot));
    return ext == L".png" || ext == L".jpg" || ext == L".jpeg" || ext == L".bmp" || ext == L".gif" ||
           ext == L".webp" || ext == L".tif" || ext == L".tiff" || ext == L".ico";
}

std::atomic<bool> gDefaultAssocBusy{ false };
std::atomic<bool> gDefaultAssocPrompted{ false };

// Runs off the UI thread so opening an image never waits on registry or shell
// association work. Windows 10 writes UserChoice directly; Windows 11 falls
// back to the system Default Apps confirmation page once per process.
void ensureDefaultImageAssociationsAsync()
{
    if (gDefaultAssocBusy.exchange(true)) {
        return;
    }
    std::thread([]() {
        bool openedSystemSettings = false;
        const bool allowSystemPrompt = !gDefaultAssocPrompted.load();
        qya::assoc::EnsureDefaultImageAssociations(allowSystemPrompt, &openedSystemSettings);
        if (openedSystemSettings) {
            gDefaultAssocPrompted.store(true);
        }
        gDefaultAssocBusy.store(false);
    }).detach();
}

bool naturalLess(const std::wstring& a, const std::wstring& b)
{
    std::size_t i = 0;
    std::size_t j = 0;
    while (i < a.size() && j < b.size()) {
        const wchar_t ca = a[i];
        const wchar_t cb = b[j];
        if (std::iswdigit(ca) && std::iswdigit(cb)) {
            std::size_t si = i;
            std::size_t sj = j;
            while (si < a.size() && std::iswdigit(a[si])) ++si;
            while (sj < b.size() && std::iswdigit(b[sj])) ++sj;
            std::size_t zi = i;
            std::size_t zj = j;
            while (zi + 1 < si && a[zi] == L'0') ++zi;
            while (zj + 1 < sj && b[zj] == L'0') ++zj;
            const std::size_t la = si - zi;
            const std::size_t lb = sj - zj;
            if (la != lb) {
                return la < lb;
            }
            for (std::size_t k = 0; k < la; ++k) {
                if (a[zi + k] != b[zj + k]) {
                    return a[zi + k] < b[zj + k];
                }
            }
            i = si;
            j = sj;
            continue;
        }
        const wchar_t la = static_cast<wchar_t>(std::towlower(ca));
        const wchar_t lb = static_cast<wchar_t>(std::towlower(cb));
        if (la != lb) {
            return la < lb;
        }
        ++i;
        ++j;
    }
    return a.size() < b.size();
}

std::vector<std::wstring> listImagesInFolder(const std::wstring& folder)
{
    std::vector<std::wstring> files;
    if (folder.empty()) {
        return files;
    }
    std::wstring pattern = folder;
    if (!pattern.empty() && pattern.back() != L'\\' && pattern.back() != L'/') {
        pattern.push_back(L'\\');
    }
    pattern += L"*";
    WIN32_FIND_DATAW data{};
    HANDLE find = FindFirstFileW(pattern.c_str(), &data);
    if (find == INVALID_HANDLE_VALUE) {
        return files;
    }
    do {
        if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            continue;
        }
        const std::wstring name(data.cFileName);
        if (!isSupportedExtension(name)) {
            continue;
        }
        std::wstring full = folder;
        if (!full.empty() && full.back() != L'\\' && full.back() != L'/') {
            full.push_back(L'\\');
        }
        full += name;
        files.push_back(std::move(full));
    } while (FindNextFileW(find, &data));
    FindClose(find);
    std::sort(files.begin(), files.end(), [](const std::wstring& a, const std::wstring& b) {
        return naturalLess(fileNameOf(a), fileNameOf(b));
    });
    return files;
}

std::wstring formatCompactBytes(std::uint64_t bytes)
{
    std::wostringstream stream;
    if (bytes >= 1024ull * 1024ull * 1024ull) {
        const double value = static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0);
        stream << std::fixed << std::setprecision(value >= 10.0 ? 0 : 1) << value << L" GB";
    } else if (bytes >= 1024ull * 1024ull) {
        const double value = static_cast<double>(bytes) / (1024.0 * 1024.0);
        stream << std::fixed << std::setprecision(value >= 10.0 ? 0 : 1) << value << L" MB";
    } else if (bytes >= 1024ull) {
        stream << static_cast<std::uint64_t>((bytes + 512ull) / 1024ull) << L" KB";
    } else {
        stream << bytes << L" B";
    }
    return stream.str();
}

std::wstring formatBytes(std::uint64_t bytes)
{
    std::wostringstream stream;
    if (bytes >= 1024ull * 1024ull * 1024ull) {
        stream << std::fixed << std::setprecision(1) << (static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0)) << L" GB";
    } else if (bytes >= 1024ull * 1024ull) {
        const double value = static_cast<double>(bytes) / (1024.0 * 1024.0);
        stream << std::fixed << std::setprecision(value >= 10.0 ? 0 : 1) << value << L" MB";
    } else if (bytes >= 1024ull) {
        stream << static_cast<std::uint64_t>((bytes + 512ull) / 1024ull) << L" KB";
    } else {
        stream << bytes << L" B";
    }
    return stream.str();
}

std::wstring formatFileTime(const FILETIME& ft)
{
    FILETIME local{};
    SYSTEMTIME st{};
    if (!FileTimeToLocalFileTime(&ft, &local) || !FileTimeToSystemTime(&local, &st)) {
        return L"—";
    }
    wchar_t buffer[64] = {};
    swprintf_s(buffer, L"%04u-%02u-%02u %02u:%02u", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
    return buffer;
}

struct FileMeta {
    std::uint64_t size = 0;
    std::wstring modified = L"—";
    std::wstring format = L"—";
};

FileMeta readFileMeta(const std::wstring& path)
{
    FileMeta meta;
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) {
        ULARGE_INTEGER li{};
        li.LowPart = data.nFileSizeLow;
        li.HighPart = data.nFileSizeHigh;
        meta.size = li.QuadPart;
        meta.modified = formatFileTime(data.ftLastWriteTime);
    }
    const std::size_t dot = path.find_last_of(L'.');
    if (dot != std::wstring::npos) {
        meta.format = toLower(path.substr(dot + 1));
        for (wchar_t& ch : meta.format) {
            ch = static_cast<wchar_t>(std::towupper(ch));
        }
    }
    return meta;
}

std::wstring fitWithEllipsis(const std::wstring& family, float fontSize, bool bold, const std::wstring& text,
                             float maxWidth)
{
    if (maxWidth <= 2.0f || text.empty()) {
        return {};
    }
    if (ui::render::measureText(family, fontSize, bold, text).width <= maxWidth) {
        return text;
    }
    const std::wstring ellipsis = L"…";
    const std::size_t dot = text.find_last_of(L'.');
    std::wstring stem = dot == std::wstring::npos ? text : text.substr(0, dot);
    std::wstring ext = dot == std::wstring::npos ? std::wstring() : text.substr(dot);
    if (ui::render::measureText(family, fontSize, bold, ellipsis + ext).width > maxWidth) {
        ext.clear();
        stem = text;
    }
    std::size_t lo = 0;
    std::size_t hi = stem.size();
    while (lo < hi) {
        const std::size_t mid = (lo + hi + 1) / 2;
        const std::wstring candidate = stem.substr(0, mid) + ellipsis + ext;
        if (ui::render::measureText(family, fontSize, bold, candidate).width <= maxWidth) {
            lo = mid;
        } else {
            hi = mid - 1;
        }
    }
    if (lo == 0 && !ext.empty()) {
        return fitWithEllipsis(family, fontSize, bold, stem + ext, maxWidth);
    }
    return stem.substr(0, lo) + ellipsis + ext;
}

bool copyTextToClipboard(const std::wstring& text)
{
    if (!OpenClipboard(nullptr)) {
        return false;
    }
    EmptyClipboard();
    const std::size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (mem == nullptr) {
        CloseClipboard();
        return false;
    }
    void* target = GlobalLock(mem);
    if (target == nullptr) {
        GlobalFree(mem);
        CloseClipboard();
        return false;
    }
    std::memcpy(target, text.c_str(), bytes);
    GlobalUnlock(mem);
    if (SetClipboardData(CF_UNICODETEXT, mem) == nullptr) {
        GlobalFree(mem);
        CloseClipboard();
        return false;
    }
    CloseClipboard();
    return true;
}

bool copyImageToClipboard(const std::shared_ptr<const ui::Image>& image)
{
    if (!image || !image->valid()) {
        return false;
    }
    std::vector<unsigned char> pixels;
    int w = 0;
    int h = 0;
    if (!image->copyBgra(pixels, w, h) || w <= 0 || h <= 0) {
        return false;
    }
    BITMAPINFOHEADER header{};
    header.biSize = sizeof(BITMAPINFOHEADER);
    header.biWidth = w;
    header.biHeight = h; // positive: bottom-up DIB for maximum compatibility
    header.biPlanes = 1;
    header.biBitCount = 32;
    header.biCompression = BI_RGB;
    header.biSizeImage = static_cast<DWORD>(w) * static_cast<DWORD>(h) * 4u;
    const std::size_t total = sizeof(BITMAPINFOHEADER) + static_cast<std::size_t>(header.biSizeImage);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, total);
    if (mem == nullptr) {
        return false;
    }
    auto* dst = static_cast<unsigned char*>(GlobalLock(mem));
    if (dst == nullptr) {
        GlobalFree(mem);
        return false;
    }
    std::memcpy(dst, &header, sizeof(header));
    unsigned char* dib = dst + sizeof(header);
    const std::size_t row = static_cast<std::size_t>(w) * 4u;
    for (int y = 0; y < h; ++y) {
        const unsigned char* src = pixels.data() + static_cast<std::size_t>(h - 1 - y) * row;
        std::memcpy(dib + static_cast<std::size_t>(y) * row, src, row);
    }
    GlobalUnlock(mem);
    if (!OpenClipboard(nullptr)) {
        GlobalFree(mem);
        return false;
    }
    EmptyClipboard();
    if (SetClipboardData(CF_DIB, mem) == nullptr) {
        GlobalFree(mem);
        CloseClipboard();
        return false;
    }
    CloseClipboard();
    return true;
}

bool moveToRecycleBin(const std::wstring& path)
{
    std::wstring from = path;
    from.push_back(L'\0');
    from.push_back(L'\0');
    SHFILEOPSTRUCTW op{};
    op.wFunc = FO_DELETE;
    op.pFrom = from.c_str();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
    const int rc = SHFileOperationW(&op);
    return rc == 0 && !op.fAnyOperationsAborted;
}

std::vector<std::wstring> pickImages(HWND owner)
{
    std::vector<std::wstring> result;
    std::vector<wchar_t> buffer(65536, L'\0');
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = owner;
    dialog.lpstrFilter =
        L"图片文件 (*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.webp;*.tif;*.tiff;*.ico)\0"
        L"*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.webp;*.tif;*.tiff;*.ico\0所有文件\0*.*\0";
    dialog.lpstrFile = buffer.data();
    dialog.nMaxFile = static_cast<DWORD>(buffer.size());
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_ALLOWMULTISELECT | OFN_EXPLORER;
    if (!GetOpenFileNameW(&dialog)) {
        return result;
    }
    const wchar_t* cursor = buffer.data();
    std::wstring first(cursor);
    cursor += first.size() + 1;
    if (*cursor == L'\0') {
        result.push_back(first);
        return result;
    }
    std::wstring dir = first;
    while (*cursor != L'\0') {
        std::wstring name(cursor);
        cursor += name.size() + 1;
        std::wstring full = dir;
        if (!full.empty() && full.back() != L'\\' && full.back() != L'/') {
            full.push_back(L'\\');
        }
        full += name;
        result.push_back(std::move(full));
    }
    return result;
}

std::wstring pickFolder(HWND owner)
{
    std::wstring result;
    BROWSEINFOW browse{};
    browse.hwndOwner = owner;
    browse.lpszTitle = L"选择包含图片的文件夹";
    browse.ulFlags = BIF_RETURNONLYFSDIRS;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&browse);
    if (pidl != nullptr) {
        wchar_t path[MAX_PATH] = {};
        if (SHGetPathFromIDListW(pidl, path)) {
            result = path;
        }
        CoTaskMemFree(pidl);
    }
    return result;
}

bool revealInExplorer(const std::wstring& path)
{
    if (path.empty()) {
        return false;
    }
    PIDLIST_ABSOLUTE pidl = ILCreateFromPathW(path.c_str());
    if (pidl != nullptr) {
        const HRESULT hr = SHOpenFolderAndSelectItems(pidl, 0, nullptr, 0);
        ILFree(pidl);
        if (SUCCEEDED(hr)) {
            return true;
        }
    }
    const std::wstring folder = folderOf(path);
    if (folder.empty()) {
        return false;
    }
    return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) > 32;
}

void launchEditorFor(const std::wstring& currentPath)
{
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
        return;
    }
    std::wstring args = L"\"" + currentPath + L"\"";
    ShellExecuteW(nullptr, L"open", editorPath.c_str(), args.c_str(), nullptr, SW_SHOWNORMAL);
}

} // namespace

struct ViewerActions {
    std::function<void()> close;
    std::function<void()> minimize;
    std::function<void()> toggleMaximize;
    std::function<void()> toggleFullscreen;
    std::function<bool()> isFullscreen;
    std::function<bool()> isMaximized;
    std::function<void(const std::vector<std::wstring>&)> openNew;
    std::function<void()> exitApp;
    std::function<void(const std::wstring&, const ui::Rect&, float)> showTitleTip;
    std::function<void()> hideTitleTip;
};

class KantuPage : public ui::Page {
public:
    KantuPage()
    {
        setFocusable(true);
        view_ = add<ImageView>();
        view_->setFocusable(true);
        menu_ = add<ui::ContextMenu>();
        menu_->setOnSelect([this](const std::wstring& key) { handleMenu(key); });
        view_->onChanged = [this] {
            hoverButton_ = ButtonId::None;
            tooltipVisible_ = false;
            hideTitleTip();
            invalidate();
        };
        view_->onHalfClick = [this](bool rightHalf) {
            if (rightHalf) {
                nextImage();
            } else {
                prevImage();
            }
        };
        view_->onActivity = [this] { noteActivity(); };
        view_->isOverlayPoint = [this](float x, float y) {
            return isOverlayPoint(x, y + view_->bounds().y);
        };
        view_->isModalOpen = [this] { return infoVisible_; };
        view_->cursorCallback = [this](float x, float y) {
            return cursorForPoint(ui::Point{ x, y + view_->bounds().y });
        };
        lastActivityMs_ = GetTickCount64();
        lastTickMs_ = lastActivityMs_;
        setLayout(std::make_unique<LayoutImpl>(this));
    }

    void setActions(ViewerActions actions) { actions_ = std::move(actions); }

    void focusKeyboard() { setFocus(this); }

    void notifyFullscreenChanged()
    {
        hideTitleTip();
        topBarShown_ = false;
        hoverButton_ = ButtonId::None;
        pressedButton_ = ButtonId::None;
        tooltipVisible_ = false;
        titleHover_ = false;
        titlePressed_ = false;
        pointerOverChrome_ = false;
        lastActivityMs_ = GetTickCount64();
        applyLayout();
        invalidate();
    }

    void onTimer()
    {
        const std::uint64_t now = GetTickCount64();
        if (lastTickMs_ == 0) {
            lastTickMs_ = now;
        }
        const float dt = std::min(0.1f, static_cast<float>(now - lastTickMs_) / 1000.0f);
        lastTickMs_ = now;
        bool dirty = false;

        if (!toastText_.empty() && now >= toastUntil_) {
            toastText_.clear();
            dirty = true;
        }

        if (menuKind_ != MenuKind::None && menu_ != nullptr && !menu_->isOpen()) {
            menuKind_ = MenuKind::None;
            lastActivityMs_ = now;
            dirty = true;
        }

        if (hoverButton_ != ButtonId::None && !tooltipVisible_ && now - hoverSince_ >= 500 &&
            hoverButton_ == hitButtonAt(mouseX_, mouseY_)) {
            tooltipVisible_ = true;
            dirty = true;
        }

        if (titleHover_ && !titleTipShown_ && now - titleHoverSince_ >= 400) {
            const TitleInfo info = titleInfo();
            if (info.hasImage && info.textRect.contains(ui::Point{ mouseX_, mouseY_ })) {
                ui::Page::ScreenAnchor anchor{};
                if (locateOnScreen(info.textRect, anchor) && actions_.showTitleTip) {
                    actions_.showTitleTip(currentPath_, anchor.rect, anchor.scale);
                    titleTipShown_ = true;
                }
            } else {
                titleHover_ = false;
                dirty = true;
            }
        }

        if (pointerOverChrome_ && mouseX_ >= 0.0f && mouseY_ >= 0.0f) {
            pointerOverChrome_ = isPointerOverChrome(mouseX_, mouseY_);
        }
        const bool keepChrome = pointerOverChrome_ || menuKind_ != MenuKind::None || infoVisible_;
        const bool target = keepChrome || now - lastActivityMs_ < kChromeIdleMs;
        if (target) {
            if (chromeAlpha_ < 1.0f) {
                chromeAlpha_ = std::min(1.0f, chromeAlpha_ + dt / kFadeInSeconds);
                dirty = true;
            }
        } else if (chromeAlpha_ > 0.0f) {
            chromeAlpha_ = std::max(0.0f, chromeAlpha_ - dt / kFadeOutSeconds);
            dirty = true;
        }

        if (fullscreen() && topBarShown_ && menuKind_ != MenuKind::File &&
            now - lastActivityMs_ >= kChromeIdleMs) {
            topBarShown_ = false;
            if (hoverButton_ == ButtonId::Minimize || hoverButton_ == ButtonId::Maximize ||
                hoverButton_ == ButtonId::Close) {
                hoverButton_ = ButtonId::None;
                tooltipVisible_ = false;
            }
            dirty = true;
        }

        if (dirty) {
            invalidate();
        }
    }

    bool loadPath(const std::wstring& inputPath)
    {
        const std::wstring full = normalizePath(inputPath);
        if (!isSupportedExtension(full)) {
            showToast(L"不支持的文件格式");
            return false;
        }
        if (GetFileAttributesW(full.c_str()) == INVALID_FILE_ATTRIBUTES) {
            showToast(L"无法打开图片：" + fileNameOf(full));
            return false;
        }
        const std::wstring folder = folderOf(full);
        std::vector<std::wstring> files = listImagesInFolder(folder);
        int index = -1;
        const std::wstring fullLower = toLower(full);
        for (std::size_t i = 0; i < files.size(); ++i) {
            if (toLower(files[i]) == fullLower) {
                index = static_cast<int>(i);
                break;
            }
        }
        if (index < 0) {
            files.push_back(full);
            std::sort(files.begin(), files.end(), [](const std::wstring& a, const std::wstring& b) {
                return naturalLess(fileNameOf(a), fileNameOf(b));
            });
            for (std::size_t i = 0; i < files.size(); ++i) {
                if (toLower(files[i]) == fullLower) {
                    index = static_cast<int>(i);
                    break;
                }
            }
        }
        if (!view_->loadFile(full)) {
            showToast(L"无法打开图片：" + fileNameOf(full));
            return false;
        }
        currentPath_ = full;
        currentMeta_ = readFileMeta(full);
        folderFiles_ = std::move(files);
        index_ = index;
        infoVisible_ = false;
        resetHoverState();
        noteActivity();
        invalidate();
        ensureDefaultImageAssociationsAsync();
        return true;
    }

    void handleDroppedFiles(const std::vector<std::wstring>& rawPaths)
    {
        std::vector<std::wstring> paths;
        for (const std::wstring& raw : rawPaths) {
            const DWORD attrs = GetFileAttributesW(raw.c_str());
            if (attrs == INVALID_FILE_ATTRIBUTES) {
                continue;
            }
            if ((attrs & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                auto inside = listImagesInFolder(normalizePath(raw));
                paths.insert(paths.end(), inside.begin(), inside.end());
            } else if (isSupportedExtension(raw)) {
                paths.push_back(normalizePath(raw));
            }
        }
        if (paths.empty()) {
            showToast(L"请拖入支持的图片文件");
            return;
        }
        if (!loadPath(paths.front())) {
            return;
        }
        if (paths.size() > 1 && actions_.openNew) {
            actions_.openNew(std::vector<std::wstring>(paths.begin() + 1, paths.end()));
        }
    }

    void onMouseMove(ui::Event& event) override
    {
        noteActivity();
        mouseX_ = event.x;
        mouseY_ = event.y;
        const std::uint64_t now = GetTickCount64();
        bool dirty = false;

        if (fullscreen()) {
            if (event.y <= kTopHeight + 12.0f) {
                if (!topBarShown_) {
                    topBarShown_ = true;
                    dirty = true;
                }
            } else if (topBarShown_ && menuKind_ != MenuKind::File && event.y > kTopHeight + 24.0f) {
                topBarShown_ = false;
                if (hoverButton_ == ButtonId::Minimize || hoverButton_ == ButtonId::Maximize ||
                    hoverButton_ == ButtonId::Close) {
                    hoverButton_ = ButtonId::None;
                    tooltipVisible_ = false;
                }
                dirty = true;
            }
        }

        const ButtonId hit = hitButtonAt(event.x, event.y);
        if (hit != hoverButton_) {
            hoverButton_ = hit;
            hoverSince_ = now;
            tooltipVisible_ = false;
            if (pressedButton_ != hit) {
                pressedButton_ = ButtonId::None;
            }
            dirty = true;
        } else if (pressedButton_ != ButtonId::None && hit != pressedButton_) {
            pressedButton_ = ButtonId::None;
            dirty = true;
        }

        const TitleInfo info = titleInfo();
        const bool overTitle = info.hasImage && info.textRect.contains(ui::Point{ event.x, event.y });
        if (overTitle != titleHover_) {
            titleHover_ = overTitle;
            if (titleHover_) {
                titleHoverSince_ = now;
                titleTipShown_ = false;
            } else {
                hideTitleTip();
            }
            dirty = true;
        }
        if (titlePressed_ && !overTitle) {
            titlePressed_ = false;
            dirty = true;
        }

        const bool overChrome = isPointerOverChrome(event.x, event.y);
        if (overChrome != pointerOverChrome_) {
            pointerOverChrome_ = overChrome;
            dirty = true;
        }
        if (dirty) {
            invalidate();
        }
    }

    void onMouseLeave() override
    {
        hideTitleTip();
        titleHover_ = false;
        titlePressed_ = false;
        pointerOverChrome_ = false;
        mouseX_ = -1.0f;
        mouseY_ = -1.0f;
        if (hoverButton_ != ButtonId::None || tooltipVisible_ || pressedButton_ != ButtonId::None) {
            hoverButton_ = ButtonId::None;
            pressedButton_ = ButtonId::None;
            tooltipVisible_ = false;
            invalidate();
        }
    }

    void onMouseDown(ui::Event& event) override
    {
        const ui::Point p{ event.x, event.y };
        if (event.button == ui::MouseButton::Right) {
            if (showTopBar() && p.y < kTopHeight && (hitButtonAt(p.x, p.y) != ButtonId::None ||
                                                     titleInfo().textRect.contains(p))) {
                event.handled = true;
                return;
            }
            if (bottomBarInteractive() && bottomBarRect().contains(p)) {
                event.handled = true;
                return;
            }
            if (infoVisible_) {
                infoVisible_ = false;
                invalidate();
                event.handled = true;
                return;
            }
            if (!hasImage()) {
                event.handled = true;
                return;
            }
            showContextMenu(p);
            event.handled = true;
            return;
        }
        if (event.button != ui::MouseButton::Left) {
            return;
        }
        if (infoVisible_) {
            if (infoCloseRect().contains(p) || !infoRect().contains(p)) {
                infoVisible_ = false;
                invalidate();
            }
            event.handled = true;
            return;
        }

        const ButtonId hit = hitButtonAt(event.x, event.y);
        if (hit != ButtonId::None) {
            pressedButton_ = hit;
            hideTitleTip();
            event.handled = true;
            invalidate();
            return;
        }
        const TitleInfo info = titleInfo();
        if (info.hasImage && info.textRect.contains(p)) {
            titlePressed_ = true;
            hideTitleTip();
            event.handled = true;
            invalidate();
            return;
        }
        if (showTopBar() && p.y < kTopHeight) {
            // Empty title bar: leave unhandled so WindowHost drags the window.
            return;
        }
        if (bottomBarInteractive() && bottomBarRect().contains(p)) {
            event.handled = true;
            return;
        }
        if (!hasImage()) {
            event.handled = true;
            return;
        }
        event.handled = true;
    }

    void onClick(ui::Event& event) override
    {
        const ButtonId hit = hitButtonAt(event.x, event.y);
        if (pressedButton_ != ButtonId::None) {
            const ButtonId pressed = pressedButton_;
            pressedButton_ = ButtonId::None;
            if (hit == pressed) {
                activateButton(pressed);
            }
            event.handled = true;
            invalidate();
            return;
        }
        if (titlePressed_) {
            titlePressed_ = false;
            const TitleInfo info = titleInfo();
            if (info.hasImage && info.textRect.contains(ui::Point{ event.x, event.y }) &&
                hit == ButtonId::None) {
                showTitleMenu();
            }
            event.handled = true;
            invalidate();
            return;
        }
    }

    void onDoubleClick(ui::Event& event) override
    {
        const ui::Point p{ event.x, event.y };
        const TitleInfo info = titleInfo();
        if (showTopBar() && p.y < kTopHeight && hitButtonAt(p.x, p.y) == ButtonId::None &&
            !info.textRect.contains(p) && !fullscreen() && actions_.toggleMaximize) {
            actions_.toggleMaximize();
            event.handled = true;
        }
    }

    void onKeyDown(ui::Event& event) override
    {
        noteActivity();
        const unsigned key = event.key;
        bool handled = true;
        if (event.ctrl) {
            if (!event.shift && key == 'C') {
                copyImage();
            } else if (event.shift && key == 'C') {
                copyPath();
            } else if (!event.shift && key == 'O') {
                chooseImages();
            } else if (!event.shift && key == 'W') {
                if (actions_.close) actions_.close();
            } else if (key == '0') {
                view_->setFitToWindow();
            } else if (key == '1') {
                view_->setActualSize();
            } else if (key == VK_OEM_PLUS || key == VK_ADD) {
                view_->zoomStep(1.2f);
            } else if (key == VK_OEM_MINUS || key == VK_SUBTRACT) {
                view_->zoomStep(1.0f / 1.2f);
            } else {
                handled = false;
            }
        } else if (event.alt && key == VK_RETURN) {
            toggleInfo();
        } else {
            switch (key) {
            case VK_LEFT:
            case VK_UP:
                prevImage();
                break;
            case VK_RIGHT:
            case VK_DOWN:
                nextImage();
                break;
            case VK_OEM_PLUS:
            case VK_ADD:
                view_->zoomStep(1.2f);
                break;
            case VK_OEM_MINUS:
            case VK_SUBTRACT:
                view_->zoomStep(1.0f / 1.2f);
                break;
            case '0':
                view_->setFitToWindow();
                break;
            case '1':
                view_->setActualSize();
                break;
            case 'F':
            case VK_F11:
                if (actions_.toggleFullscreen) actions_.toggleFullscreen();
                break;
            case 'R':
                view_->rotateClockwise();
                break;
            case 'H':
                view_->flipHorizontal();
                break;
            case 'V':
                view_->flipVertical();
                break;
            case VK_DELETE:
                deleteCurrent();
                break;
            case 'I':
                toggleInfo();
                break;
            case VK_ESCAPE:
                if (infoVisible_) {
                    infoVisible_ = false;
                    invalidate();
                } else if (menuKind_ != MenuKind::None && menu_) {
                    menu_->close();
                } else if (fullscreen()) {
                    if (actions_.toggleFullscreen) actions_.toggleFullscreen();
                } else {
                    handled = false;
                }
                break;
            default:
                handled = false;
                break;
            }
        }
        event.handled = handled;
    }

    ui::CursorShape cursorForPoint(const ui::Point& point) const
    {
        if (infoVisible_) {
            return infoCloseRect().contains(point) ? ui::CursorShape::Hand : ui::CursorShape::Arrow;
        }
        if (hitButtonAt(point.x, point.y) != ButtonId::None) {
            return ui::CursorShape::Hand;
        }
        const TitleInfo info = titleInfo();
        if (info.hasImage && info.textRect.contains(point)) {
            return ui::CursorShape::Hand;
        }
        const float canvasTop = fullscreen() ? 0.0f : kTopHeight;
        const float canvasBottom = bottomBarInteractive() ? height() - kBottomHeight : height();
        if (hasImage() && folderFiles_.size() > 1 && point.y >= canvasTop && point.y < canvasBottom) {
            if (point.x <= kSideZoneWidth && index_ > 0) {
                return ui::CursorShape::Hand;
            }
            if (point.x >= width() - kSideZoneWidth && index_ + 1 < static_cast<int>(folderFiles_.size())) {
                return ui::CursorShape::Hand;
            }
        }
        // Only the image canvas is pannable. Blank bar areas keep the default arrow
        // so they can act as window drag handles instead of looking clickable.
        if (hasImage() && view_->canPan() && point.y >= canvasTop && point.y < canvasBottom) {
            return ui::CursorShape::Hand;
        }
        return ui::CursorShape::Arrow;
    }

    ui::CursorShape cursorAt(const ui::Point& point) const override { return cursorForPoint(point); }

protected:
    void paintOverlay(ui::Painter& painter) override
    {
        if (showTopBar()) {
            paintTopBar(painter);
        }
        if (chromeAlpha_ > 0.001f) {
            paintSideHints(painter, chromeAlpha_);
            paintBottomBar(painter, chromeAlpha_);
        }
        if (!hasImage()) {
            paintEmptyState(painter);
        }
        if (infoVisible_) {
            paintInfoCard(painter);
        }
        if (!toastText_.empty()) {
            paintToast(painter);
        }
        if (tooltipVisible_ && hoverButton_ != ButtonId::None) {
            paintTooltip(painter);
        }
    }

private:
    enum class ButtonId {
        None,
        File,
        Minimize,
        Maximize,
        Close,
        ZoomOut,
        ZoomIn,
        Percent,
        Fit,
        Rotate,
        Fullscreen,
        Info,
        Delete,
        More
    };

    enum class MenuKind { None, File, More, Context, Title, Zoom };

    struct HitRect {
        ButtonId id = ButtonId::None;
        ui::Rect rect{};
    };

    struct TopLayout {
        std::vector<HitRect> hits;
        ui::Rect fileRect{};
        float windowDivider = 0.0f;
        float rightBoundary = 0.0f;
        bool valid = false;
    };

    struct BottomLayout {
        std::vector<HitRect> hits;
        ui::Rect bar{};
        ui::Rect countRect{};
        ui::Rect percentRect{};
        float dividerCenter = 0.0f;
        float dividerRight = 0.0f;
        bool valid = false;
    };

    struct TitleInfo {
        bool hasImage = false;
        std::wstring name;
        std::wstring suffix;
        float nameWidth = 0.0f;
        float suffixWidth = 0.0f;
        ui::Rect textRect{};
    };

    class LayoutImpl : public ui::Layout {
    public:
        explicit LayoutImpl(KantuPage* page) : page_(page) {}
        void apply(ui::Widget& host) const override
        {
            const float w = host.width();
            const float h = host.height();
            const float top = page_->fullscreen() ? 0.0f : kTopHeight;
            page_->view_->setBounds(ui::Rect{ 0.0f, top, std::max(0.0f, w), std::max(0.0f, h - top) });
            page_->menu_->setBounds(ui::Rect{ 0.0f, 0.0f, std::max(0.0f, w), std::max(0.0f, h) });
        }
        ui::Size measure(const ui::Widget& host) const override { return ui::Size{ host.width(), host.height() }; }

    private:
        KantuPage* page_ = nullptr;
    };

    bool fullscreen() const { return actions_.isFullscreen ? actions_.isFullscreen() : false; }
    bool maximized() const { return actions_.isMaximized ? actions_.isMaximized() : false; }
    bool showTopBar() const { return !fullscreen() || topBarShown_; }
    bool hasImage() const { return view_ != nullptr && view_->hasImage() && !currentPath_.empty(); }
    bool bottomBarInteractive() const { return chromeAlpha_ > 0.02f; }

    void noteActivity() { lastActivityMs_ = GetTickCount64(); }

    void resetHoverState()
    {
        hoverButton_ = ButtonId::None;
        pressedButton_ = ButtonId::None;
        tooltipVisible_ = false;
        titleHover_ = false;
        titlePressed_ = false;
        hideTitleTip();
    }

    void hideTitleTip()
    {
        if (titleTipShown_) {
            if (actions_.hideTitleTip) {
                actions_.hideTitleTip();
            }
            titleTipShown_ = false;
        }
    }

    ui::Rect bottomBarRect() const { return ui::Rect{ 0.0f, height() - kBottomHeight, width(), kBottomHeight }; }

    TopLayout topLayout() const
    {
        TopLayout layout;
        const float w = width();
        if (w <= 0.0f) {
            return layout;
        }
        layout.valid = true;
        layout.fileRect = ui::Rect{ 8.0f, 6.0f, 44.0f, 32.0f };
        layout.hits.push_back(HitRect{ ButtonId::File, layout.fileRect });
        const float y = (kTopHeight - 32.0f) * 0.5f;
        float x = w - 8.0f;
        auto place = [&](ButtonId id, float bw) {
            x -= bw;
            layout.hits.push_back(HitRect{ id, ui::Rect{ x, y, bw, 32.0f } });
        };
        place(ButtonId::Close, 40.0f);
        place(ButtonId::Maximize, 40.0f);
        place(ButtonId::Minimize, 40.0f);
        layout.windowDivider = x - 7.0f;
        layout.rightBoundary = x - 18.0f;
        return layout;
    }

    BottomLayout bottomLayout() const
    {
        BottomLayout layout;
        const float w = width();
        const float h = height();
        if (w <= 0.0f || h <= 0.0f) {
            return layout;
        }
        layout.valid = true;
        layout.bar = ui::Rect{ 0.0f, h - kBottomHeight, w, kBottomHeight };
        const float by = layout.bar.y + (kBottomHeight - 32.0f) * 0.5f;
        layout.countRect = ui::Rect{ 18.0f, layout.bar.y, 88.0f, kBottomHeight };

        const float groupWidth = 34.0f + 48.0f + 34.0f + 17.0f + 34.0f + 34.0f + 34.0f;
        float x = (w - groupWidth) * 0.5f;
        auto place = [&](ButtonId id, float bw) {
            layout.hits.push_back(HitRect{ id, ui::Rect{ x, by, bw, 32.0f } });
            x += bw;
        };
        place(ButtonId::ZoomOut, 34.0f);
        layout.percentRect = ui::Rect{ x, by, 48.0f, 32.0f };
        layout.hits.push_back(HitRect{ ButtonId::Percent, layout.percentRect });
        x += 48.0f;
        place(ButtonId::ZoomIn, 34.0f);
        layout.dividerCenter = x + 8.0f;
        x += 17.0f;
        place(ButtonId::Fit, 34.0f);
        place(ButtonId::Rotate, 34.0f);
        place(ButtonId::Fullscreen, 34.0f);

        const float rightStart = w - 10.0f - 34.0f * 3.0f;
        layout.dividerRight = rightStart - 8.0f;
        x = rightStart;
        place(ButtonId::Info, 34.0f);
        place(ButtonId::Delete, 34.0f);
        place(ButtonId::More, 34.0f);
        return layout;
    }

    ui::Rect rectFor(ButtonId id) const
    {
        const TopLayout top = topLayout();
        for (const HitRect& hit : top.hits) {
            if (hit.id == id) {
                return hit.rect;
            }
        }
        const BottomLayout bottom = bottomLayout();
        for (const HitRect& hit : bottom.hits) {
            if (hit.id == id) {
                return hit.rect;
            }
        }
        return ui::Rect{};
    }

    bool buttonEnabled(ButtonId id) const
    {
        const bool has = hasImage();
        switch (id) {
        case ButtonId::None:
            return false;
        case ButtonId::File:
        case ButtonId::Minimize:
        case ButtonId::Maximize:
        case ButtonId::Close:
        case ButtonId::Fullscreen:
            return true;
        default:
            return has;
        }
    }

    ButtonId hitButtonAt(float x, float y) const
    {
        if (showTopBar() && y >= 0.0f && y < kTopHeight) {
            const TopLayout layout = topLayout();
            for (const HitRect& hit : layout.hits) {
                if (hit.rect.contains(ui::Point{ x, y })) {
                    return buttonEnabled(hit.id) ? hit.id : ButtonId::None;
                }
            }
        }
        if (bottomBarInteractive() && y >= height() - kBottomHeight && y <= height()) {
            const BottomLayout layout = bottomLayout();
            for (const HitRect& hit : layout.hits) {
                if (hit.rect.contains(ui::Point{ x, y })) {
                    return buttonEnabled(hit.id) ? hit.id : ButtonId::None;
                }
            }
        }
        return ButtonId::None;
    }

    bool isOverlayPoint(float x, float y) const
    {
        (void)x;
        if (showTopBar() && y >= 0.0f && y < kTopHeight) {
            return true;
        }
        if (bottomBarInteractive() && y >= height() - kBottomHeight) {
            return true;
        }
        return false;
    }

    bool isPointerOverChrome(float x, float y) const
    {
        if (!hasImage()) {
            return bottomBarInteractive() && bottomBarRect().contains(ui::Point{ x, y });
        }
        if (bottomBarInteractive() && bottomBarRect().contains(ui::Point{ x, y })) {
            return true;
        }
        const float canvasTop = fullscreen() ? 0.0f : kTopHeight;
        const float canvasBottom = height() - (bottomBarInteractive() ? kBottomHeight : 0.0f);
        if (y >= canvasTop && y <= canvasBottom && folderFiles_.size() > 1) {
            if (x <= kSideZoneWidth || x >= width() - kSideZoneWidth) {
                return true;
            }
        }
        if (menuKind_ != MenuKind::None || infoVisible_) {
            return true;
        }
        return false;
    }

    TitleInfo titleInfo() const
    {
        TitleInfo info;
        const ui::theme::Tokens& t = ui::theme::tokens();
        const TopLayout layout = topLayout();
        const float left = 98.0f;
        const float available = std::max(0.0f, layout.rightBoundary - left);
        info.hasImage = hasImage();
        if (!info.hasImage) {
            info.name = L"青芽看图";
            info.nameWidth = ui::render::measureText(t.fontFamily, 13.2f, true, info.name).width;
            info.textRect = ui::Rect{ left - 4.0f, 6.0f, info.nameWidth + 8.0f, 32.0f };
            return info;
        }
        const auto image = view_->displayImage();
        if (!image || !image->valid()) {
            info.hasImage = false;
            info.name = L"青芽看图";
            info.nameWidth = ui::render::measureText(t.fontFamily, 13.2f, true, info.name).width;
            info.textRect = ui::Rect{ left - 4.0f, 6.0f, info.nameWidth + 8.0f, 32.0f };
            return info;
        }
        info.suffix = L"  " + std::to_wstring(image->width()) + L"×" + std::to_wstring(image->height()) +
                      L"（" + formatCompactBytes(currentMeta_.size) + L"）";
        info.suffixWidth = ui::render::measureText(t.fontFamily, 12.0f, false, info.suffix).width;
        const float nameMax = std::max(36.0f, available - info.suffixWidth - 2.0f);
        info.name = fitWithEllipsis(t.fontFamily, 13.2f, true, fileNameOf(currentPath_), nameMax);
        info.nameWidth = ui::render::measureText(t.fontFamily, 13.2f, true, info.name).width;
        const float totalWidth = std::min(available, info.nameWidth + info.suffixWidth);
        info.textRect = ui::Rect{ left - 4.0f, 6.0f, totalWidth + 8.0f, 32.0f };
        return info;
    }

    ui::Rect infoRect() const
    {
        const float w = std::min(470.0f, std::max(280.0f, width() - 48.0f));
        const float h = 248.0f;
        const float top = fullscreen() ? 0.0f : kTopHeight;
        const float bottom = kBottomHeight;
        const float canvasH = height() - top - bottom;
        return ui::Rect{ (width() - w) * 0.5f, top + std::max(12.0f, (canvasH - h) * 0.5f), w, h };
    }

    ui::Rect infoCloseRect() const
    {
        const ui::Rect card = infoRect();
        return ui::Rect{ card.right() - 40.0f, card.y + 8.0f, 32.0f, 32.0f };
    }

    std::wstring tooltipFor(ButtonId id) const
    {
        switch (id) {
        case ButtonId::ZoomOut:
            return L"缩小  -";
        case ButtonId::ZoomIn:
            return L"放大  +";
        case ButtonId::Percent:
            return L"缩放比例，点击选择";
        case ButtonId::Fit:
            return view_->fitToWindow() ? L"实际大小  Ctrl+1" : L"适应窗口  Ctrl+0";
        case ButtonId::Rotate:
            return L"顺时针旋转  R";
        case ButtonId::Fullscreen:
            return fullscreen() ? L"退出全屏  F" : L"全屏  F";
        case ButtonId::Info:
            return L"图片信息  Alt+Enter";
        case ButtonId::Delete:
            return L"删除到回收站  Delete";
        case ButtonId::More:
            return L"更多";
        case ButtonId::Minimize:
            return L"最小化";
        case ButtonId::Maximize:
            return maximized() ? L"还原" : L"最大化";
        case ButtonId::Close:
            return L"关闭";
        default:
            return {};
        }
    }

    void showToast(std::wstring text, std::uint64_t durationMs = 2200)
    {
        toastText_ = std::move(text);
        toastUntil_ = GetTickCount64() + durationMs;
        invalidate();
    }

    void activateButton(ButtonId id)
    {
        switch (id) {
        case ButtonId::File:
            showFileMenu();
            break;
        case ButtonId::ZoomOut:
            view_->zoomStep(1.0f / 1.2f);
            break;
        case ButtonId::ZoomIn:
            view_->zoomStep(1.2f);
            break;
        case ButtonId::Percent:
            showZoomMenu();
            break;
        case ButtonId::Fit:
            view_->toggleFitActual();
            break;
        case ButtonId::Rotate:
            view_->rotateClockwise();
            break;
        case ButtonId::Fullscreen:
            if (actions_.toggleFullscreen) actions_.toggleFullscreen();
            break;
        case ButtonId::Info:
            toggleInfo();
            break;
        case ButtonId::Delete:
            deleteCurrent();
            break;
        case ButtonId::More:
            showMoreMenu();
            break;
        case ButtonId::Minimize:
            if (actions_.minimize) actions_.minimize();
            break;
        case ButtonId::Maximize:
            if (actions_.toggleMaximize) actions_.toggleMaximize();
            break;
        case ButtonId::Close:
            if (actions_.close) actions_.close();
            break;
        default:
            break;
        }
    }

    void prevImage()
    {
        if (index_ <= 0 || folderFiles_.empty()) {
            return;
        }
        switchTo(index_ - 1, -1);
    }

    void nextImage()
    {
        if (index_ < 0 || index_ + 1 >= static_cast<int>(folderFiles_.size())) {
            return;
        }
        switchTo(index_ + 1, 1);
    }

    void switchTo(int startIndex, int direction)
    {
        const int n = static_cast<int>(folderFiles_.size());
        if (n <= 0) {
            return;
        }
        int idx = std::clamp(startIndex, 0, n - 1);
        for (int attempt = 0; attempt < n; ++attempt) {
            const std::wstring path = folderFiles_[static_cast<std::size_t>(idx)];
            if (view_->loadFile(path)) {
                index_ = idx;
                currentPath_ = path;
                currentMeta_ = readFileMeta(path);
                infoVisible_ = false;
                resetHoverState();
                noteActivity();
                invalidate();
                return;
            }
            idx += direction >= 0 ? 1 : -1;
            if (idx < 0 || idx >= n) {
                break;
            }
        }
        showToast(L"当前文件夹中没有可打开的图片");
    }

    void deleteCurrent()
    {
        if (currentPath_.empty()) {
            return;
        }
        const std::wstring target = currentPath_;
        if (!moveToRecycleBin(target)) {
            showToast(L"无法删除：可能有软件正在占用");
            return;
        }
        if (index_ >= 0 && index_ < static_cast<int>(folderFiles_.size())) {
            folderFiles_.erase(folderFiles_.begin() + index_);
        } else {
            const std::wstring lower = toLower(target);
            folderFiles_.erase(
                std::remove_if(folderFiles_.begin(), folderFiles_.end(),
                               [&](const std::wstring& item) { return toLower(item) == lower; }),
                folderFiles_.end());
        }
        infoVisible_ = false;
        resetHoverState();
        if (folderFiles_.empty()) {
            currentPath_.clear();
            currentMeta_ = FileMeta{};
            index_ = -1;
            view_->clearImage();
            noteActivity();
            invalidate();
            showToast(L"已移入回收站");
            return;
        }
        const int n = static_cast<int>(folderFiles_.size());
        int next = std::min(index_, n - 1);
        if (next < 0) {
            next = 0;
        }
        const std::wstring path = folderFiles_[static_cast<std::size_t>(next)];
        if (view_->loadFile(path)) {
            currentPath_ = path;
            currentMeta_ = readFileMeta(path);
            index_ = next;
        } else {
            currentPath_.clear();
            currentMeta_ = FileMeta{};
            index_ = -1;
            view_->clearImage();
        }
        noteActivity();
        invalidate();
        showToast(L"已移入回收站");
    }

    void copyImage()
    {
        if (!view_->hasImage()) {
            return;
        }
        showToast(copyImageToClipboard(view_->displayImage()) ? L"已复制图片" : L"复制图片失败");
    }

    void copyPath()
    {
        if (currentPath_.empty()) {
            return;
        }
        showToast(copyTextToClipboard(currentPath_) ? L"已复制图片路径" : L"复制路径失败");
    }

    void copyFolder()
    {
        if (currentPath_.empty()) {
            return;
        }
        showToast(copyTextToClipboard(folderOf(currentPath_)) ? L"已复制目录" : L"复制目录失败");
    }

    void toggleInfo()
    {
        if (!view_->hasImage()) {
            return;
        }
        infoVisible_ = !infoVisible_;
        tooltipVisible_ = false;
        noteActivity();
        invalidate();
    }

    void openEditor()
    {
        if (currentPath_.empty()) {
            return;
        }
        launchEditorFor(currentPath_);
    }

    void revealCurrent()
    {
        if (currentPath_.empty()) {
            return;
        }
        if (!revealInExplorer(currentPath_)) {
            showToast(L"无法打开所在文件夹");
        }
    }

    void chooseFolder()
    {
        const HWND owner = GetActiveWindow();
        const std::wstring folder = pickFolder(owner);
        if (folder.empty()) {
            return;
        }
        const std::vector<std::wstring> files = listImagesInFolder(folder);
        if (files.empty()) {
            showToast(L"该文件夹中没有支持的图片");
            return;
        }
        loadPath(files.front());
    }

    std::vector<ui::CommandItem> buildFileMenuItems()
    {
        const bool has = hasImage();
        return {
            { L"打开图片…    Ctrl+O", L"file_open" },
            { L"打开文件夹…", L"file_folder" },
            { L"", L"", false, true },
            { L"打开所在文件夹", L"file_reveal", !has },
            { L"复制完整路径", L"file_copypath", !has },
            { L"", L"", false, true },
            { L"退出", L"file_exit" },
        };
    }

    std::vector<ui::CommandItem> buildMoreMenuItems()
    {
        std::vector<ui::CommandItem> items;
        const bool has = hasImage();
        if (!has) {
            return items;
        }
        if (view_->fitToWindow()) {
            items.push_back({ L"实际大小  Ctrl+1", L"actual" });
        } else {
            items.push_back({ L"适应窗口  Ctrl+0", L"fit" });
        }
        items.push_back({ L"顺时针旋转  R", L"rotate" });
        items.push_back({ L"水平翻转  H", L"flipH" });
        items.push_back({ L"垂直翻转  V", L"flipV" });
        items.push_back({ L"复制图片  Ctrl+C", L"copy" });
        items.push_back({ L"复制图片路径", L"copypath" });
        items.push_back({ L"用青芽图片编辑打开", L"edit" });
        items.push_back({ L"图片信息  Alt+Enter", L"info" });
        items.push_back({ L"删除到回收站  Delete", L"delete" });
        return items;
    }

    std::vector<ui::CommandItem> buildContextMenuItems()
    {
        std::vector<ui::CommandItem> items;
        const bool has = hasImage();
        if (!has) {
            items.push_back({ L"打开图片…    Ctrl+O", L"file_open" });
            items.push_back({ L"打开文件夹…", L"file_folder" });
            return items;
        }
        if (folderFiles_.size() > 1) {
            const bool canPrev = index_ > 0;
            const bool canNext = index_ + 1 < static_cast<int>(folderFiles_.size());
            items.push_back({ L"上一张", L"prev", !canPrev });
            items.push_back({ L"下一张", L"next", !canNext });
            items.push_back({ L"", L"", false, true });
        }
        if (view_->fitToWindow()) {
            items.push_back({ L"实际大小", L"actual" });
        } else {
            items.push_back({ L"适应窗口", L"fit" });
        }
        items.push_back({ L"顺时针旋转", L"rotate" });
        items.push_back({ L"水平翻转", L"flipH" });
        items.push_back({ L"垂直翻转", L"flipV" });
        items.push_back({ L"", L"", false, true });
        items.push_back({ L"复制图片", L"copy" });
        items.push_back({ L"复制图片路径", L"copypath" });
        items.push_back({ L"用青芽图片编辑打开", L"edit" });
        items.push_back({ L"图片信息", L"info" });
        items.push_back({ L"", L"", false, true });
        items.push_back({ L"删除到回收站", L"delete" });
        return items;
    }

    std::vector<ui::CommandItem> buildZoomMenuItems()
    {
        if (!hasImage()) {
            return {};
        }
        return {
            { L"适应窗口", L"zoom_fit" },
            { L"", L"", false, true },
            { L"30%", L"zoom_30" },
            { L"50%", L"zoom_50" },
            { L"80%", L"zoom_80" },
            { L"100%", L"zoom_100" },
            { L"120%", L"zoom_120" },
            { L"150%", L"zoom_150" },
            { L"200%", L"zoom_200" },
        };
    }

    std::vector<ui::CommandItem> buildTitleMenuItems()
    {
        if (!hasImage()) {
            return {};
        }
        return {
            { L"打开文件夹", L"title_reveal" },
            { L"复制目录", L"title_copyfolder" },
            { L"关闭", L"title_close" },
        };
    }

    void openMenu(MenuKind kind, std::vector<ui::CommandItem> items, ui::Point anchor)
    {
        if (items.empty() || menu_ == nullptr) {
            return;
        }
        hideTitleTip();
        tooltipVisible_ = false;
        menuKind_ = kind;
        lastActivityMs_ = GetTickCount64();
        menu_->setItems(std::move(items));
        if (!menu_->openAt(anchor)) {
            menuKind_ = MenuKind::None;
        }
        invalidate();
    }

    void showFileMenu()
    {
        const ui::Rect rect = topLayout().fileRect;
        openMenu(MenuKind::File, buildFileMenuItems(), ui::Point{ rect.x, rect.y + rect.height + 4.0f });
    }

    void showMoreMenu()
    {
        std::vector<ui::CommandItem> items = buildMoreMenuItems();
        ui::CommandList measure(items);
        const ui::Size menuSize = measure.preferredSize();
        const ui::Rect rect = rectFor(ButtonId::More);
        // Bottom bar menus open upward, aligned to the trigger and clear of the pointer,
        // so the pointer never lands on the last item when the popup appears.
        const float x = std::clamp(rect.right() - menuSize.width, 8.0f,
                                   std::max(8.0f, width() - menuSize.width - 8.0f));
        const float y = height() - kBottomHeight - menuSize.height;
        openMenu(MenuKind::More, std::move(items), ui::Point{ x, y });
    }

    void showZoomMenu()
    {
        std::vector<ui::CommandItem> items = buildZoomMenuItems();
        if (items.empty()) {
            return;
        }
        ui::CommandList measure(items);
        const ui::Size menuSize = measure.preferredSize();
        const ui::Rect rect = rectFor(ButtonId::Percent);
        const float x = std::clamp(rect.x + (rect.width - menuSize.width) * 0.5f, 8.0f,
                                   std::max(8.0f, width() - menuSize.width - 8.0f));
        const float y = height() - kBottomHeight - menuSize.height;
        openMenu(MenuKind::Zoom, std::move(items), ui::Point{ x, y });
    }

    void showContextMenu(ui::Point anchor)
    {
        std::vector<ui::CommandItem> items = buildContextMenuItems();
        if (items.empty()) {
            return;
        }
        ui::CommandList measure(items);
        const ui::Size menuSize = measure.preferredSize();
        const float x = std::clamp(anchor.x, 4.0f, std::max(4.0f, width() - menuSize.width - 4.0f));
        const float y = std::clamp(anchor.y, 4.0f, std::max(4.0f, height() - menuSize.height - 4.0f));
        openMenu(MenuKind::Context, std::move(items), ui::Point{ x, y });
    }

    void showTitleMenu()
    {
        const TitleInfo info = titleInfo();
        openMenu(MenuKind::Title, buildTitleMenuItems(), ui::Point{ info.textRect.x, info.textRect.bottom() + 4.0f });
    }

    void handleMenu(const std::wstring& key)
    {
        menuKind_ = MenuKind::None;
        lastActivityMs_ = GetTickCount64();
        if (key == L"file_open") {
            chooseImages();
        } else if (key == L"file_folder") {
            chooseFolder();
        } else if (key == L"file_reveal") {
            revealCurrent();
        } else if (key == L"file_copypath") {
            copyPath();
        } else if (key == L"file_exit") {
            if (actions_.exitApp) actions_.exitApp();
        } else if (key == L"title_reveal") {
            revealCurrent();
        } else if (key == L"title_copyfolder") {
            copyFolder();
        } else if (key == L"title_close") {
            if (actions_.close) actions_.close();
        } else if (key == L"prev") {
            prevImage();
        } else if (key == L"next") {
            nextImage();
        } else if (key == L"fit") {
            view_->setFitToWindow();
        } else if (key == L"actual") {
            view_->setActualSize();
        } else if (key == L"zoom_fit") {
            view_->setFitToWindow();
        } else if (key == L"zoom_actual") {
            view_->setActualSize();
        } else if (key == L"zoom_30") {
            view_->setZoomLevel(0.3f);
        } else if (key == L"zoom_50") {
            view_->setZoomLevel(0.5f);
        } else if (key == L"zoom_80") {
            view_->setZoomLevel(0.8f);
        } else if (key == L"zoom_100") {
            view_->setActualSize();
        } else if (key == L"zoom_120") {
            view_->setZoomLevel(1.2f);
        } else if (key == L"zoom_150") {
            view_->setZoomLevel(1.5f);
        } else if (key == L"zoom_200") {
            view_->setZoomLevel(2.0f);
        } else if (key == L"rotate") {
            view_->rotateClockwise();
        } else if (key == L"flipH") {
            view_->flipHorizontal();
        } else if (key == L"flipV") {
            view_->flipVertical();
        } else if (key == L"copy") {
            copyImage();
        } else if (key == L"copypath") {
            copyPath();
        } else if (key == L"edit") {
            openEditor();
        } else if (key == L"info") {
            infoVisible_ = true;
            invalidate();
        } else if (key == L"delete") {
            deleteCurrent();
        }
        invalidate();
    }

    void chooseImages()
    {
        const HWND owner = GetActiveWindow();
        std::vector<std::wstring> paths = pickImages(owner);
        if (paths.empty()) {
            return;
        }
        if (!loadPath(paths.front())) {
            return;
        }
        if (paths.size() > 1 && actions_.openNew) {
            actions_.openNew(std::vector<std::wstring>(paths.begin() + 1, paths.end()));
        }
    }

    void paintTopBar(ui::Painter& painter)
    {
        const ui::theme::Tokens& t = ui::theme::tokens();
        const float w = width();
        const TopLayout layout = topLayout();
        const bool fs = fullscreen();
        const ui::Color bar = ui::Color::rgb(17, 22, 32);
        if (fs) {
            painter.fillRect(ui::Rect{ 0.0f, 0.0f, w, kTopHeight }, bar);
            painter.fillRect(ui::Rect{ 0.0f, kTopHeight - 1.0f, w, 1.0f }, alphaWhite(38));
        } else {
            // Top bar is an opaque chrome surface like the bottom bar: keep rounded
            // window corners, but never let a zoomed image show through the bar.
            painter.fillRoundRect(ui::Rect{ 0.0f, 0.0f, w, kTopHeight }, t.glassRadius, bar);
            painter.fillRect(ui::Rect{ 0.0f, t.glassRadius, w, kTopHeight - t.glassRadius }, bar);
            painter.fillRect(ui::Rect{ 0.0f, kTopHeight - 1.0f, w, 1.0f }, alphaWhite(18));
        }

        // "文件" menu entry: global command entry, always present.
        const bool fileHover = hoverButton_ == ButtonId::File;
        const bool filePressed = pressedButton_ == ButtonId::File;
        const bool fileActive = menuKind_ == MenuKind::File;
        if (fileHover || filePressed || fileActive) {
            painter.fillRoundRect(layout.fileRect, 8.0f, filePressed ? alphaWhite(30) : alphaWhite(18));
        }
        painter.drawText(L"文件", layout.fileRect,
                         (fileHover || fileActive) ? ui::Color::rgb(244, 248, 255) : ui::Color::rgb(220, 228, 240),
                         13.0f, ui::FontWeight::Medium, ui::TextAlign::Center, ui::TextVAlign::Middle, false);

        // Divider between the menu entry and the current image identity.
        painter.fillRect(ui::Rect{ 60.0f, 14.0f, 1.0f, 16.0f }, alphaWhite(24));
        painter.drawIcon(kIconApp, ui::Rect{ 72.0f, 13.0f, 18.0f, 18.0f }, ui::Color::rgb(116, 183, 255), 1.6f);

        const TitleInfo info = titleInfo();
        if (info.hasImage && titleHover_) {
            painter.fillRoundRect(info.textRect, 6.0f, alphaWhite(12));
        }
        if (!info.hasImage) {
            painter.drawText(info.name, ui::Rect{ 98.0f, 8.0f, std::max(0.0f, layout.rightBoundary - 98.0f), 28.0f },
                             t.textPrimary, 13.2f, ui::FontWeight::Medium, ui::TextAlign::Left,
                             ui::TextVAlign::Middle, true);
        } else {
            painter.drawText(info.name, ui::Rect{ 98.0f, 8.0f, info.nameWidth + 1.0f, 28.0f }, t.textPrimary, 13.2f,
                             ui::FontWeight::Medium, ui::TextAlign::Left, ui::TextVAlign::Middle, false);
            painter.drawText(info.suffix,
                             ui::Rect{ 98.0f + info.nameWidth, 9.0f, info.suffixWidth + 2.0f, 26.0f },
                             t.textSecondary, 12.0f, ui::FontWeight::Regular, ui::TextAlign::Left,
                             ui::TextVAlign::Middle, false);
        }

        if (layout.valid && w > 420.0f) {
            painter.fillRect(ui::Rect{ layout.windowDivider, 14.0f, 1.0f, 16.0f }, alphaWhite(18));
        }

        for (const HitRect& hit : layout.hits) {
            const ButtonId id = hit.id;
            if (id == ButtonId::File) {
                continue;
            }
            const bool enabled = buttonEnabled(id);
            const bool hover = enabled && hoverButton_ == id;
            const bool pressed = enabled && pressedButton_ == id;
            const bool isClose = id == ButtonId::Close;
            ui::Color bg;
            if (pressed) {
                bg = isClose ? ui::Color::rgb(190, 48, 48) : alphaWhite(30);
            } else if (hover) {
                bg = isClose ? ui::Color::rgb(224, 62, 62) : alphaWhite(17);
            }
            if (!bg.transparent()) {
                painter.fillRoundRect(hit.rect, 8.0f, bg);
            }
            ui::Color fg = enabled ? ui::Color::rgba(236, 242, 252, 255) : ui::Color::rgba(236, 242, 252, 72);
            if (isClose && (hover || pressed)) {
                fg = ui::Color::rgb(255, 255, 255);
            }
            const float cx = hit.rect.x + hit.rect.width * 0.5f;
            const float cy = hit.rect.y + hit.rect.height * 0.5f;
            const ui::Rect iconRect{ cx - 9.0f, cy - 9.0f, 18.0f, 18.0f };
            switch (id) {
            case ButtonId::Minimize:
                painter.fillRect(ui::Rect{ cx - 6.0f, cy - 0.8f, 12.0f, 1.6f }, fg);
                break;
            case ButtonId::Maximize:
                painter.drawIcon(maximized() ? kIconRestore : kIconMaximize,
                                 ui::Rect{ cx - 8.0f, cy - 8.0f, 16.0f, 16.0f }, fg, 1.5f);
                break;
            case ButtonId::Close:
                painter.drawIcon(kIconClose, ui::Rect{ cx - 8.0f, cy - 8.0f, 16.0f, 16.0f }, fg, 1.6f);
                break;
            default:
                break;
            }
        }
    }

    void paintBottomBar(ui::Painter& painter, float alpha)
    {
        const ui::theme::Tokens& t = ui::theme::tokens();
        const BottomLayout layout = bottomLayout();
        if (!layout.valid) {
            return;
        }
        const bool has = hasImage();
        painter.fillRect(layout.bar, fadeColor(ui::Color::rgba(17, 22, 32, 238), alpha));
        painter.fillRect(ui::Rect{ 0.0f, layout.bar.y, layout.bar.width, 1.0f },
                         fadeColor(alphaWhite(26), alpha));

        const std::wstring count =
            has ? (std::to_wstring(index_ + 1) + L" / " + std::to_wstring(folderFiles_.size())) : L"0 / 0";
        painter.drawText(count, layout.countRect,
                         fadeColor(has ? t.textSecondary : t.textDisabled, alpha), 12.5f, ui::FontWeight::Medium,
                         ui::TextAlign::Left, ui::TextVAlign::Middle, false);

        const int percent = has ? std::clamp(static_cast<int>(std::lround(view_->effectiveScale() * 100.0f)), 1, 9999)
                                : 0;
        const std::wstring percentText = has ? (std::to_wstring(percent) + L"%") : L"—";

        painter.fillRect(ui::Rect{ std::floor(layout.dividerCenter), layout.bar.y + 14.0f, 1.0f, 18.0f },
                         fadeColor(alphaWhite(24), alpha));
        painter.fillRect(ui::Rect{ std::floor(layout.dividerRight), layout.bar.y + 14.0f, 1.0f, 18.0f },
                         fadeColor(alphaWhite(24), alpha));

        for (const HitRect& hit : layout.hits) {
            const ButtonId id = hit.id;
            const bool enabled = buttonEnabled(id);
            const bool hover = enabled && hoverButton_ == id;
            const bool pressed = enabled && pressedButton_ == id;
            if (hover || pressed) {
                painter.fillRoundRect(hit.rect, 8.0f, fadeColor(pressed ? alphaWhite(30) : alphaWhite(17), alpha));
            }
            const ui::Color baseFg =
                enabled ? ui::Color::rgba(236, 242, 252, 255) : ui::Color::rgba(236, 242, 252, 70);
            const ui::Color fg = fadeColor(baseFg, alpha);
            const float cx = hit.rect.x + hit.rect.width * 0.5f;
            const float cy = hit.rect.y + hit.rect.height * 0.5f;
            const ui::Rect iconRect{ cx - 9.0f, cy - 9.0f, 18.0f, 18.0f };
            switch (id) {
            case ButtonId::ZoomOut:
                painter.fillRect(ui::Rect{ cx - 6.0f, cy - 0.8f, 12.0f, 1.6f }, fg);
                break;
            case ButtonId::ZoomIn:
                painter.fillRect(ui::Rect{ cx - 6.0f, cy - 0.8f, 12.0f, 1.6f }, fg);
                painter.fillRect(ui::Rect{ cx - 0.8f, cy - 6.0f, 1.6f, 12.0f }, fg);
                break;
            case ButtonId::Percent:
                painter.drawText(percentText, hit.rect, fg, 12.5f, ui::FontWeight::Medium, ui::TextAlign::Center,
                                 ui::TextVAlign::Middle, false);
                break;
            case ButtonId::Fit:
                if (view_->fitToWindow()) {
                    painter.drawText(L"1:1", hit.rect, fg, 12.2f, ui::FontWeight::SemiBold, ui::TextAlign::Center,
                                     ui::TextVAlign::Middle, false);
                } else {
                    painter.drawIcon(kIconFit, iconRect, fg, 1.8f);
                }
                break;
            case ButtonId::Rotate:
                painter.drawIcon(kIconRotate, iconRect, fg, 1.8f);
                break;
            case ButtonId::Fullscreen:
                painter.drawIcon(fullscreen() ? kIconExitFullscreen : kIconFullscreen, iconRect, fg, 1.8f);
                break;
            case ButtonId::Info:
                painter.drawIcon(kIconInfo, iconRect, fg, 1.8f);
                break;
            case ButtonId::Delete:
                painter.drawIcon(kIconTrash, iconRect, fg, 1.8f);
                break;
            case ButtonId::More:
                for (float offset : { -5.5f, 0.0f, 5.5f }) {
                    painter.fillEllipse(ui::Rect{ cx + offset - 1.6f, cy - 1.6f, 3.2f, 3.2f }, fg);
                }
                break;
            default:
                break;
            }
        }
    }

    void paintVerticalHint(ui::Painter& painter, const std::wstring& text, float centerX, float centerY, float alpha)
    {
        const float charW = 22.0f;
        const float charH = 19.0f;
        const float totalH = charH * static_cast<float>(text.size());
        float y = centerY - totalH * 0.5f;
        const float x = centerX - charW * 0.5f;
        const ui::Color main = ui::Color::rgba(248, 250, 255, static_cast<std::uint8_t>(std::lround(250.0f * alpha)));
        for (wchar_t ch : text) {
            const std::wstring one(1, ch);
            painter.drawText(one, ui::Rect{ x, y, charW, charH }, main, 13.2f, ui::FontWeight::SemiBold,
                             ui::TextAlign::Center, ui::TextVAlign::Middle, false);
            y += charH;
        }
    }

    void paintSideHints(ui::Painter& painter, float alpha)
    {
        if (!hasImage() || folderFiles_.size() <= 1) {
            return;
        }
        const float top = fullscreen() ? 0.0f : kTopHeight;
        const float bottom = height() - kBottomHeight;
        const float centerY = top + (bottom - top) * 0.5f;
        const float zone = std::min(kSideZoneWidth, width() * 0.5f);
        if (index_ > 0) {
            paintSideScrim(painter, true, top, bottom, alpha);
            paintVerticalHint(painter, L"上一页", zone * 0.5f, centerY, alpha);
        }
        if (index_ + 1 < static_cast<int>(folderFiles_.size())) {
            paintSideScrim(painter, false, top, bottom, alpha);
            paintVerticalHint(painter, L"下一页", width() - zone * 0.5f, centerY, alpha);
        }
    }

    void paintSideScrim(ui::Painter& painter, bool left, float top, float bottom, float alpha)
    {
        const float w = width();
        const float zone = std::min(kSideZoneWidth, w * 0.5f);
        if (zone <= 0.0f || bottom <= top) {
            return;
        }
        const std::uint8_t maskAlpha =
            static_cast<std::uint8_t>(std::clamp<long>(std::lround(150.0f * alpha), 0L, 255L));
        const ui::Rect rect = left ? ui::Rect{ 0.0f, top, zone, bottom - top }
                                   : ui::Rect{ w - zone, top, zone, bottom - top };
        painter.fillRect(rect, ui::Color::rgba(8, 12, 18, maskAlpha));
    }

    void paintEmptyState(ui::Painter& painter)
    {
        const float top = fullscreen() ? 0.0f : kTopHeight;
        const float canvasH = std::max(1.0f, height() - top - kBottomHeight);
        const float cx = width() * 0.5f;
        const float cy = top + canvasH * 0.5f;
        painter.drawIcon(kIconApp, ui::Rect{ cx - 34.0f, cy - 82.0f, 68.0f, 68.0f },
                         ui::Color::rgba(112, 148, 196, 130), 1.25f);
        painter.drawText(L"拖入图片，或从“文件”菜单打开", ui::Rect{ cx - 240.0f, cy + 2.0f, 480.0f, 26.0f },
                         ui::Color::rgba(166, 178, 198, 235), 14.5f, ui::FontWeight::Regular,
                         ui::TextAlign::Center, ui::TextVAlign::Middle, false);
    }

    void paintInfoCard(ui::Painter& painter)
    {
        const ui::theme::Tokens& t = ui::theme::tokens();
        const ui::Rect card = infoRect();
        painter.fillRoundRect(card, 10.0f, ui::Color::rgba(22, 28, 40, 248));
        painter.strokeRoundRect(card, 10.0f, alphaWhite(44), 1.0f);
        painter.drawText(L"图片信息", ui::Rect{ card.x + 20.0f, card.y + 14.0f, card.width - 80.0f, 28.0f },
                         t.textPrimary, 14.5f, ui::FontWeight::SemiBold, ui::TextAlign::Left,
                         ui::TextVAlign::Middle, false);
        const ui::Rect close = infoCloseRect();
        painter.drawIcon(kIconClose, ui::Rect{ close.x + 9.0f, close.y + 9.0f, 14.0f, 14.0f },
                         ui::Color::rgba(190, 200, 216, 220), 1.6f);
        painter.fillRect(ui::Rect{ card.x + 20.0f, card.y + 48.0f, card.width - 40.0f, 1.0f }, alphaWhite(26));

        const auto image = view_->displayImage();
        if (!image || !image->valid()) {
            return;
        }
        struct Row {
            std::wstring label;
            std::wstring value;
        };
        const std::vector<Row> rows = {
            { L"文件名", fileNameOf(currentPath_) },
            { L"尺寸", std::to_wstring(image->width()) + L" × " + std::to_wstring(image->height()) + L" 像素" },
            { L"大小", formatBytes(currentMeta_.size) },
            { L"格式", currentMeta_.format },
            { L"修改时间", currentMeta_.modified },
            { L"位置", currentPath_ },
        };
        float y = card.y + 58.0f;
        for (const Row& row : rows) {
            painter.drawText(row.label, ui::Rect{ card.x + 20.0f, y, 70.0f, 26.0f },
                             ui::Color::rgba(142, 154, 174, 255), 11.8f, ui::FontWeight::Regular,
                             ui::TextAlign::Left, ui::TextVAlign::Middle, false);
            painter.drawText(row.value, ui::Rect{ card.x + 94.0f, y, card.width - 114.0f, 26.0f },
                             t.textPrimary, 12.3f, ui::FontWeight::Regular, ui::TextAlign::Left,
                             ui::TextVAlign::Middle, true);
            y += 28.0f;
        }
    }

    void paintToast(ui::Painter& painter)
    {
        const float w = width();
        const float h = height();
        const float textWidth = painter.measureText(toastText_, 12.2f, ui::FontWeight::Medium).width;
        const float boxW = std::clamp(textWidth + 32.0f, 96.0f, std::max(96.0f, w - 48.0f));
        const float y = h - kBottomHeight - 14.0f - 34.0f;
        const ui::Rect box{ (w - boxW) * 0.5f, y, boxW, 34.0f };
        painter.fillRoundRect(box, 9.0f, ui::Color::rgba(10, 14, 20, 238));
        painter.strokeRoundRect(box, 9.0f, alphaWhite(36), 1.0f);
        painter.drawText(toastText_, box, ui::Color::rgba(240, 245, 252, 255), 12.2f, ui::FontWeight::Medium,
                         ui::TextAlign::Center, ui::TextVAlign::Middle, true);
    }

    void paintTooltip(ui::Painter& painter)
    {
        const ui::Rect button = rectFor(hoverButton_);
        const std::wstring tip = tooltipFor(hoverButton_);
        if (tip.empty() || button.width <= 0.0f) {
            return;
        }
        const float textWidth = painter.measureText(tip, 11.5f, ui::FontWeight::Regular).width;
        const float boxW = textWidth + 22.0f;
        const float boxH = 26.0f;
        float x = button.x + button.width * 0.5f - boxW * 0.5f;
        x = std::clamp(x, 8.0f, std::max(8.0f, width() - boxW - 8.0f));
        const bool bottomBar = button.y > height() * 0.5f;
        float y = bottomBar ? (button.y - boxH - 8.0f) : (button.y + button.height + 6.0f);
        if (y < 4.0f) {
            y = button.y + button.height + 6.0f;
        }
        if (y + boxH > height() - 4.0f) {
            y = button.y - boxH - 8.0f;
        }
        const ui::Rect box{ x, y, boxW, boxH };
        painter.fillRoundRect(box, 7.0f, ui::Color::rgba(14, 18, 26, 248));
        painter.strokeRoundRect(box, 7.0f, alphaWhite(42), 1.0f);
        painter.drawText(tip, box, ui::Color::rgba(238, 244, 252, 255), 11.5f, ui::FontWeight::Regular,
                         ui::TextAlign::Center, ui::TextVAlign::Middle, false);
    }

    ViewerActions actions_;
    ImageView* view_ = nullptr;
    ui::ContextMenu* menu_ = nullptr;
    std::wstring currentPath_;
    FileMeta currentMeta_{};
    std::vector<std::wstring> folderFiles_;
    int index_ = -1;
    bool infoVisible_ = false;
    MenuKind menuKind_ = MenuKind::None;
    ButtonId hoverButton_ = ButtonId::None;
    ButtonId pressedButton_ = ButtonId::None;
    bool titleHover_ = false;
    bool titlePressed_ = false;
    bool titleTipShown_ = false;
    std::uint64_t titleHoverSince_ = 0;
    bool tooltipVisible_ = false;
    std::uint64_t hoverSince_ = 0;
    float mouseX_ = -1.0f;
    float mouseY_ = -1.0f;
    float chromeAlpha_ = 0.0f;
    std::uint64_t lastActivityMs_ = 0;
    std::uint64_t lastTickMs_ = 0;
    bool pointerOverChrome_ = false;
    bool topBarShown_ = false;
    std::wstring toastText_;
    std::uint64_t toastUntil_ = 0;
};

struct ViewerWindow {
    std::unique_ptr<KantuPage> page;
    std::unique_ptr<ui::ext::GlassWindowHost> window;
    HWND titleTip = nullptr;
    std::wstring titleTipText;
    bool closed = false;
    bool fullscreen = false;
    bool maximized = false;
    RECT restoreRect{};

    ~ViewerWindow()
    {
        if (titleTip != nullptr && IsWindow(titleTip)) {
            DestroyWindow(titleTip);
        }
    }
};

namespace {

HWND createTitleTooltip(HWND owner)
{
    if (owner == nullptr) {
        return nullptr;
    }
    HWND tip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr,
                               WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX | TTS_NOANIMATE | TTS_NOFADE,
                               CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, owner, nullptr,
                               GetModuleHandleW(nullptr), nullptr);
    if (tip == nullptr) {
        return nullptr;
    }
    SetWindowPos(tip, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SendMessageW(tip, TTM_SETMAXTIPWIDTH, 0, 800);
    TOOLINFOW ti{};
    ti.cbSize = TTTOOLINFOW_V2_SIZE;
    ti.uFlags = TTF_TRACK | TTF_ABSOLUTE;
    ti.hwnd = owner;
    ti.uId = 1;
    ti.lpszText = const_cast<wchar_t*>(L"");
    SendMessageW(tip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&ti));
    SendMessageW(tip, TTM_ACTIVATE, TRUE, 0);
    return tip;
}

void showWindowTitleTip(ViewerWindow* window, const std::wstring& text, const ui::Rect& logicalRect, float scale)
{
    if (window == nullptr || window->titleTip == nullptr || scale <= 0.0f) {
        return;
    }
    HWND owner = window->window ? static_cast<HWND>(window->window->nativeHandle()) : nullptr;
    if (owner == nullptr) {
        return;
    }
    window->titleTipText = text;
    TOOLINFOW ti{};
    ti.cbSize = TTTOOLINFOW_V2_SIZE;
    ti.uFlags = TTF_TRACK | TTF_ABSOLUTE;
    ti.hwnd = owner;
    ti.uId = 1;
    ti.lpszText = window->titleTipText.data();
    ti.rect = RECT{ 0, 0, static_cast<LONG>(std::lround(logicalRect.width * scale)),
                    static_cast<LONG>(std::lround(logicalRect.height * scale)) };
    SendMessageW(window->titleTip, TTM_UPDATETIPTEXTW, 0, reinterpret_cast<LPARAM>(&ti));
    const int x = static_cast<int>(std::lround(logicalRect.x * scale));
    const int y = static_cast<int>(std::lround((logicalRect.bottom() + 6.0f) * scale));
    SendMessageW(window->titleTip, TTM_TRACKPOSITION, 0, MAKELPARAM(x, y));
    SendMessageW(window->titleTip, TTM_TRACKACTIVATE, TRUE, reinterpret_cast<LPARAM>(&ti));
    if (!IsWindowVisible(window->titleTip)) {
        ShowWindow(window->titleTip, SW_SHOWNOACTIVATE);
    }
}

void hideWindowTitleTip(ViewerWindow* window)
{
    if (window == nullptr || window->titleTip == nullptr) {
        return;
    }
    HWND owner = window->window ? static_cast<HWND>(window->window->nativeHandle()) : nullptr;
    if (owner == nullptr) {
        return;
    }
    TOOLINFOW ti{};
    ti.cbSize = TTTOOLINFOW_V2_SIZE;
    ti.uFlags = TTF_TRACK | TTF_ABSOLUTE;
    ti.hwnd = owner;
    ti.uId = 1;
    SendMessageW(window->titleTip, TTM_TRACKACTIVATE, FALSE, reinterpret_cast<LPARAM>(&ti));
}

} // namespace

namespace {
void applyOpaqueKantuBackdrop(ViewerWindow* window)
{
    if (window == nullptr || !window->window) {
        return;
    }
    window->window->setBackdrop([](ui::Painter& painter, const ui::Rect& rect) {
        const ui::theme::Tokens& t = ui::theme::tokens();
        painter.fillRoundRect(rect, t.glassRadius, ui::Color::rgb(17, 22, 32));
    });
}
} // namespace

KantuHost::KantuHost() = default;
KantuHost::~KantuHost() { shutdown(); }

bool KantuHost::start(const std::vector<std::wstring>& initialPaths)
{
    INITCOMMONCONTROLSEX icc{};
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_WIN95_CLASSES | ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&icc);
    if (initialPaths.empty()) {
        createWindow(L"", 0);
    } else {
        for (std::size_t i = 0; i < initialPaths.size(); ++i) {
            createWindow(initialPaths[i], static_cast<int>(i));
        }
    }
    return !windows_.empty();
}

ViewerWindow* KantuHost::createWindow(const std::wstring& path, int cascadeIndex)
{
    auto entry = std::make_unique<ViewerWindow>();
    entry->page = std::make_unique<KantuPage>();

    ViewerWindow* raw = entry.get();
    ViewerActions actions;
    actions.close = [raw] {
        if (raw->window) {
            raw->window->close();
        }
    };
    actions.minimize = [this, raw] { minimizeWindow(raw); };
    actions.toggleMaximize = [this, raw] { toggleMaximize(raw); };
    actions.toggleFullscreen = [this, raw] { toggleFullscreen(raw); };
    actions.isFullscreen = [raw] { return raw->fullscreen; };
    actions.isMaximized = [raw] { return raw->maximized; };
    actions.openNew = [this](const std::vector<std::wstring>& paths) { openNewWindows(paths); };
    actions.exitApp = [this] { closeAllWindows(); };
    actions.showTitleTip = [raw](const std::wstring& text, const ui::Rect& rect, float scale) {
        showWindowTitleTip(raw, text, rect, scale);
    };
    actions.hideTitleTip = [raw] { hideWindowTitleTip(raw); };
    entry->page->setActions(std::move(actions));

    const ui::theme::Tokens& t = ui::theme::tokens();
    ui::platform::WindowDesc desc;
    desc.width = kViewerWidth;
    desc.height = kViewerHeight;
    desc.margin = t.windowMargin;
    desc.topMost = false;
    desc.noActivate = false;
    desc.toolWindow = false;
    desc.draggable = true;
    desc.snapToWorkArea = true;
    desc.snapThreshold = 24.0f;
    desc.quitOnDestroy = false;
    desc.resizable = true;
    desc.acceptFiles = true;
    desc.minWidth = 760.0f;
    desc.minHeight = 500.0f;
    desc.title = L"青芽看图";

    entry->window = std::make_unique<ui::ext::GlassWindowHost>(desc);
    applyOpaqueKantuBackdrop(raw);
    entry->window->setRoot(entry->page.get());
    entry->window->setImeEnabled(false);
    if (!entry->window->create()) {
        return nullptr;
    }
    HWND hwnd = static_cast<HWND>(entry->window->nativeHandle());
    entry->titleTip = createTitleTooltip(hwnd);
    entry->window->setMessageHook([raw](unsigned message, std::uintptr_t wParam, std::intptr_t) {
        if (message == WM_TIMER && wParam == kViewerTimerId) {
            if (raw->page) {
                raw->page->onTimer();
            }
            return true;
        }
        return false;
    });
    entry->window->setDropHandler([raw](const std::vector<std::wstring>& paths) {
        if (raw->page) {
            raw->page->handleDroppedFiles(paths);
        }
    });
    entry->window->setOnMoved([raw](ui::Point) {
        if (raw->maximized) {
            raw->maximized = false;
            if (raw->page) {
                raw->page->invalidate();
            }
        }
    });
    entry->window->setOnClosed([this, raw] {
        if (raw != nullptr) {
            if (raw->titleTip != nullptr && IsWindow(raw->titleTip)) {
                DestroyWindow(raw->titleTip);
            }
            raw->titleTip = nullptr;
        }
        onWindowClosed(raw);
    });

    SetTimer(hwnd, kViewerTimerId, 16, nullptr);

    RECT workArea{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
    const float scale = entry->window->dpiScale();
    const float physicalW = (kViewerWidth + desc.margin * 2.0f) * scale;
    const float physicalH = (kViewerHeight + desc.margin * 2.0f) * scale;
    const float workLeft = static_cast<float>(workArea.left);
    const float workTop = static_cast<float>(workArea.top);
    const float workW = static_cast<float>(workArea.right - workArea.left);
    const float workH = static_cast<float>(workArea.bottom - workArea.top);
    const int slot = cascadeIndex < 0 ? 0 : (cascadeIndex % 6);
    float x = workLeft + std::max(0.0f, (workW - physicalW) * 0.5f) + slot * 28.0f * scale;
    float y = workTop + std::max(0.0f, (workH - physicalH) * 0.5f) + slot * 28.0f * scale;
    x = std::min(x, workLeft + std::max(0.0f, workW - physicalW));
    y = std::min(y, workTop + std::max(0.0f, workH - physicalH));
    entry->window->moveTo(x, y);
    entry->window->show();
    entry->page->focusKeyboard();
    windows_.push_back(std::move(entry));
    if (!path.empty()) {
        raw->page->loadPath(path);
    }
    return raw;
}

void KantuHost::openNewWindows(const std::vector<std::wstring>& paths)
{
    for (const std::wstring& path : paths) {
        createWindow(path, static_cast<int>(windows_.size()));
    }
}

void KantuHost::closeAllWindows()
{
    for (const auto& item : windows_) {
        if (item != nullptr && !item->closed && item->window) {
            item->window->close();
        }
    }
}

void KantuHost::minimizeWindow(ViewerWindow* window)
{
    if (window == nullptr || !window->window) {
        return;
    }
    if (window->fullscreen) {
        toggleFullscreen(window);
    }
    HWND hwnd = static_cast<HWND>(window->window->nativeHandle());
    if (hwnd != nullptr) {
        ShowWindow(hwnd, SW_MINIMIZE);
    }
}

void KantuHost::toggleMaximize(ViewerWindow* window)
{
    if (window == nullptr || !window->window || window->fullscreen) {
        return;
    }
    HWND hwnd = static_cast<HWND>(window->window->nativeHandle());
    if (hwnd == nullptr) {
        return;
    }
    if (!window->maximized) {
        GetWindowRect(hwnd, &window->restoreRect);
        HMONITOR monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        MONITORINFO info{};
        info.cbSize = sizeof(info);
        if (GetMonitorInfoW(monitor, &info)) {
            const RECT& work = info.rcWork;
            SetWindowPos(hwnd, nullptr, work.left, work.top, work.right - work.left, work.bottom - work.top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            window->maximized = true;
        }
    } else {
        const RECT& rect = window->restoreRect;
        SetWindowPos(hwnd, nullptr, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        window->maximized = false;
    }
    if (window->page) {
        window->page->invalidate();
    }
}

void KantuHost::toggleFullscreen(ViewerWindow* window)
{
    if (window == nullptr || !window->window) {
        return;
    }
    HWND hwnd = static_cast<HWND>(window->window->nativeHandle());
    if (hwnd == nullptr) {
        return;
    }
    if (!window->fullscreen) {
        GetWindowRect(hwnd, &window->restoreRect);
        window->fullscreen = true;
        window->window->setResizable(false);
        window->window->setBackdrop([](ui::Painter& painter, const ui::Rect& rect) {
            painter.fillRect(rect, ui::Color::rgba(16, 18, 22, 255));
        });
        HMONITOR monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        MONITORINFO info{};
        info.cbSize = sizeof(info);
        if (GetMonitorInfoW(monitor, &info)) {
            const float scale = window->window->dpiScale() > 0.0f ? window->window->dpiScale() : 1.0f;
            const float logicalW = static_cast<float>(info.rcMonitor.right - info.rcMonitor.left) / scale;
            const float logicalH = static_cast<float>(info.rcMonitor.bottom - info.rcMonitor.top) / scale;
            window->window->resize(logicalW, logicalH);
            SetWindowPos(hwnd, HWND_TOPMOST, info.rcMonitor.left, info.rcMonitor.top, 0, 0,
                         SWP_NOSIZE | SWP_NOACTIVATE);
            const DWORD cornerPref = 1; // DWMWCP_DONOTROUND
            DwmSetWindowAttribute(hwnd, 33, &cornerPref, sizeof(cornerPref));
            const COLORREF noneColor = 0xFFFFFFFE; // DWMWA_COLOR_NONE
            DwmSetWindowAttribute(hwnd, 34, &noneColor, sizeof(noneColor));
        }
    } else {
        window->fullscreen = false;
        window->window->setResizable(true);
        applyOpaqueKantuBackdrop(window);
        const RECT& rect = window->restoreRect;
        const float scale = window->window->dpiScale() > 0.0f ? window->window->dpiScale() : 1.0f;
        const float logicalW = static_cast<float>(rect.right - rect.left) / scale;
        const float logicalH = static_cast<float>(rect.bottom - rect.top) / scale;
        window->window->resize(logicalW, logicalH);
        SetWindowPos(hwnd, HWND_NOTOPMOST, rect.left, rect.top, 0, 0,
                     SWP_NOSIZE | SWP_NOACTIVATE);
        const DWORD cornerDefault = 0; // DWMWCP_DEFAULT
        DwmSetWindowAttribute(hwnd, 33, &cornerDefault, sizeof(cornerDefault));
        const COLORREF colorDefault = 0xFFFFFFFF; // DWMWA_COLOR_DEFAULT
        DwmSetWindowAttribute(hwnd, 34, &colorDefault, sizeof(colorDefault));
    }
    if (window->page) {
        window->page->notifyFullscreenChanged();
    }
}

void KantuHost::onWindowClosed(ViewerWindow* window)
{
    if (window == nullptr) {
        return;
    }
    window->closed = true;
    bool anyAlive = false;
    for (const auto& item : windows_) {
        if (item.get() != window && !item->closed) {
            anyAlive = true;
            break;
        }
    }
    if (!anyAlive) {
        PostQuitMessage(0);
    }
}

void KantuHost::pumpCleanup()
{
    windows_.erase(std::remove_if(windows_.begin(), windows_.end(),
                                  [](const std::unique_ptr<ViewerWindow>& item) {
                                      return item == nullptr || item->closed;
                                  }),
                   windows_.end());
}

void KantuHost::shutdown()
{
    windows_.clear();
}

} // namespace app