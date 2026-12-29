// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (c) 2026 PBCNX
#include "CaptionOverlay.h"

#include <gdiplus.h>

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <cstring>
#include <vector>

namespace tvtc {
namespace {

constexpr wchar_t kWindowClass[] = L"TVTCaptionDTVphOverlay";

void AddRoundedRect(Gdiplus::GraphicsPath& path, const Gdiplus::RectF& r, float radius) {
    const float diameter = radius * 2.0f;
    if (diameter <= 0.0f) {
        path.AddRectangle(r);
        return;
    }
    path.AddArc(r.X, r.Y, diameter, diameter, 180.0f, 90.0f);
    path.AddArc(r.GetRight() - diameter, r.Y, diameter, diameter, 270.0f, 90.0f);
    path.AddArc(r.GetRight() - diameter, r.GetBottom() - diameter, diameter, diameter, 0.0f, 90.0f);
    path.AddArc(r.X, r.GetBottom() - diameter, diameter, diameter, 90.0f, 90.0f);
    path.CloseFigure();
}

}

CaptionBoxLayout ArrangeCaptionBox(float videoWidth, float videoHeight, float measuredWidth, float measuredHeight,
                                   int sizePercent, int position, float obstacleTop, float measuredFontPixels) {
    const float nominalFont = std::max(14.0f, videoHeight * 0.048f * sizePercent / 100.0f);
    const float measuredFont = measuredFontPixels > 0.0f ? std::min(measuredFontPixels, nominalFont) : nominalFont;
    const float normalization = nominalFont / measuredFont;
    const float normalizedWidth = std::max(0.0f, measuredWidth) * normalization;
    const float normalizedHeight = std::max(0.0f, measuredHeight) * normalization;
    const float margin = std::max(8.0f, videoHeight * 0.035f);
    const float maxWidth = std::max(1.0f, videoWidth - margin * 2.0f);
    const int anchor = std::clamp(position, 0, 8);
    const int row = anchor / 3;
    const int column = anchor % 3;
    const float bottomAnchor = videoHeight * 491.0f / 540.0f;
    const auto makeLayout = [&](float font, float maxHeight, int placement, float anchor) {
        CaptionBoxLayout layout;
        layout.fontPixels = font;
        layout.margin = margin;
        layout.padding = font * 0.46f;
        const float scale = font / nominalFont;
        layout.width = std::min(maxWidth, normalizedWidth * scale + layout.padding * 2.0f);
        layout.height = std::min(maxHeight, normalizedHeight * scale + layout.padding * 2.0f);
        layout.left = column == 0 ? margin : (column == 1 ? (videoWidth - layout.width) / 2.0f : videoWidth - margin - layout.width);
        layout.top = placement == 0 ? margin : (placement == 1 ? (videoHeight - layout.height) / 2.0f :
                                                 (placement == 2 ? bottomAnchor - layout.height : anchor - layout.height));
        layout.left = std::max(0.0f, layout.left);
        layout.top = std::max(0.0f, layout.top);
        return layout;
    };
    const float ordinaryMaxHeight = std::max(1.0f, row == 2 ? bottomAnchor - margin : videoHeight - margin * 2.0f);
    const CaptionBoxLayout ordinary = makeLayout(measuredFont, ordinaryMaxHeight, row, 0.0f);
    if (obstacleTop >= kNoCaptionObstacle || ordinary.top + ordinary.height <= obstacleTop) return ordinary;

    const float barrier = obstacleTop - videoHeight * 0.015f;
    const float available = barrier - margin;
    if (available <= 0.0f) return CaptionBoxLayout{};
    const auto fits = [&](float font) {
        return normalizedHeight * (font / nominalFont) + font * 0.46f * 2.0f <= available;
    };
    float font = measuredFont;
    if (!fits(font)) {
        float low = 0.0f;
        float high = font;
        for (int iteration = 0; iteration < 48; ++iteration) {
            const float middle = (low + high) / 2.0f;
            if (fits(middle)) low = middle;
            else high = middle;
        }
        font = low;
    }
    return makeLayout(font, available, row == 0 ? 0 : 3, barrier);
}

bool FindVisibleAlertOverlay(DWORD processId, RECT* rect) {
    if (rect == nullptr) return false;
    struct Search {
        DWORD processId;
        RECT rect;
        bool found;
    } search = {processId, {}, false};
    EnumWindows([](HWND window, LPARAM lParam) -> BOOL {
        auto* state = reinterpret_cast<Search*>(lParam);
        wchar_t className[64] = {};
        if (GetClassNameW(window, className, static_cast<int>(std::size(className))) == 0 ||
            std::wcscmp(className, L"TVTEWBSAlertOverlay") != 0 || !IsWindowVisible(window)) return TRUE;
        DWORD ownerProcess = 0;
        GetWindowThreadProcessId(window, &ownerProcess);
        if (ownerProcess != state->processId) return TRUE;
        RECT windowRect = {};
        if (!GetWindowRect(window, &windowRect) || windowRect.right <= windowRect.left ||
            windowRect.bottom <= windowRect.top) return TRUE;
        state->rect = windowRect;
        state->found = true;
        return FALSE;
    }, reinterpret_cast<LPARAM>(&search));
    if (!search.found) return false;
    *rect = search.rect;
    return true;
}

void CaptionOverlay::ApplyState(HWND hwnd) {
    if (hwnd != nullptr) {
        SetPropW(hwnd, kCaptionStateProperty, reinterpret_cast<HANDLE>(static_cast<INT_PTR>(state_)));
    }
}

void CaptionOverlay::SetState(LONG state) {
    state_ = state;
    ApplyState(hwnd_);
}

bool CaptionOverlay::Initialize(HINSTANCE instance, HWND owner) {
    instance_ = instance;
    owner_ = owner;
    WNDCLASSEXW windowClass = {};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.lpfnWndProc = WindowProc;
    windowClass.hInstance = instance_;
    windowClass.lpszClassName = kWindowClass;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    if (!RegisterClassExW(&windowClass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
    hwnd_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                            kWindowClass, L"", WS_POPUP, 0, 0, 1, 1, owner_, nullptr, instance_, this);
    if (hwnd_ == nullptr) return false;
    ApplyState(hwnd_);
    return true;
}

bool CaptionOverlay::SetOwner(HWND owner) {
    if (owner_ == owner && hwnd_ != nullptr) return true;
    HWND replacement = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                                       kWindowClass, L"", WS_POPUP, 0, 0, 1, 1, owner, nullptr, instance_, this);
    if (replacement == nullptr) return false;
    ApplyState(replacement);
    const HWND old = hwnd_;
    hwnd_ = replacement;
    owner_ = owner;
    dirty_ = true;
    if (old != nullptr) DestroyWindow(old);
    return true;
}

void CaptionOverlay::Shutdown() {
    if (hwnd_ != nullptr) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    if (instance_ != nullptr) {
        UnregisterClassW(kWindowClass, instance_);
    }
}

LRESULT CALLBACK CaptionOverlay::WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    CaptionOverlay* overlay = reinterpret_cast<CaptionOverlay*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        overlay = static_cast<CaptionOverlay*>(create->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(overlay));
    }
    if (message == WM_TIMER && wParam == 1 && overlay != nullptr && overlay->tickCallback_ != nullptr) {
        overlay->tickCallback_(overlay->tickContext_);
        return 0;
    }
    if (message == WM_NCHITTEST) return HTTRANSPARENT;
    if (message == WM_ERASEBKGND) return 1;
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

void CaptionOverlay::SetTickCallback(void (*callback)(void*), void* context) {
    tickCallback_ = callback;
    tickContext_ = context;
}

void CaptionOverlay::SetVisible(bool visible) {
    if (visible_ != visible) {
        visible_ = visible;
        dirty_ = true;
    }
}

void CaptionOverlay::SetText(const std::wstring& text) {
    if (text_ != text) {
        text_ = text;
        dirty_ = true;
    }
}

void CaptionOverlay::SetStyle(int sizePercent, int backgroundOpacity, int position) {
    if (sizePercent_ != sizePercent || backgroundOpacity_ != backgroundOpacity || position_ != position) {
        sizePercent_ = sizePercent;
        backgroundOpacity_ = backgroundOpacity;
        position_ = position;
        dirty_ = true;
    }
}

void CaptionOverlay::SetBounds(const RECT& screenRect) {
    if (hasBounds_ && bounds_.left == screenRect.left && bounds_.top == screenRect.top &&
        bounds_.right == screenRect.right && bounds_.bottom == screenRect.bottom) {
        return;
    }
    if (!hasBounds_ || bounds_.right - bounds_.left != screenRect.right - screenRect.left ||
        bounds_.bottom - bounds_.top != screenRect.bottom - screenRect.top) {
        dirty_ = true;
    }
    bounds_ = screenRect;
    hasBounds_ = true;
    UpdateObstacle();
    if (hwnd_ != nullptr) {
        SetWindowPos(hwnd_, nullptr, screenRect.left, screenRect.top,
                     screenRect.right - screenRect.left, screenRect.bottom - screenRect.top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

void CaptionOverlay::SetAlertBand(const RECT* screenRect) {
    const bool present = screenRect != nullptr;
    if (present == hasAlertBand_ && (!present || EqualRect(&alertRect_, screenRect))) return;
    hasAlertBand_ = present;
    if (present) alertRect_ = *screenRect;
    UpdateObstacle();
}

void CaptionOverlay::UpdateObstacle() {
    float top = kNoCaptionObstacle;
    if (hasAlertBand_ && hasBounds_) {
        RECT overlap = {};
        if (IntersectRect(&overlap, &alertRect_, &bounds_)) {
            const float height = static_cast<float>(bounds_.bottom - bounds_.top);
            top = std::clamp(static_cast<float>(alertRect_.top - bounds_.top), 0.0f, height);
        }
    }
    if (top != obstacleTop_) {
        obstacleTop_ = top;
        dirty_ = true;
    }
}

void CaptionOverlay::ClearBounds() {
    hasBounds_ = false;
    UpdateObstacle();
    dirty_ = true;
}

void CaptionOverlay::Flush() {
    if (hwnd_ == nullptr) return;
    if (!visible_ || text_.empty() || !hasBounds_ || bounds_.right <= bounds_.left || bounds_.bottom <= bounds_.top) {
        if (IsWindowVisible(hwnd_)) ShowWindow(hwnd_, SW_HIDE);
        return;
    }
    if (dirty_) Render();
    if (!IsWindowVisible(hwnd_)) ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
}

void CaptionOverlay::Render() {
    if (hwnd_ == nullptr) return;
    ++renderCount_;
    const int width = bounds_.right - bounds_.left;
    const int height = bounds_.bottom - bounds_.top;
    if (width <= 0 || height <= 0) return;

    BITMAPINFO info = {};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* pixels = nullptr;
    const HBITMAP bitmap = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    if (bitmap == nullptr || pixels == nullptr) {
        lastUpdateSucceeded_ = false;
        lastUpdateError_ = GetLastError();
        return;
    }
    const HDC memory = CreateCompatibleDC(nullptr);
    if (memory == nullptr) {
        lastUpdateSucceeded_ = false;
        lastUpdateError_ = GetLastError();
        DeleteObject(bitmap);
        return;
    }
    const HGDIOBJ oldBitmap = SelectObject(memory, bitmap);
    std::memset(pixels, 0, static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4);

    {
        Gdiplus::Bitmap surface(width, height, width * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(pixels));
        Gdiplus::Graphics graphics(&surface);
        graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
        graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        Gdiplus::FontFamily family(L"Segoe UI");
        Gdiplus::StringFormat format;
        format.SetAlignment(Gdiplus::StringAlignmentCenter);
        format.SetLineAlignment(Gdiplus::StringAlignmentNear);
        format.SetTrimming(Gdiplus::StringTrimmingNone);
        const CaptionBoxLayout metrics = ArrangeCaptionBox(static_cast<float>(width), static_cast<float>(height), 0.0f, 0.0f, sizePercent_, position_);
        float candidateFont = metrics.fontPixels;
        CaptionBoxLayout layout;
        for (int pass = 0; pass < 16; ++pass) {
            Gdiplus::Font font(&family, candidateFont, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
            const float paddingAtCandidate = candidateFont * 0.46f;
            const float maxTextWidth = std::max(1.0f, width - metrics.margin * 2.0f - paddingAtCandidate * 2.0f);
            Gdiplus::RectF measured;
            graphics.MeasureString(text_.c_str(), static_cast<INT>(text_.size()), &font,
                                   Gdiplus::RectF(0.0f, 0.0f, maxTextWidth, 10000.0f), &format, &measured);
            layout = ArrangeCaptionBox(static_cast<float>(width), static_cast<float>(height), measured.Width, measured.Height,
                                       sizePercent_, position_, obstacleTop_, candidateFont);
            if (layout.fontPixels <= 0.0f || std::abs(layout.fontPixels - candidateFont) < 0.01f) break;
            candidateFont = layout.fontPixels;
        }
        lastLayout_ = layout;
        if (layout.fontPixels > 0.0f && layout.width > 0.0f && layout.height > 0.0f) {
            Gdiplus::Font font(&family, layout.fontPixels, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
            const Gdiplus::RectF box(layout.left, layout.top, layout.width, layout.height);
            if (backgroundOpacity_ > 0) {
                const BYTE alpha = static_cast<BYTE>(std::clamp(backgroundOpacity_, 0, 100) * 255 / 100);
                Gdiplus::SolidBrush background(Gdiplus::Color(alpha, 0, 0, 0));
                Gdiplus::GraphicsPath path;
                AddRoundedRect(path, box, layout.fontPixels * 0.18f);
                graphics.FillPath(&background, &path);
            }
            const Gdiplus::RectF textRect(box.X + layout.padding, box.Y + layout.padding,
                                          std::max(1.0f, box.Width - layout.padding * 2.0f),
                                          std::max(1.0f, box.Height - layout.padding * 2.0f));
            const float outline = std::max(1.0f, std::round(layout.fontPixels * 0.045f));
            Gdiplus::SolidBrush outlineBrush(Gdiplus::Color(235, 0, 0, 0));
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    if (dx == 0 && dy == 0) continue;
                    Gdiplus::RectF shadow(textRect.X + dx * outline, textRect.Y + dy * outline, textRect.Width, textRect.Height);
                    graphics.DrawString(text_.c_str(), static_cast<INT>(text_.size()), &font, shadow, &format, &outlineBrush);
                }
            }
            Gdiplus::SolidBrush textBrush(Gdiplus::Color(255, 255, 255, 255));
            graphics.DrawString(text_.c_str(), static_cast<INT>(text_.size()), &font, textRect, &format, &textBrush);
        }
    }

    POINT destination = {bounds_.left, bounds_.top};
    SIZE size = {width, height};
    POINT source = {0, 0};
    BLENDFUNCTION blend = {};
    blend.BlendOp = AC_SRC_OVER;
    blend.SourceConstantAlpha = 255;
    blend.AlphaFormat = AC_SRC_ALPHA;
    const BOOL updated = UpdateLayeredWindow(hwnd_, nullptr, &destination, &size, memory, &source, 0, &blend, ULW_ALPHA);
    lastUpdateSucceeded_ = updated != FALSE;
    lastUpdateError_ = updated ? 0 : GetLastError();
    SelectObject(memory, oldBitmap);
    DeleteDC(memory);
    DeleteObject(bitmap);
    dirty_ = false;
}

}
