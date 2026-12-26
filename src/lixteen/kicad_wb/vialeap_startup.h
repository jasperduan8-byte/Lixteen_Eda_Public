#pragma once

#include <lixteen_theme_bridge.h>
#include <wx/dcclient.h>
#include <wx/frame.h>
#include <wx/image.h>
#include <wx/mstream.h>
#include <wx/stdpaths.h>
#include <wx/weakref.h>

#include <filesystem>

#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#endif

namespace lixteen::wb
{
// A non-activating, non-topmost window. Never block the event loop on a timer or
// pump arbitrary application events before the manager is ready.
class ViaLeapStartup
{
public:
    ViaLeapStartup() = default;
    ViaLeapStartup(const ViaLeapStartup&) = delete;
    ViaLeapStartup& operator=(const ViaLeapStartup&) = delete;
    ~ViaLeapStartup() { Finish(); }

    void Begin(LIXTEEN_THEME_MODE mode)
    {
        if (m_window || !wxImage::FindHandler(wxBITMAP_TYPE_PNG))
            return;

        wxImage art;
#ifdef __WXMSW__
        const wchar_t* key = mode == LIXTEEN_THEME_MODE::DARK ? L"VIALEAP_DARK" :
                             mode == LIXTEEN_THEME_MODE::EYECARE ? L"VIALEAP_EYECARE" : L"VIALEAP_LIGHT";
        const HMODULE exe = ::GetModuleHandleW(nullptr);
        const HRSRC resource = ::FindResourceW(exe, key, RT_RCDATA);
        if (!resource)
            return;

        const void* bytes = ::LockResource(::LoadResource(exe, resource));
        const DWORD count = ::SizeofResource(exe, resource);
        if (!bytes || !count)
            return;

        wxMemoryInputStream stream(bytes, count);
        art.LoadFile(stream, wxBITMAP_TYPE_PNG);
#elif defined(__WXOSX__)
        const char* fileName = mode == LIXTEEN_THEME_MODE::DARK ? "start-dark.png" :
                               mode == LIXTEEN_THEME_MODE::EYECARE ? "start-eyecare.png" : "start-light.png";
        const std::filesystem::path exeDir =
            std::filesystem::path(wxStandardPaths::Get().GetExecutablePath().wc_str()).parent_path();
        const std::filesystem::path candidates[] = {
            exeDir.parent_path() / "SharedSupport" / "brand" / fileName,
            exeDir.parent_path() / "Resources" / "brand" / fileName,
            exeDir / "brand" / fileName,
        };
        std::error_code ec;
        for (const auto& p : candidates)
        {
            if (std::filesystem::is_regular_file(p, ec) && !ec)
            {
                if (art.LoadFile(wxString::FromUTF8(p.string()), wxBITMAP_TYPE_PNG) && art.IsOk())
                    break;
            }
        }
#endif
        if (!art.IsOk())
            return;

        auto* win = new wxFrame(nullptr, wxID_ANY, wxS("ViaLeap"), wxDefaultPosition, wxDefaultSize,
                                wxFRAME_NO_TASKBAR | wxBORDER_NONE);
        m_window = win;
        win->SetName(wxS("LixteenSkipTheme"));
        const wxSize size = win->FromDIP(wxSize(580, 330));
        win->SetClientSize(size);
        win->CentreOnScreen();
        const wxBitmap picture(art.Scale(size.x, size.y, wxIMAGE_QUALITY_HIGH));
        const auto ink = LixteenGetUiPalette(mode).textPrimary;
        const auto accent = mode == LIXTEEN_THEME_MODE::DARK ? wxColour(255, 218, 38) :
                            mode == LIXTEEN_THEME_MODE::EYECARE ? wxColour(181, 140, 34) :
                                                                   wxColour(216, 165, 0);
        win->SetBackgroundStyle(wxBG_STYLE_PAINT);
        // The handler owns its data even if wx defers window destruction.
        win->Bind(wxEVT_PAINT, [win, picture, ink, accent](wxPaintEvent&)
        {
            wxPaintDC dc(win);
            dc.DrawBitmap(picture, 0, 0, false);
            dc.SetTextForeground(ink);
            dc.SetFont(LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BODY_PRIMARY));
            dc.DrawText(wxString::FromUTF8("跃迁   /   原理图与 PCB 设计"), win->FromDIP(wxPoint(39, 123)));
            dc.SetFont(LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BODY_SECONDARY));
            dc.DrawText(win->GetLabel(), win->FromDIP(wxPoint(39, 265)));
            dc.SetPen(wxPen(accent, win->FromDIP(3)));
            dc.DrawLine(win->FromDIP(wxPoint(39, 297)), win->FromDIP(wxPoint(249, 297)));
        });
        win->SetLabel(wxString::FromUTF8("正在启动 ViaLeap…"));
        win->ShowWithoutActivating();
        win->Update();
    }

    void Status(const char* text)
    {
        if (m_window)
        {
            m_window->SetLabel(wxString::FromUTF8(text));
            m_window->Refresh(false);
            m_window->Update();
        }
    }

    void Finish()
    {
        if (m_window)
        {
            m_window->Hide();
            m_window->Destroy();
            m_window = nullptr;
        }
    }

private:
    wxWeakRef<wxFrame> m_window;
};
} // namespace lixteen::wb
