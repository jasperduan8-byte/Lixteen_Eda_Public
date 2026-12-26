#pragma once

#include "kicad_wb/lixteen_mac_widgets.h"
#include "lixteen/cloud/cloud_account.h"

#include <wx/bitmap.h>
#include <wx/control.h>
#include <wx/panel.h>

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

class wxDC;
class wxGraphicsContext;
class wxTextCtrl;

namespace lixteen::wb
{

/// Decodes a safe data:image/(jpeg|png|webp);base64,... avatar string into a wxBitmap.
bool DecodeCloudAvatarBitmap(std::string_view aImageValue, wxBitmap& aOutBmp);

/// Center-crops and compresses a user-selected image file (PNG/JPG/WebP/BMP/GIF, <= 8 MB)
/// into a 160x160 square JPEG data URL (<= 32 KB) compatible with Lixteen Web & Browser.
bool CompressImageFileToAvatarDataUrl(const std::filesystem::path& aFilePath,
                                      std::string&                 aOutDataUrl,
                                      std::string*                 aErrOut = nullptr);

/// Paints an anti-aliased circular avatar (either photo clipped to circle or 135-deg gradient + initial).
void DrawCloudAvatarCircle(wxGraphicsContext&     aGc,
                           wxDC&                  aDc,
                           double                 aX,
                           double                 aY,
                           double                 aDiameter,
                           std::string_view       aDisplayName,
                           std::string_view       aEmail,
                           std::string_view       aImageValue,
                           const wxBitmap*        aCachedPhoto,
                           const MacThemePalette& aPal);

/// Paints an Apple-style guest circular placeholder avatar (soft neutral fill + vector UserAccount silhouette).
void DrawCloudGuestAvatarCircle(wxGraphicsContext&     aGc,
                                double                 aX,
                                double                 aY,
                                double                 aDiameter,
                                const MacThemePalette& aPal);

/// Standalone circular avatar control (used in Apple Account Hero, Profile Editor, and Popover).
class LixteenCloudAvatarWidget : public wxControl
{
public:
    LixteenCloudAvatarWidget(wxWindow* aParent, int aDiameterDip = 40);

    void SetProfile(const std::string& aDisplayName,
                    const std::string& aEmail,
                    const std::string& aImageValue);
    void SetGuestPlaceholder(bool aGuest);
    void SetShowEditOverlay(bool aShow);
    void SetOnClick(std::function<void()> aFn);

protected:
    wxSize DoGetBestSize() const override;

private:
    void onPaint(wxPaintEvent& aEvt);

    int                   m_diameterDip = 40;
    bool                  m_guestMode   = false;
    bool                  m_editOverlay = false;
    std::string           m_displayName;
    std::string           m_email;
    std::string           m_imageValue;
    std::string           m_cachedPhotoKey;
    wxBitmap              m_cachedPhoto;
    bool                  m_hovered = false;
    std::function<void()> m_onClick;
};

/// 8-swatch horizontal circular gradient preset selector matching Lixteen Web & Browser 1:1.
class LixteenAvatarPresetPicker : public wxControl
{
public:
    explicit LixteenAvatarPresetPicker(wxWindow* aParent);

    void SetSelectedPreset(const std::string& aPresetId);
    void SetOnSelected(std::function<void(const std::string&)> aFn);

protected:
    wxSize DoGetBestSize() const override;

private:
    int  hitTestSwatch(const wxPoint& aPt) const;
    void onPaint(wxPaintEvent& aEvt);

    std::string                               m_selectedId;
    int                                       m_hoverIdx = -1;
    std::function<void(const std::string&)>   m_onSelected;
};

/// Browser-style account button showing circular user avatar + bottom-right sync dot + optional name.
class LixteenTopbarAvatarButton : public wxControl
{
public:
    enum class SyncDotTone
    {
        Hidden = 0,
        SyncedGreen,
        SyncingBlue,
        ConflictAmber
    };

    LixteenTopbarAvatarButton(wxWindow* aParent, bool aCapsuleStyle = false);

    void SetSignedOut(bool aShowLabel = true, const std::string& aLabelUtf8 = "登录");
    void SetSignedIn(const std::string& aDisplayName,
                     const std::string& aEmail,
                     const std::string& aImageValue,
                     SyncDotTone        aDotTone,
                     bool               aShowNameLabel = true,
                     const std::string& aSuffixUtf8    = {});
    void SetActive(bool aActive);
    void ApplyTheme(bool aDark);
    void HandleDpiChanged();
    void SetOnClick(std::function<void()> aFn);

protected:
    wxSize DoGetBestSize() const override;

private:
    void recomputeBestSize();
    void onPaint(wxPaintEvent& aEvt);

    bool                  m_capsuleStyle = false;
    bool                  m_signedIn     = false;
    bool                  m_showLabel    = true;
    bool                  m_active       = false;
    bool                  m_hovered      = false;
    bool                  m_pressed      = false;
    SyncDotTone           m_dotTone      = SyncDotTone::Hidden;
    std::string           m_displayName;
    std::string           m_email;
    std::string           m_imageValue;
    std::string           m_labelUtf8;
    std::string           m_cachedPhotoKey;
    wxBitmap              m_cachedPhoto;
    wxSize                m_bestSize;
    std::function<void()> m_onClick;
};

/**
 * Apple Sequoia rounded password input box with an embedded right-side Eye toggle
 * button to reveal or hide the password in place (zero-flicker Win32 EM_SETPASSWORDCHAR).
 */
class LixteenPasswordBox : public wxPanel
{
public:
    LixteenPasswordBox(wxWindow*       aParent,
                       const wxString& aHint        = wxEmptyString,
                       int             aMinWidthDip = 180);

    wxTextCtrl* Input() const;
    wxString    GetValue() const;
    void        Clear();
    void        SetHint(const wxString& aHint);
    void        SetRevealed(bool aRevealed);
    bool        IsRevealed() const { return m_revealed; }

private:
    class EyeToggleBtn;

    void onPaint(wxPaintEvent& aEvt);

    wxTextCtrl*   m_input       = nullptr;
#ifndef _WIN32
    wxTextCtrl*   m_plainInput  = nullptr;
    bool          m_syncingText = false;
#endif
    EyeToggleBtn* m_eyeBtn      = nullptr;
    bool          m_revealed    = false;
    bool          m_focused     = false;
    unsigned int  m_maskChar    = 0x25CFu;  // Native Win32 bullet '●'
};

}  // namespace lixteen::wb
