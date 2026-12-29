// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (c) 2026 PBCNX
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <string>

namespace tvtc {

constexpr float kNoCaptionObstacle = 1.0e30f;

constexpr wchar_t kCaptionStateProperty[] = L"TVTCaptionDTVph.State";
constexpr LONG kCaptionStatePluginOff = 1;
constexpr LONG kCaptionStateCaptionsHidden = 2;
constexpr LONG kCaptionStateCaptionsShown = 3;

constexpr LONG CaptionStateValue(bool pluginEnabled, bool captionsShown) {
    return !pluginEnabled ? kCaptionStatePluginOff
                          : (captionsShown ? kCaptionStateCaptionsShown : kCaptionStateCaptionsHidden);
}

struct CaptionBoxLayout {
    float fontPixels = 0.0f;
    float margin = 0.0f;
    float padding = 0.0f;
    float left = 0.0f;
    float top = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
};

CaptionBoxLayout ArrangeCaptionBox(float videoWidth, float videoHeight, float measuredWidth, float measuredHeight,
                                   int sizePercent, int position, float obstacleTop = kNoCaptionObstacle,
                                   float measuredFontPixels = 0.0f);
bool FindVisibleAlertOverlay(DWORD processId, RECT* rect);

class CaptionOverlay {
public:
    bool Initialize(HINSTANCE instance, HWND owner);
    void Shutdown();
    void SetState(LONG state);
    LONG State() const { return state_; }
    HWND Window() const { return hwnd_; }
    HWND Owner() const { return owner_; }
    const RECT& Bounds() const { return bounds_; }
    bool SetOwner(HWND owner);
    void SetTickCallback(void (*callback)(void*), void* context);
    bool LastUpdateSucceeded() const { return lastUpdateSucceeded_; }
    DWORD LastUpdateError() const { return lastUpdateError_; }
    unsigned RenderCount() const { return renderCount_; }
    float ObstacleTop() const { return obstacleTop_; }
    const CaptionBoxLayout& LastLayout() const { return lastLayout_; }

    void SetVisible(bool visible);
    void SetText(const std::wstring& text);
    void SetStyle(int sizePercent, int backgroundOpacity, int position);
    void SetBounds(const RECT& screenRect);
    void SetAlertBand(const RECT* screenRect);
    void ClearBounds();
    void Flush();

private:
    static LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
    void ApplyState(HWND hwnd);
    void Render();
    void UpdateObstacle();

    HINSTANCE instance_ = nullptr;
    HWND hwnd_ = nullptr;
    HWND owner_ = nullptr;
    LONG state_ = kCaptionStatePluginOff;
    std::wstring text_;
    RECT bounds_ = {};
    int sizePercent_ = 100;
    int backgroundOpacity_ = 60;
    int position_ = 7;
    bool visible_ = false;
    bool hasBounds_ = false;
    bool hasAlertBand_ = false;
    RECT alertRect_ = {};
    float obstacleTop_ = kNoCaptionObstacle;
    bool dirty_ = true;
    unsigned renderCount_ = 0;
    CaptionBoxLayout lastLayout_ = {};
    bool lastUpdateSucceeded_ = false;
    DWORD lastUpdateError_ = 0;
    void (*tickCallback_)(void*) = nullptr;
    void* tickContext_ = nullptr;
};

}
