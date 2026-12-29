// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (c) 2026 PBCNX
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <objbase.h>
#include <shellapi.h>

#include <gdiplus.h>

#include <algorithm>
#include <atomic>
#include <cwchar>
#include <deque>
#include <iterator>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#define TVTEST_PLUGIN_CLASS_IMPLEMENT
#include "TVTestPlugin.h"

#include "CaptionDecoder.h"
#include "CaptionOverlay.h"
#include "CaptionSchedule.h"
#include "Settings.h"
#include "TsDemux.h"
#include "Version.h"
#include "resource.h"

namespace {

using tvtc::CaptionDecoder;
using tvtc::CaptionCommand;
using tvtc::CaptionOverlay;
using tvtc::CaptionPtsClock;
using tvtc::CaptionSchedule;
using tvtc::CaptionSettings;
using tvtc::CaptionShownAfter;
using tvtc::DecodedStatement;
using tvtc::PmtInfo;
using tvtc::RawCaptionPes;
using tvtc::TsCaptionDemux;

constexpr UINT_PTR kTimerId = 1;
constexpr UINT kTimerMs = 40;
constexpr std::uint64_t kPtsMask = (1ULL << 33) - 1;
constexpr wchar_t kSettingsSection[] = L"Settings";

std::wstring ModuleIniPath() {
    std::vector<wchar_t> buffer(32768);
    const DWORD length = GetModuleFileNameW(g_hinstDLL, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (length == 0 || length >= buffer.size()) return {};
    std::wstring path(buffer.data(), length);
    const std::size_t separator = path.find_last_of(L"\\/");
    const std::size_t dot = path.find_last_of(L'.');
    if (dot != std::wstring::npos && (separator == std::wstring::npos || dot > separator)) {
        path.resize(dot);
    }
    return path + L".ini";
}

std::unique_ptr<Gdiplus::Bitmap> LoadBrandLogo() {
    const HRSRC resource = FindResourceW(g_hinstDLL, MAKEINTRESOURCEW(IDR_PBCNX_LOGO), RT_RCDATA);
    if (resource == nullptr) return {};
    const DWORD size = SizeofResource(g_hinstDLL, resource);
    const HGLOBAL loaded = LoadResource(g_hinstDLL, resource);
    const void* bytes = loaded != nullptr ? LockResource(loaded) : nullptr;
    if (bytes == nullptr || size == 0) return {};
    IStream* stream = nullptr;
    if (CreateStreamOnHGlobal(nullptr, TRUE, &stream) != S_OK) return {};
    ULONG written = 0;
    const HRESULT wrote = stream->Write(bytes, size, &written);
    LARGE_INTEGER beginning = {};
    if (wrote == S_OK && written == size) stream->Seek(beginning, STREAM_SEEK_SET, nullptr);
    std::unique_ptr<Gdiplus::Bitmap> bitmap;
    if (wrote == S_OK && written == size) bitmap.reset(Gdiplus::Bitmap::FromStream(stream));
    stream->Release();
    if (!bitmap || bitmap->GetLastStatus() != Gdiplus::Ok) return {};
    return bitmap;
}

struct ChildSearch {
    std::wstring name;
    HWND found = nullptr;
};

BOOL CALLBACK ChildSearchProc(HWND hwnd, LPARAM lParam) {
    auto* search = reinterpret_cast<ChildSearch*>(lParam);
    wchar_t name[128] = {};
    if (GetClassNameW(hwnd, name, static_cast<int>(std::size(name))) > 0 && search->name == name) {
        search->found = hwnd;
        return FALSE;
    }
    return TRUE;
}

class CPlugin final : public TVTest::CTVTestPlugin {
public:
    bool GetPluginInfo(TVTest::PluginInfo* info) override;
    bool Initialize() override;
    bool Finalize() override;

private:
    static LRESULT CALLBACK EventCallback(UINT event, LPARAM lParam1, LPARAM lParam2, void* clientData);
    static BOOL CALLBACK StreamCallback(BYTE* data, void* clientData);
    static void TimerCallback(void* clientData);
    static INT_PTR CALLBACK SettingsDialogProc(HWND dialog, UINT message, WPARAM wParam, LPARAM lParam, void* clientData);

    LRESULT HandleEvent(UINT event, LPARAM lParam1, LPARAM lParam2);
    bool SetEnabled(bool enabled);
    void SetCaptionsShown(bool shown);
    void LoadSettings();
    void SaveSettings() const;
    void DrawBrandBlock(const DRAWITEMSTRUCT& item) const;
    void OpenPublicPage(HWND owner) const;
    void ShowSettings(HWND owner);
    void RefreshService();
    void ResetCaptionState();
    void SyncOverlayOwner();
    void UpdateCaptionState();
    void OnTimer();
    void UpdateOverlayBounds();
    void RefreshAlertObstacle();
    HWND FindVideoContainer();
    bool GetVideoScreenRect(RECT& rect);
#ifdef TVTC_DIAGNOSTIC
    void DiagLog(const std::wstring& text);
    void DiagGeometry();
    void DiagOverlay();
    void DiagPreview(bool value, const wchar_t* source);

    std::atomic<bool> diagFirstPacket_{false};
    std::atomic<bool> diagFirstPes_{false};
    bool diagFirstTimer_ = false;
    bool diagFirstText_ = false;
    bool diagFirstVisible_ = false;
    bool diagServiceLogged_ = false;
    bool diagHostInfoOk_ = false;
    unsigned diagServiceId_ = 0;
    std::uint16_t diagPmtPid_ = 0;
    std::uint16_t diagPcrPid_ = 0;
    bool diagCaptionPidKnown_ = false;
    std::uint16_t diagCaptionPid_ = 0x1FFF;
    bool diagPreviewLogged_ = false;
    bool diagPreviewValue_ = false;
    bool diagGeometryLogged_ = false;
    HWND diagContainer_ = nullptr;
    RECT diagClientRect_ = {};
    RECT diagScreenRect_ = {};
    bool diagOverlayLogged_ = false;
    bool diagOverlayVisible_ = false;
    bool diagOverlayOk_ = false;
    DWORD diagOverlayError_ = 0;
    RECT diagOverlayRect_ = {};
#endif

    CaptionSettings settings_;
    std::wstring iniPath_;
    CaptionOverlay overlay_;
    CaptionDecoder decoder_;
    std::unique_ptr<Gdiplus::Bitmap> brandLogo_;
    HWND settingsDialog_ = nullptr;
    ULONG_PTR gdiplusToken_ = 0;
    bool gdiplusStarted_ = false;
    std::atomic<bool> active_{false};
    bool previewActive_ = false;
    bool captionVisible_ = false;
    bool unsupportedProfileLogged_ = false;
    bool outsidePhSetLogged_ = false;
    bool unmappedLogged_ = false;
    bool looksLikeUtf8Logged_ = false;
    unsigned serviceId_ = 0;
    std::wstring shownText_;
    CaptionPtsClock captionClock_;
    CaptionSchedule schedule_;

    std::mutex streamMutex_;
    TsCaptionDemux demux_;
    std::deque<RawCaptionPes> rawPes_;
    std::uint64_t pcr90_ = 0;
    bool pcrValid_ = false;
    std::uint32_t seenEpoch_ = 0;

};

#ifdef TVTC_DIAGNOSTIC
void CPlugin::DiagLog(const std::wstring& text) {
    if (m_pApp != nullptr) m_pApp->AddLog((L"TVTCaptionDTVph diag: " + text).c_str());
}

void CPlugin::DiagGeometry() {
    HWND container = FindVideoContainer();
    RECT client = {};
    RECT screen = {};
    bool found = container != nullptr && GetClientRect(container, &client);
    if (found) {
        POINT origin = {0, 0};
        found = ClientToScreen(container, &origin) != FALSE;
        if (found) {
            screen = {origin.x + client.left, origin.y + client.top, origin.x + client.right, origin.y + client.bottom};
        }
    }
    const bool changed = !diagGeometryLogged_ || container != diagContainer_ ||
        (found && (!EqualRect(&screen, &diagScreenRect_) || !EqualRect(&client, &diagClientRect_)));
    if (!changed) return;
    wchar_t text[320] = {};
    if (found) {
        swprintf_s(text, L"video container found hwnd=%p visible=%d client=(%ld,%ld,%ld,%ld) screen=(%ld,%ld,%ld,%ld)",
            static_cast<void*>(container), IsWindowVisible(container) ? 1 : 0,
            client.left, client.top, client.right, client.bottom,
            screen.left, screen.top, screen.right, screen.bottom);
    } else {
        swprintf_s(text, L"video container not found");
    }
    diagGeometryLogged_ = true;
    diagContainer_ = found ? container : nullptr;
    diagClientRect_ = found ? client : RECT{};
    diagScreenRect_ = found ? screen : RECT{};
    DiagLog(text);
}

void CPlugin::DiagOverlay() {
    const bool visible = overlay_.Window() != nullptr && IsWindowVisible(overlay_.Window()) != FALSE;
    const bool updateOk = overlay_.LastUpdateSucceeded();
    const DWORD updateError = overlay_.LastUpdateError();
    const RECT rect = overlay_.Bounds();
    const bool changed = !diagOverlayLogged_ || visible != diagOverlayVisible_ ||
        (visible && (updateOk != diagOverlayOk_ || updateError != diagOverlayError_ || !EqualRect(&rect, &diagOverlayRect_)));
    if (!changed) return;
    wchar_t text[320] = {};
    if (visible) {
        swprintf_s(text, L"overlay visible=1 rect=(%ld,%ld,%ld,%ld) UpdateLayeredWindow=%d GetLastError=%lu",
            rect.left, rect.top, rect.right, rect.bottom, updateOk ? 1 : 0, updateError);
    } else {
        swprintf_s(text, L"overlay hidden");
    }
    diagOverlayLogged_ = true;
    diagOverlayVisible_ = visible;
    diagOverlayOk_ = updateOk;
    diagOverlayError_ = updateError;
    diagOverlayRect_ = rect;
    DiagLog(text);
}

void CPlugin::DiagPreview(bool value, const wchar_t* source) {
    if (diagPreviewLogged_ && diagPreviewValue_ == value) return;
    diagPreviewLogged_ = true;
    diagPreviewValue_ = value;
    DiagLog(std::wstring(L"preview ") + (value ? L"on" : L"off") + L" (" + source + L")");
}
#endif

bool CPlugin::GetPluginInfo(TVTest::PluginInfo* info) {
    if (info == nullptr) return false;
    info->Type = TVTest::PLUGIN_TYPE_NORMAL;
    // The host pre-marks ENABLEDEFAULT plugins enabled and skips EVENT_PLUGINENABLE.
    info->Flags = static_cast<TVTest::PluginFlag>(TVTest::PLUGIN_FLAG_HASSETTINGS);
    info->pszPluginName = L"ISDB-Tph Captions";
    info->pszCopyright = L"PBCNX";
    info->pszDescription = L"Plain Philippine captions for TVTest-PHL";
    return true;
}

bool CPlugin::Initialize() {
    iniPath_ = ModuleIniPath();
    LoadSettings();
    Gdiplus::GdiplusStartupInput input;
    if (Gdiplus::GdiplusStartup(&gdiplusToken_, &input, nullptr) != Gdiplus::Ok) return false;
    gdiplusStarted_ = true;
    brandLogo_ = LoadBrandLogo();
    if (!overlay_.Initialize(g_hinstDLL, m_pApp->GetAppWindow())) {
        brandLogo_.reset();
        Gdiplus::GdiplusShutdown(gdiplusToken_);
        gdiplusStarted_ = false;
        return false;
    }
    overlay_.SetTickCallback(&CPlugin::TimerCallback, this);
    overlay_.SetStyle(settings_.sizePercent, settings_.backgroundOpacity, settings_.position);
    UpdateCaptionState();
    m_pApp->RegisterCommand(ID_COMMAND_TOGGLE_CAPTIONS, L"TVTCaptionDTVph.ToggleCaptions", L"Show or hide captions");
    m_pApp->RegisterCommand(ID_COMMAND_SHOW_CAPTIONS, L"TVTCaptionDTVph.ShowCaptions", L"Show captions");
    m_pApp->RegisterCommand(ID_COMMAND_HIDE_CAPTIONS, L"TVTCaptionDTVph.HideCaptions", L"Hide captions");
    return m_pApp->SetEventCallback(EventCallback, this);
}

bool CPlugin::Finalize() {
    if (settingsDialog_ != nullptr && IsWindow(settingsDialog_)) {
        DestroyWindow(settingsDialog_);
        settingsDialog_ = nullptr;
    }
    if (active_.load()) SetEnabled(false);
    brandLogo_.reset();
    overlay_.Shutdown();
    if (gdiplusStarted_) {
        Gdiplus::GdiplusShutdown(gdiplusToken_);
        gdiplusStarted_ = false;
    }
    return true;
}

LRESULT CALLBACK CPlugin::EventCallback(UINT event, LPARAM lParam1, LPARAM lParam2, void* clientData) {
    return static_cast<CPlugin*>(clientData)->HandleEvent(event, lParam1, lParam2);
}

BOOL CALLBACK CPlugin::StreamCallback(BYTE* data, void* clientData) {
    CPlugin* self = static_cast<CPlugin*>(clientData);
    if (!self->active_.load() || data == nullptr) return TRUE;
#ifdef TVTC_DIAGNOSTIC
    if (!self->diagFirstPacket_.exchange(true)) {
        self->m_pApp->AddLog(L"TVTCaptionDTVph diag: stream callback received a packet");
    }
#endif
    bool pcrUpdated = false;
    std::uint64_t pcr = 0;
    std::lock_guard<std::mutex> lock(self->streamMutex_);
    std::vector<RawCaptionPes> complete = self->demux_.Feed(data, 188, pcrUpdated, pcr);
#ifdef TVTC_DIAGNOSTIC
    {
        const std::uint16_t captionPid = self->demux_.CaptionPid();
        if ((!self->diagCaptionPidKnown_ && captionPid != 0x1FFF) ||
            (self->diagCaptionPidKnown_ && captionPid != self->diagCaptionPid_)) {
            wchar_t text[160] = {};
            swprintf_s(text, L"TVTCaptionDTVph diag: caption PID changed to 0x%04X", captionPid);
            self->m_pApp->AddLog(text);
            self->diagCaptionPidKnown_ = captionPid != 0x1FFF;
            self->diagCaptionPid_ = captionPid;
        }
        if (!complete.empty() && !self->diagFirstPes_.exchange(true)) {
            wchar_t text[200] = {};
            swprintf_s(text, L"TVTCaptionDTVph diag: first PES size=%zu pts=%llu hasPts=%d",
                complete.front().data.size(),
                static_cast<unsigned long long>(complete.front().pts),
                complete.front().hasPts ? 1 : 0);
            self->m_pApp->AddLog(text);
        }
    }
#endif
    if (pcrUpdated) {
        self->pcr90_ = pcr & kPtsMask;
        self->pcrValid_ = true;
    }
    for (RawCaptionPes& pes : complete) self->rawPes_.push_back(std::move(pes));
    while (self->rawPes_.size() > 64) self->rawPes_.pop_front();
    return TRUE;
}

void CPlugin::TimerCallback(void* clientData) {
    static_cast<CPlugin*>(clientData)->OnTimer();
}

LRESULT CPlugin::HandleEvent(UINT event, LPARAM lParam1, LPARAM) {
    switch (event) {
    case TVTest::EVENT_PLUGINENABLE:
        return SetEnabled(lParam1 != 0) ? TRUE : FALSE;
    case TVTest::EVENT_PLUGINSETTINGS:
        ShowSettings(reinterpret_cast<HWND>(lParam1));
        return TRUE;
    case TVTest::EVENT_CHANNELCHANGE:
    case TVTest::EVENT_SERVICECHANGE:
    case TVTest::EVENT_SERVICEUPDATE:
        if (active_.load()) RefreshService();
        return TRUE;
    case TVTest::EVENT_FULLSCREENCHANGE:
        SyncOverlayOwner();
        overlay_.ClearBounds();
        return TRUE;
    case TVTest::EVENT_VIDEOFORMATCHANGE:
        overlay_.ClearBounds();
        return TRUE;
    case TVTest::EVENT_PREVIEWCHANGE:
        previewActive_ = lParam1 != 0;
#ifdef TVTC_DIAGNOSTIC
        DiagPreview(previewActive_, L"event");
#endif
        if (!previewActive_) {
            schedule_.Reset();
            captionClock_.Reset();
            captionVisible_ = false;
            overlay_.SetVisible(false);
            overlay_.Flush();
        }
        return TRUE;
    case TVTest::EVENT_COMMAND: {
        CaptionCommand command = CaptionCommand::Toggle;
        if (lParam1 == ID_COMMAND_SHOW_CAPTIONS) command = CaptionCommand::Show;
        else if (lParam1 == ID_COMMAND_HIDE_CAPTIONS) command = CaptionCommand::Hide;
        else if (lParam1 != ID_COMMAND_TOGGLE_CAPTIONS) return FALSE;
        SetCaptionsShown(CaptionShownAfter(settings_.enabled, command));
        return TRUE;
    }
    default:
        return FALSE;
    }
}

bool CPlugin::SetEnabled(bool enabled) {
    if (enabled) {
        if (active_.load()) return true;
        previewActive_ = m_pApp->GetPreview();
        active_.store(true);
        UpdateCaptionState();
#ifdef TVTC_DIAGNOSTIC
        diagFirstPacket_.store(false);
        diagFirstPes_.store(false);
        diagFirstTimer_ = false;
        diagFirstText_ = false;
        diagFirstVisible_ = false;
        diagServiceLogged_ = false;
        diagCaptionPidKnown_ = false;
        diagCaptionPid_ = 0x1FFF;
        diagPreviewLogged_ = false;
        diagGeometryLogged_ = false;
        diagContainer_ = nullptr;
        diagOverlayLogged_ = false;
        diagOverlayVisible_ = false;
        DiagLog(L"plugin enabled");
        DiagPreview(previewActive_, L"enable");
#endif
        SyncOverlayOwner();
        overlay_.SetStyle(settings_.sizePercent, settings_.backgroundOpacity, settings_.position);
        overlay_.SetVisible(false);
        overlay_.Flush();
        ResetCaptionState();
        if (!m_pApp->SetStreamCallback(0, StreamCallback, this)) {
            active_.store(false);
            UpdateCaptionState();
            return false;
        }
        RefreshService();
        SetTimer(overlay_.Window(), kTimerId, kTimerMs, nullptr);
        return true;
    }
    if (!active_.load()) return true;
    KillTimer(overlay_.Window(), kTimerId);
    m_pApp->SetStreamCallback(TVTest::STREAM_CALLBACK_REMOVE, StreamCallback);
    active_.store(false);
    UpdateCaptionState();
    std::lock_guard<std::mutex> lock(streamMutex_);
    rawPes_.clear();
    pcrValid_ = false;
    captionClock_.Reset();
    schedule_.Reset();
    decoder_.Reset();
    captionVisible_ = false;
    overlay_.SetText(L"");
    overlay_.SetVisible(false);
    overlay_.Flush();
#ifdef TVTC_DIAGNOSTIC
    DiagLog(L"plugin disabled");
#endif
    return true;
}

void CPlugin::LoadSettings() {
    settings_.enabled = GetPrivateProfileIntW(kSettingsSection, L"Enabled", 1, iniPath_.c_str()) != 0;
    settings_.sizePercent = static_cast<int>(GetPrivateProfileIntW(kSettingsSection, L"SizePercent", 100, iniPath_.c_str()));
    settings_.backgroundOpacity = static_cast<int>(GetPrivateProfileIntW(kSettingsSection, L"BackgroundOpacity", 60, iniPath_.c_str()));
    settings_.position = static_cast<int>(GetPrivateProfileIntW(kSettingsSection, L"Position", 7, iniPath_.c_str()));
    settings_.delayTenths = static_cast<int>(GetPrivateProfileIntW(kSettingsSection, L"DelayTenths", 0, iniPath_.c_str()));
    settings_.Clamp();
}

void CPlugin::SaveSettings() const {
    if (iniPath_.empty()) return;
    WritePrivateProfileStringW(kSettingsSection, L"Enabled", settings_.enabled ? L"1" : L"0", iniPath_.c_str());
    WritePrivateProfileStringW(kSettingsSection, L"SizePercent", std::to_wstring(settings_.sizePercent).c_str(), iniPath_.c_str());
    WritePrivateProfileStringW(kSettingsSection, L"BackgroundOpacity", std::to_wstring(settings_.backgroundOpacity).c_str(), iniPath_.c_str());
    WritePrivateProfileStringW(kSettingsSection, L"Position", std::to_wstring(settings_.position).c_str(), iniPath_.c_str());
    WritePrivateProfileStringW(kSettingsSection, L"DelayTenths", std::to_wstring(settings_.delayTenths).c_str(), iniPath_.c_str());
}

void CPlugin::SetCaptionsShown(bool shown) {
    settings_.enabled = shown;
    SaveSettings();
    if (!shown) {
        schedule_.Reset();
        captionClock_.Reset();
        captionVisible_ = false;
        overlay_.SetVisible(false);
        overlay_.Flush();
    }
    UpdateCaptionState();
}

void CPlugin::DrawBrandBlock(const DRAWITEMSTRUCT& item) const {
    if (item.hDC == nullptr) return;
    FillRect(item.hDC, &item.rcItem, GetSysColorBrush(COLOR_BTNFACE));
    UINT dpi = GetDpiForWindow(item.hwndItem);
    if (dpi == 0) dpi = 96;
    const float scale = static_cast<float>(dpi) / 96.0f;
    const float left = 0.0f;
    float top = 0.0f;
    Gdiplus::Graphics graphics(item.hDC);
    graphics.SetCompositingMode(Gdiplus::CompositingModeSourceOver);
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
    graphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
    graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
    if (brandLogo_ && brandLogo_->GetWidth() > 0) {
        const float logoWidth = 120.0f * scale;
        const float logoHeight = logoWidth * static_cast<float>(brandLogo_->GetHeight()) /
                                 static_cast<float>(brandLogo_->GetWidth());
        graphics.DrawImage(brandLogo_.get(), Gdiplus::RectF(left, top, logoWidth, logoHeight));
        top += logoHeight + 2.0f * scale;
    }
    Gdiplus::FontFamily family(L"Segoe UI");
    Gdiplus::Font nameFont(&family, 13.0f * scale, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::SolidBrush black(Gdiplus::Color(255, 0, 0, 0));
    graphics.DrawString(TVTCAPTIONDTVPH_BRAND_LINE_WIDE_STRING,
                        static_cast<INT>(std::wcslen(TVTCAPTIONDTVPH_BRAND_LINE_WIDE_STRING)),
                        &nameFont, Gdiplus::PointF(left, top), &black);
    top += nameFont.GetHeight(&graphics) + 1.0f * scale;
    Gdiplus::Font linkFont(&family, 11.0f * scale, Gdiplus::FontStyleUnderline, Gdiplus::UnitPixel);
    Gdiplus::SolidBrush linkBlue(Gdiplus::Color(255, 5, 99, 193));
    graphics.DrawString(TVTCAPTIONDTVPH_PUBLIC_URL_WIDE_STRING,
                        static_cast<INT>(std::wcslen(TVTCAPTIONDTVPH_PUBLIC_URL_WIDE_STRING)),
                        &linkFont, Gdiplus::PointF(left, top), &linkBlue);
}

void CPlugin::OpenPublicPage(HWND owner) const {
    ShellExecuteW(owner, L"open", TVTCAPTIONDTVPH_PUBLIC_URL_WIDE_STRING, nullptr, nullptr, SW_SHOWNORMAL);
}

INT_PTR CALLBACK CPlugin::SettingsDialogProc(HWND dialog, UINT message, WPARAM wParam, LPARAM lParam, void* clientData) {
    auto* self = static_cast<CPlugin*>(clientData);
    if (message == WM_INITDIALOG) {
        self->settingsDialog_ = dialog;
        for (int value = 50; value <= 200; value += 10) {
            const std::wstring label = std::to_wstring(value) + L"%";
            SendDlgItemMessageW(dialog, IDC_SET_SIZE, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
        }
        for (int value = 0; value <= 100; value += 10) {
            const std::wstring label = value == 0 ? L"0% (no box)" : std::to_wstring(value) + L"%";
            SendDlgItemMessageW(dialog, IDC_SET_BACKGROUND, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
        }
        static constexpr const wchar_t* positions[9] = {
            L"Top left", L"Top center", L"Top right",
            L"Middle left", L"Center", L"Middle right",
            L"Bottom left", L"Bottom center", L"Bottom right",
        };
        for (const wchar_t* label : positions) {
            SendDlgItemMessageW(dialog, IDC_SET_POSITION, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
        }
        for (int value = 0; value <= 100; ++value) {
            wchar_t label[32] = {};
            swprintf_s(label, L"%.1f s", value / 10.0);
            SendDlgItemMessageW(dialog, IDC_SET_DELAY, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
        }
        const auto sizeIndex = static_cast<WPARAM>(std::clamp((self->settings_.sizePercent - 50 + 5) / 10, 0, 15));
        const auto backgroundIndex = static_cast<WPARAM>(std::clamp((self->settings_.backgroundOpacity + 5) / 10, 0, 10));
        SendDlgItemMessageW(dialog, IDC_SET_SIZE, CB_SETCURSEL, sizeIndex, 0);
        SendDlgItemMessageW(dialog, IDC_SET_BACKGROUND, CB_SETCURSEL, backgroundIndex, 0);
        SendDlgItemMessageW(dialog, IDC_SET_POSITION, CB_SETCURSEL, static_cast<WPARAM>(self->settings_.position), 0);
        SendDlgItemMessageW(dialog, IDC_SET_DELAY, CB_SETCURSEL, static_cast<WPARAM>(self->settings_.delayTenths), 0);
        CheckDlgButton(dialog, IDC_SET_ENABLED, self->settings_.enabled ? BST_CHECKED : BST_UNCHECKED);
        return TRUE;
    }
    if (message == WM_DESTROY) {
        if (self != nullptr && self->settingsDialog_ == dialog) self->settingsDialog_ = nullptr;
        return FALSE;
    }
    if (message == WM_DRAWITEM && self != nullptr && wParam == IDC_VERSION) {
        self->DrawBrandBlock(*reinterpret_cast<const DRAWITEMSTRUCT*>(lParam));
        return TRUE;
    }
    if (message == WM_COMMAND) {
        if (LOWORD(wParam) == IDC_VERSION && HIWORD(wParam) == STN_CLICKED && self != nullptr) {
            self->OpenPublicPage(dialog);
            return TRUE;
        }
        if (LOWORD(wParam) == IDOK && self != nullptr) {
            const LRESULT size = SendDlgItemMessageW(dialog, IDC_SET_SIZE, CB_GETCURSEL, 0, 0);
            const LRESULT background = SendDlgItemMessageW(dialog, IDC_SET_BACKGROUND, CB_GETCURSEL, 0, 0);
            const LRESULT position = SendDlgItemMessageW(dialog, IDC_SET_POSITION, CB_GETCURSEL, 0, 0);
            const LRESULT delay = SendDlgItemMessageW(dialog, IDC_SET_DELAY, CB_GETCURSEL, 0, 0);
            if (size >= 0) self->settings_.sizePercent = 50 + static_cast<int>(size) * 10;
            if (background >= 0) self->settings_.backgroundOpacity = static_cast<int>(background) * 10;
            if (position >= 0) self->settings_.position = static_cast<int>(position);
            if (delay >= 0) self->settings_.delayTenths = static_cast<int>(delay);
            self->settings_.Clamp();
            self->overlay_.SetStyle(self->settings_.sizePercent, self->settings_.backgroundOpacity, self->settings_.position);
            self->SetCaptionsShown(IsDlgButtonChecked(dialog, IDC_SET_ENABLED) == BST_CHECKED);
            DestroyWindow(dialog);
            return TRUE;
        }
        if (LOWORD(wParam) == IDCANCEL) {
            DestroyWindow(dialog);
            return TRUE;
        }
    }
    return FALSE;
}

void CPlugin::ShowSettings(HWND owner) {
    if (settingsDialog_ != nullptr && IsWindow(settingsDialog_)) {
        ShowWindow(settingsDialog_, SW_SHOW);
        SetForegroundWindow(settingsDialog_);
        return;
    }
    TVTest::ShowDialogInfo info = {};
    info.Size = sizeof(info);
    info.Flags = TVTest::SHOW_DIALOG_FLAG_MODELESS | TVTest::SHOW_DIALOG_FLAG_DISABLE_DARK_MODE;
    info.hinst = g_hinstDLL;
    info.pszTemplate = MAKEINTRESOURCEW(IDD_SETTINGS);
    info.pMessageFunc = SettingsDialogProc;
    info.pClientData = this;
    info.hwndOwner = owner;
    const INT_PTR result = m_pApp->ShowDialog(&info);
    if (result != 0) {
        if (settingsDialog_ == nullptr) settingsDialog_ = reinterpret_cast<HWND>(result);
        ShowWindow(settingsDialog_, SW_SHOW);
        SetForegroundWindow(settingsDialog_);
    }
}

void CPlugin::ResetCaptionState() {
    {
        std::lock_guard<std::mutex> lock(streamMutex_);
        rawPes_.clear();
        pcrValid_ = false;
        demux_.Reset(0x1FFF, 0x1FFF);
        seenEpoch_ = demux_.Epoch();
    }
    decoder_.Reset();
    captionClock_.Reset();
    schedule_.Reset();
    unsupportedProfileLogged_ = false;
    outsidePhSetLogged_ = false;
    unmappedLogged_ = false;
    looksLikeUtf8Logged_ = false;
    captionVisible_ = false;
    shownText_.clear();
    overlay_.SetText(L"");
    overlay_.SetVisible(false);
    overlay_.Flush();
}

void CPlugin::SyncOverlayOwner() {
    HWND container = FindVideoContainer();
    HWND owner = container != nullptr ? GetAncestor(container, GA_ROOT) : nullptr;
    if (owner == nullptr) owner = m_pApp->GetAppWindow();
    if (owner == nullptr || owner == overlay_.Owner()) return;
    const HWND previousOwner = overlay_.Owner();
    if (!overlay_.SetOwner(owner)) return;
    if (active_.load()) SetTimer(overlay_.Window(), kTimerId, kTimerMs, nullptr);
#ifdef TVTC_DIAGNOSTIC
    wchar_t text[200] = {};
    swprintf_s(text, L"overlay owner changed old=%p new=%p fullscreen=%d",
        static_cast<void*>(previousOwner), static_cast<void*>(owner), m_pApp->GetFullscreen() ? 1 : 0);
    DiagLog(text);
#endif
}

void CPlugin::UpdateCaptionState() {
    overlay_.SetState(tvtc::CaptionStateValue(active_.load(), settings_.enabled));
}

void CPlugin::RefreshService() {
    TVTest::ServiceInfo2 info = {};
    info.Size = sizeof(info);
    info.Flags = TVTest::SERVICE_INFO2_FLAG_NONE;
    std::uint16_t pmtPid = 0x1FFF;
    std::uint16_t pcrPid = 0x1FFF;
    const bool haveServiceInfo = m_pApp->GetServiceInfo2(-1, &info);
    if (haveServiceInfo) {
        if (info.PMT_PID != 0xFFFF) pmtPid = info.PMT_PID;
        if (info.PCR_PID != 0xFFFF) pcrPid = info.PCR_PID;
        serviceId_ = info.ServiceID;
    }
#ifdef TVTC_DIAGNOSTIC
    if (!diagServiceLogged_ || diagHostInfoOk_ != haveServiceInfo || diagServiceId_ != info.ServiceID ||
        diagPmtPid_ != pmtPid || diagPcrPid_ != pcrPid) {
        wchar_t text[200] = {};
        swprintf_s(text, L"service refreshed ok=%d service=%u PMT=0x%04X PCR=0x%04X",
            haveServiceInfo ? 1 : 0, info.ServiceID, pmtPid, pcrPid);
        DiagLog(text);
        diagServiceLogged_ = true;
        diagHostInfoOk_ = haveServiceInfo;
        diagServiceId_ = info.ServiceID;
        diagPmtPid_ = pmtPid;
        diagPcrPid_ = pcrPid;
    }
#endif
    {
        std::lock_guard<std::mutex> lock(streamMutex_);
        demux_.Reset(pmtPid, pcrPid);
        rawPes_.clear();
        pcrValid_ = false;
        seenEpoch_ = demux_.Epoch();
    }
    decoder_.Reset();
    captionClock_.Reset();
    schedule_.Reset();
    unsupportedProfileLogged_ = false;
    outsidePhSetLogged_ = false;
    unmappedLogged_ = false;
    looksLikeUtf8Logged_ = false;
    captionVisible_ = false;
    shownText_.clear();
    overlay_.SetText(L"");
    overlay_.SetVisible(false);
    overlay_.ClearBounds();
    overlay_.Flush();
}

void CPlugin::UpdateOverlayBounds() {
    RECT rect = {};
    if (!previewActive_ || !settings_.enabled || !captionVisible_ || !GetVideoScreenRect(rect)) {
        overlay_.SetVisible(false);
        overlay_.ClearBounds();
        return;
    }
    overlay_.SetBounds(rect);
    overlay_.SetVisible(true);
}

void CPlugin::RefreshAlertObstacle() {
    RECT band = {};
    if (tvtc::FindVisibleAlertOverlay(GetCurrentProcessId(), &band)) overlay_.SetAlertBand(&band);
    else overlay_.SetAlertBand(nullptr);
}

HWND CPlugin::FindVideoContainer() {
    TVTest::HostInfo host = {};
    if (!m_pApp->GetHostInfo(&host) || host.pszAppName == nullptr) return nullptr;
    const std::wstring appName(host.pszAppName);
    HWND top = m_pApp->GetAppWindow();
    if (m_pApp->GetFullscreen()) {
        const std::wstring fullscreenClass = appName + L" Fullscreen";
        HWND candidate = nullptr;
        while ((candidate = FindWindowExW(nullptr, candidate, fullscreenClass.c_str(), nullptr)) != nullptr) {
            DWORD processId = 0;
            GetWindowThreadProcessId(candidate, &processId);
            if (processId == GetCurrentProcessId()) {
                top = candidate;
                break;
            }
        }
    }
    if (top == nullptr) return nullptr;
    ChildSearch search{appName + L" Video Container", nullptr};
    EnumChildWindows(top, ChildSearchProc, reinterpret_cast<LPARAM>(&search));
    return search.found;
}

bool CPlugin::GetVideoScreenRect(RECT& rect) {
    HWND container = FindVideoContainer();
    if (container == nullptr || !IsWindowVisible(container) || IsIconic(m_pApp->GetAppWindow())) return false;
    RECT client = {};
    if (!GetClientRect(container, &client)) return false;
    const double clientWidth = client.right - client.left;
    const double clientHeight = client.bottom - client.top;
    if (clientWidth <= 0 || clientHeight <= 0) return false;
    double aspect = 16.0 / 9.0;
    double crop = 1.0;
    TVTest::VideoInfo video = {};
    video.Size = sizeof(video);
    if (m_pApp->GetVideoInfo(&video)) {
        if (video.Height == 480 && video.YAspect * 4 == 3 * video.XAspect) {
            aspect = 4.0 / 3.0;
        } else if (video.XAspect > 0 && video.YAspect > 0) {
            aspect = static_cast<double>(video.XAspect) / video.YAspect;
        }
        if (video.Width > 0) {
            const int sourceWidth = video.SourceRect.right - video.SourceRect.left;
            if (sourceWidth > 0 && sourceWidth <= video.Width) crop = static_cast<double>(sourceWidth) / video.Width;
        }
    }
    double videoWidth = clientWidth;
    double videoHeight = clientHeight;
    double left = 0;
    double top = 0;
    if (clientWidth / clientHeight > aspect * crop) {
        videoWidth = clientHeight * aspect * crop;
        left = (clientWidth - videoWidth) / 2.0;
    } else {
        videoHeight = clientWidth / (aspect * crop);
        top = (clientHeight - videoHeight) / 2.0;
    }
    POINT origin = {0, 0};
    if (!ClientToScreen(container, &origin)) return false;
    rect.left = origin.x + static_cast<LONG>(left);
    rect.top = origin.y + static_cast<LONG>(top);
    rect.right = rect.left + static_cast<LONG>(videoWidth);
    rect.bottom = rect.top + static_cast<LONG>(videoHeight);
    return rect.right > rect.left && rect.bottom > rect.top;
}

void CPlugin::OnTimer() {
    if (!active_.load()) return;
    RefreshAlertObstacle();
#ifdef TVTC_DIAGNOSTIC
    if (!diagFirstTimer_) {
        diagFirstTimer_ = true;
        DiagLog(L"first timer tick");
    }
    DiagGeometry();
    DiagOverlay();
#endif
    if (!settings_.enabled || !previewActive_) {
        {
            std::lock_guard<std::mutex> lock(streamMutex_);
            rawPes_.clear();
            pcrValid_ = false;
        }
        schedule_.Reset();
        captionClock_.Reset();
        if (captionVisible_) captionVisible_ = false;
        overlay_.SetVisible(false);
        overlay_.Flush();
        return;
    }

    std::uint32_t epoch = 0;
    std::uint64_t now = 0;
    bool haveClock = false;
    std::deque<RawCaptionPes> incoming;
    {
        std::lock_guard<std::mutex> lock(streamMutex_);
        epoch = demux_.Epoch();
        now = pcr90_;
        haveClock = pcrValid_;
        incoming.swap(rawPes_);
    }
    if (epoch != seenEpoch_) {
        seenEpoch_ = epoch;
        decoder_.Reset();
        captionClock_.Reset();
        schedule_.Reset();
        captionVisible_ = false;
        shownText_.clear();
        overlay_.SetText(L"");
        overlay_.SetVisible(false);
    }
    if (!haveClock) {
        UpdateOverlayBounds();
        overlay_.Flush();
        return;
    }

    for (const RawCaptionPes& pes : incoming) {
        const DecodedStatement statement = decoder_.DecodePes(pes.data.data(), pes.data.size());
        if (!statement.statement) continue;
        if (!statement.supported) {
            if (!unsupportedProfileLogged_) {
                m_pApp->AddLog(L"TVTCaptionDTVph: an unsupported caption profile was ignored");
                unsupportedProfileLogged_ = true;
            }
            continue;
        }
        const std::wstring service = L" (service " + std::to_wstring(serviceId_) + L")";
        if (statement.signals.outsidePhSet && !outsidePhSetLogged_) {
            m_pApp->AddLog((L"TVTCaptionDTVph: caption character outside the PH set was shown" + service).c_str());
            outsidePhSetLogged_ = true;
        }
        if (statement.signals.unmapped && !unmappedLogged_) {
            m_pApp->AddLog((L"TVTCaptionDTVph: unmapped caption byte shown as U+FFFD" + service).c_str());
            unmappedLogged_ = true;
        }
        if (statement.signals.looksLikeUtf8 && !looksLikeUtf8Logged_) {
            m_pApp->AddLog((L"TVTCaptionDTVph: caption looks like UTF-8 but declared TCS=0" + service).c_str());
            looksLikeUtf8Logged_ = true;
        }
#ifdef TVTC_DIAGNOSTIC
        if (!diagFirstText_ && !statement.text.empty()) {
            diagFirstText_ = true;
            wchar_t text[200] = {};
            swprintf_s(text, L"first text decoded chars=%zu pts=%llu hasPts=%d now=%llu",
                statement.text.size(), static_cast<unsigned long long>(pes.pts), pes.hasPts ? 1 : 0,
                static_cast<unsigned long long>(now));
            DiagLog(text);
        }
#endif
        schedule_.Add(pes.hasPts ? captionClock_.Align(pes.pts, now) : now, statement.text);
    }

    const tvtc::ScheduleUpdate update = schedule_.Advance(now, settings_.delayTenths);
    if (update.changed) {
#ifdef TVTC_DIAGNOSTIC
        if (update.display.visible && !diagFirstVisible_) {
            diagFirstVisible_ = true;
            wchar_t text[200] = {};
            swprintf_s(text, L"schedule first made text visible chars=%zu now=%llu delayTenths=%d",
                update.display.text.size(), static_cast<unsigned long long>(now), settings_.delayTenths);
            DiagLog(text);
        }
#endif
        if (!update.display.visible) {
            captionVisible_ = false;
            shownText_.clear();
            overlay_.SetText(L"");
            overlay_.SetVisible(false);
        } else {
            if (shownText_ != update.display.text) {
                shownText_ = update.display.text;
                overlay_.SetText(shownText_);
            }
            captionVisible_ = true;
        }
    }
    UpdateOverlayBounds();
    overlay_.Flush();
#ifdef TVTC_DIAGNOSTIC
    DiagOverlay();
#endif
}

}

TVTest::CTVTestPlugin* CreatePluginClass() {
    return new CPlugin;
}
