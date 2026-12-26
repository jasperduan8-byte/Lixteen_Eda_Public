#include "kicad_wb/cloud/lixteen_cloud_avatar_widgets.h"

#include "kicad_wb/lixteen_wx_util.h"
#include "lixteen/cloud/cloud_sync.h"
#include "lixteen/util/str.h"

#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/image.h>
#include <wx/mstream.h>
#include <wx/sizer.h>
#include <wx/textctrl.h>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wincodec.h>
#pragma comment(lib, "windowscodecs.lib")
#elif defined(__WXOSX__)
#include "kicad_wb/lixteen_macos_embed.h"
#endif

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <memory>
#include <vector>

namespace lixteen::wb
{
namespace
{

using namespace lixteen::cloud;

constexpr size_t kMaxAvatarInputBytes = 8 * 1024 * 1024;  // 8 MB
constexpr size_t kMaxAvatarOutBytes   = 32 * 1024;        // 32 KB target (matches Lixteen Browser)
constexpr int    kAvatarSizePx        = 160;

wxColour RgbToColour(std::uint32_t aRgb)
{
    return wxColour(static_cast<unsigned char>((aRgb >> 16) & 0xFF),
                    static_cast<unsigned char>((aRgb >> 8) & 0xFF),
                    static_cast<unsigned char>(aRgb & 0xFF));
}

#ifdef _WIN32
bool DecodeImageBytesViaWic(const std::vector<std::uint8_t>& aBytes, wxImage& aOutImg)
{
    if (aBytes.empty()) return false;
    HRESULT hrInit = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool needUninit = SUCCEEDED(hrInit);

    bool ok = false;
    IWICImagingFactory* factory = nullptr;
    if (SUCCEEDED(::CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                     IID_PPV_ARGS(&factory))) &&
        factory)
    {
        HGLOBAL hMem = ::GlobalAlloc(GMEM_MOVEABLE, aBytes.size());
        if (hMem)
        {
            if (void* ptr = ::GlobalLock(hMem))
            {
                std::memcpy(ptr, aBytes.data(), aBytes.size());
                ::GlobalUnlock(hMem);
            }
            IStream* stream = nullptr;
            if (SUCCEEDED(::CreateStreamOnHGlobal(hMem, TRUE, &stream)) && stream)
            {
                IWICBitmapDecoder* decoder = nullptr;
                if (SUCCEEDED(factory->CreateDecoderFromStream(
                        stream, nullptr, WICDecodeMetadataCacheOnLoad, &decoder)) &&
                    decoder)
                {
                    IWICBitmapFrameDecode* frame = nullptr;
                    if (SUCCEEDED(decoder->GetFrame(0, &frame)) && frame)
                    {
                        IWICFormatConverter* conv = nullptr;
                        if (SUCCEEDED(factory->CreateFormatConverter(&conv)) && conv)
                        {
                            if (SUCCEEDED(conv->Initialize(
                                    frame, GUID_WICPixelFormat32bppRGBA,
                                    WICBitmapDitherTypeNone, nullptr, 0.0,
                                    WICBitmapPaletteTypeCustom)))
                            {
                                UINT w = 0, h = 0;
                                if (SUCCEEDED(conv->GetSize(&w, &h)) && w > 0 && h > 0 &&
                                    w <= 4096 && h <= 4096)
                                {
                                    std::vector<std::uint8_t> rgba(static_cast<size_t>(w) * h * 4);
                                    if (SUCCEEDED(conv->CopyPixels(
                                            nullptr, w * 4,
                                            static_cast<UINT>(rgba.size()), rgba.data())))
                                    {
                                        wxImage img(static_cast<int>(w), static_cast<int>(h), false);
                                        img.InitAlpha();
                                        unsigned char* rgbDst   = img.GetData();
                                        unsigned char* alphaDst = img.GetAlpha();
                                        const size_t   pxCount  = static_cast<size_t>(w) * h;
                                        for (size_t i = 0; i < pxCount; ++i)
                                        {
                                            rgbDst[i * 3 + 0] = rgba[i * 4 + 0];
                                            rgbDst[i * 3 + 1] = rgba[i * 4 + 1];
                                            rgbDst[i * 3 + 2] = rgba[i * 4 + 2];
                                            alphaDst[i]       = rgba[i * 4 + 3];
                                        }
                                        aOutImg = std::move(img);
                                        ok      = true;
                                    }
                                }
                            }
                            conv->Release();
                        }
                        frame->Release();
                    }
                    decoder->Release();
                }
                stream->Release();
            }
            else
            {
                ::GlobalFree(hMem);
            }
        }
        factory->Release();
    }

    if (needUninit) ::CoUninitialize();
    return ok;
}
#elif defined(__WXOSX__)
bool DecodeImageBytesViaMacOs(const std::vector<std::uint8_t>& aBytes, wxImage& aOutImg)
{
    if (aBytes.empty()) return false;
    int                       w = 0;
    int                       h = 0;
    std::vector<std::uint8_t> rgba;
    if (!LixteenMacDecodeImageBytesToRgba(aBytes.data(), aBytes.size(), w, h, rgba) ||
        w <= 0 || h <= 0 || w > 4096 || h > 4096 ||
        rgba.size() < static_cast<size_t>(w) * static_cast<size_t>(h) * 4)
    {
        return false;
    }
    wxImage img(w, h, false);
    img.InitAlpha();
    unsigned char* rgbDst   = img.GetData();
    unsigned char* alphaDst = img.GetAlpha();
    const size_t   pxCount  = static_cast<size_t>(w) * static_cast<size_t>(h);
    for (size_t i = 0; i < pxCount; ++i)
    {
        rgbDst[i * 3 + 0] = rgba[i * 4 + 0];
        rgbDst[i * 3 + 1] = rgba[i * 4 + 1];
        rgbDst[i * 3 + 2] = rgba[i * 4 + 2];
        alphaDst[i]       = rgba[i * 4 + 3];
    }
    aOutImg = std::move(img);
    return aOutImg.IsOk();
}
#endif

/// Applies a silky-smooth 1.25 px anti-aliased circular alpha mask to a square wxImage
/// so wxGraphicsContext::DrawBitmap renders a crisp circular avatar at any size/DPI.
void ApplyCircularAlphaMask(wxImage& aImg)
{
    if (!aImg.IsOk() || aImg.GetWidth() <= 0 || aImg.GetHeight() <= 0) return;
    const int side = std::min(aImg.GetWidth(), aImg.GetHeight());
    if (aImg.GetWidth() != aImg.GetHeight())
    {
        aImg = aImg.GetSubImage(wxRect((aImg.GetWidth() - side) / 2, (aImg.GetHeight() - side) / 2, side, side));
    }
    if (!aImg.HasAlpha())
    {
        aImg.InitAlpha();
        std::memset(aImg.GetAlpha(), 255, static_cast<size_t>(side) * side);
    }
    unsigned char* alpha = aImg.GetAlpha();
    const double   cx    = (side - 1) * 0.5;
    const double   cy    = (side - 1) * 0.5;
    const double   r     = side * 0.5 - 0.5;
    const double   aa    = 1.25;
    for (int y = 0; y < side; ++y)
    {
        const double dy = static_cast<double>(y) - cy;
        for (int x = 0; x < side; ++x)
        {
            const double dx   = static_cast<double>(x) - cx;
            const double dist = std::hypot(dx, dy);
            double       cov  = 1.0;
            if (dist >= r + aa)
                cov = 0.0;
            else if (dist > r - aa)
                cov = std::clamp((r + aa - dist) / (2.0 * aa), 0.0, 1.0);
            const size_t idx = static_cast<size_t>(y) * side + static_cast<size_t>(x);
            alpha[idx]       = static_cast<unsigned char>(std::lround(alpha[idx] * cov));
        }
    }
}

}  // namespace

bool DecodeCloudAvatarBitmap(std::string_view aImageValue, wxBitmap& aOutBmp)
{
    aOutBmp = wxNullBitmap;
    if (!IsSafeCloudAvatarDataUrl(aImageValue)) return false;

    const size_t comma = aImageValue.find(',');
    if (comma == std::string_view::npos || comma + 1 >= aImageValue.size()) return false;

    std::vector<std::uint8_t> raw;
    if (!Base64Decode(aImageValue.substr(comma + 1), raw) || raw.empty()) return false;

    wxImage    img;
    const bool isWebp = (aImageValue.rfind("data:image/webp;base64,", 0) == 0);
    if (!isWebp)
    {
        wxLogNull           suppressLog;
        wxMemoryInputStream mis(raw.data(), raw.size());
        const wxBitmapType  type = (aImageValue.rfind("data:image/png;base64,", 0) == 0)
                                       ? wxBITMAP_TYPE_PNG
                                       : wxBITMAP_TYPE_JPEG;
        if (img.LoadFile(mis, type) && img.IsOk())
        {
            ApplyCircularAlphaMask(img);
            aOutBmp = wxBitmap(img);
            return aOutBmp.IsOk();
        }
    }

#ifdef _WIN32
    if (DecodeImageBytesViaWic(raw, img) && img.IsOk())
    {
        ApplyCircularAlphaMask(img);
        aOutBmp = wxBitmap(img);
        return aOutBmp.IsOk();
    }
#elif defined(__WXOSX__)
    if (DecodeImageBytesViaMacOs(raw, img) && img.IsOk())
    {
        ApplyCircularAlphaMask(img);
        aOutBmp = wxBitmap(img);
        return aOutBmp.IsOk();
    }
#endif
    return false;
}

bool CompressImageFileToAvatarDataUrl(const std::filesystem::path& aFilePath,
                                      std::string&                 aOutDataUrl,
                                      std::string*                 aErrOut)
{
    aOutDataUrl.clear();
    std::error_code ec;
    const auto      fSize = std::filesystem::file_size(aFilePath, ec);
    if (ec || fSize == 0)
    {
        if (aErrOut) *aErrOut = "无法读取所选图片文件。";
        return false;
    }
    if (fSize > kMaxAvatarInputBytes)
    {
        if (aErrOut) *aErrOut = "所选图片超过 8 MB，请换一张较小的图片。";
        return false;
    }

    std::ifstream ifs(aFilePath, std::ios::binary);
    if (!ifs.is_open())
    {
        if (aErrOut) *aErrOut = "无法打开图片文件。";
        return false;
    }
    std::vector<std::uint8_t> raw(static_cast<size_t>(fSize));
    ifs.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(raw.size()));
    if (!ifs)
    {
        if (aErrOut) *aErrOut = "读取图片文件失败。";
        return false;
    }

    wxImage src;
    {
        wxLogNull           suppressLog;
        wxMemoryInputStream mis(raw.data(), raw.size());
        src.LoadFile(mis, wxBITMAP_TYPE_ANY);
    }
#ifdef _WIN32
    if (!src.IsOk())
    {
        DecodeImageBytesViaWic(raw, src);
    }
#elif defined(__WXOSX__)
    if (!src.IsOk())
    {
        DecodeImageBytesViaMacOs(raw, src);
    }
#endif
    if (!src.IsOk() || src.GetWidth() <= 0 || src.GetHeight() <= 0)
    {
        if (aErrOut) *aErrOut = "不支持的图片格式，请选择 PNG、JPG、WebP 或 BMP 图片。";
        return false;
    }

    // Center-crop to square and flatten alpha onto white for clean JPEG encoding
    const int side = std::min(src.GetWidth(), src.GetHeight());
    const int sx   = (src.GetWidth() - side) / 2;
    const int sy   = (src.GetHeight() - side) / 2;
    wxImage   sq   = src.GetSubImage(wxRect(sx, sy, side, side));
    if (sq.GetWidth() != kAvatarSizePx || sq.GetHeight() != kAvatarSizePx)
    {
        sq.Rescale(kAvatarSizePx, kAvatarSizePx, wxIMAGE_QUALITY_HIGH);
    }
    if (sq.HasAlpha())
    {
        // Composite onto soft neutral light surface so transparent PNG logos look crisp
        unsigned char* rgb   = sq.GetData();
        unsigned char* alpha = sq.GetAlpha();
        const size_t   n     = static_cast<size_t>(sq.GetWidth()) * sq.GetHeight();
        for (size_t i = 0; i < n; ++i)
        {
            const unsigned int a = alpha[i];
            const unsigned int inv = 255u - a;
            rgb[i * 3 + 0] = static_cast<unsigned char>((rgb[i * 3 + 0] * a + 245u * inv) / 255u);
            rgb[i * 3 + 1] = static_cast<unsigned char>((rgb[i * 3 + 1] * a + 247u * inv) / 255u);
            rgb[i * 3 + 2] = static_cast<unsigned char>((rgb[i * 3 + 2] * a + 250u * inv) / 255u);
        }
        sq.ClearAlpha();
    }

    for (int quality : {86, 74, 62, 50, 38})
    {
        wxMemoryOutputStream mos;
        sq.SetOption(wxIMAGE_OPTION_QUALITY, quality);
        if (!sq.SaveFile(mos, wxBITMAP_TYPE_JPEG)) continue;

        const size_t len = mos.GetLength();
        if (len == 0 || len > kMaxAvatarOutBytes) continue;

        std::vector<std::uint8_t> jpgBytes(len);
        mos.CopyTo(jpgBytes.data(), len);
        const std::string dataUrl = "data:image/jpeg;base64," + Base64Encode(jpgBytes);
        if (dataUrl.size() <= kMaxCloudAvatarDataUrlLength && IsSafeCloudAvatarDataUrl(dataUrl))
        {
            aOutDataUrl = dataUrl;
            return true;
        }
    }

    if (aErrOut) *aErrOut = "头像压缩后体积仍超限，请更换更简洁的图片。";
    return false;
}

void DrawCloudAvatarCircle(wxGraphicsContext&     aGc,
                           wxDC&                  aDc,
                           double                 aX,
                           double                 aY,
                           double                 aDiameter,
                           std::string_view       aDisplayName,
                           std::string_view       aEmail,
                           std::string_view       aImageValue,
                           const wxBitmap*        aCachedPhoto,
                           const MacThemePalette& aPal)
{
    const double d  = std::max(12.0, aDiameter);
    const double r  = d * 0.5;
    const double cx = aX + r;
    const double cy = aY + r;

    if (aCachedPhoto && aCachedPhoto->IsOk())
    {
        // Photo bitmap already has a silky-smooth anti-aliased circular alpha mask from DecodeCloudAvatarBitmap
        aGc.DrawBitmap(*aCachedPhoto, aX, aY, d, d);

        aGc.SetBrush(*wxTRANSPARENT_BRUSH);
        aGc.SetPen(aGc.CreatePen(wxGraphicsPenInfo(
            aPal.dark ? wxColour(255, 255, 255, 42) : wxColour(15, 23, 42, 30), 1.0)));
        aGc.DrawEllipse(aX + 0.5, aY + 0.5, d - 1.0, d - 1.0);
        return;
    }

    // 135-degree curated gradient preset (default ocean/aurora matching Lixteen Browser)
    const CloudAvatarPreset* preset = ResolveCloudAvatarPreset(aImageValue);
    const wxColour           cStart = preset ? RgbToColour(preset->start_rgb) : wxColour(37, 99, 235);
    const wxColour           cEnd   = preset ? RgbToColour(preset->end_rgb) : wxColour(6, 182, 212);

    aGc.SetPen(*wxTRANSPARENT_PEN);
    aGc.SetBrush(aGc.CreateLinearGradientBrush(aX, aY, aX + d, aY + d, cStart, cEnd));
    aGc.DrawEllipse(aX, aY, d, d);

    const std::string initial = ExtractAvatarInitialUtf8(aDisplayName, aEmail);
    const wxString    wInit   = wxString::FromUTF8(initial);
    const double      ptSz    = std::clamp(d * 0.42, 8.5, 28.0);
    wxFont            f       = LixteenMakeUiFont(wxFONTWEIGHT_BOLD, 0.0);
    f.SetPixelSize(wxSize(0, static_cast<int>(std::lround(ptSz * 1.15))));

    aGc.SetFont(f, wxColour(255, 255, 255));
    double tw = 0.0, th = 0.0, desc = 0.0, ext = 0.0;
    aGc.GetTextExtent(wInit, &tw, &th, &desc, &ext);
    if (tw <= 0.0 || th <= 0.0)
    {
        aDc.SetFont(f);
        int itw = 0, ith = 0;
        aDc.GetTextExtent(wInit, &itw, &ith);
        tw = static_cast<double>(itw);
        th = static_cast<double>(ith);
    }
    aGc.DrawText(wInit, cx - tw * 0.5, cy - th * 0.5);
}

void DrawCloudGuestAvatarCircle(wxGraphicsContext&     aGc,
                                double                 aX,
                                double                 aY,
                                double                 aDiameter,
                                const MacThemePalette& aPal)
{
    const double d = std::max(14.0, aDiameter);
    const wxColour bg = aPal.dark ? wxColour(60, 66, 78) : wxColour(226, 232, 240);
    const wxColour fg = aPal.dark ? wxColour(203, 213, 225) : wxColour(100, 116, 139);
    aGc.SetPen(*wxTRANSPARENT_PEN);
    aGc.SetBrush(aGc.CreateBrush(wxBrush(bg)));
    aGc.DrawEllipse(aX, aY, d, d);

    const double ico = d * 0.52;
    DrawMacVectorIcon(aGc, MacIconId::UserAccount,
                      aX + (d - ico) * 0.5, aY + (d - ico) * 0.5,
                      ico, fg, std::clamp(d * 0.045, 1.4, 2.2));
}

// ============================================================================
// LixteenCloudAvatarWidget
// ============================================================================

LixteenCloudAvatarWidget::LixteenCloudAvatarWidget(wxWindow* aParent, int aDiameterDip)
    : wxControl(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER)
    , m_diameterDip(std::clamp(aDiameterDip, 20, 96))
{
    SetName(wxS("LixteenSkipTheme"));
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    const wxSize sz(FromDIP(m_diameterDip + 4), FromDIP(m_diameterDip + 4));
    SetMinSize(sz);
    SetMaxSize(sz);

    Bind(wxEVT_PAINT, &LixteenCloudAvatarWidget::onPaint, this);
    Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
    Bind(wxEVT_ENTER_WINDOW, [this](wxMouseEvent&)
    {
        m_hovered = true;
        if (m_onClick) Refresh(false);
    });
    Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent&)
    {
        m_hovered = false;
        if (m_onClick) Refresh(false);
    });
    Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent&)
    {
        if (m_onClick) m_onClick();
    });
}

void LixteenCloudAvatarWidget::SetProfile(const std::string& aDisplayName,
                                          const std::string& aEmail,
                                          const std::string& aImageValue)
{
    m_guestMode   = false;
    m_displayName = aDisplayName;
    m_email       = aEmail;
    m_imageValue  = aImageValue;
    if (m_cachedPhotoKey != m_imageValue)
    {
        m_cachedPhotoKey = m_imageValue;
        m_cachedPhoto    = wxNullBitmap;
        if (IsSafeCloudAvatarDataUrl(m_imageValue))
        {
            DecodeCloudAvatarBitmap(m_imageValue, m_cachedPhoto);
        }
    }
    Refresh(false);
}

void LixteenCloudAvatarWidget::SetGuestPlaceholder(bool aGuest)
{
    if (m_guestMode != aGuest)
    {
        m_guestMode = aGuest;
        Refresh(false);
    }
}

void LixteenCloudAvatarWidget::SetShowEditOverlay(bool aShow)
{
    if (m_editOverlay != aShow)
    {
        m_editOverlay = aShow;
        Refresh(false);
    }
}

void LixteenCloudAvatarWidget::SetOnClick(std::function<void()> aFn)
{
    m_onClick = std::move(aFn);
    SetCursor(m_onClick ? wxCursor(wxCURSOR_HAND) : wxCursor(wxCURSOR_ARROW));
}

wxSize LixteenCloudAvatarWidget::DoGetBestSize() const
{
    return wxSize(FromDIP(m_diameterDip + 4), FromDIP(m_diameterDip + 4));
}

void LixteenCloudAvatarWidget::onPaint(wxPaintEvent&)
{
    wxAutoBufferedPaintDC dc(this);
    const wxSize          sz  = GetClientSize();
    const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
    const wxColour        bg  = GetParent() ? GetParent()->GetBackgroundColour() : pal.cardBg;
    dc.SetBackground(wxBrush(bg));
    dc.Clear();

    std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
    if (!gc) return;
    gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

    const double d = static_cast<double>(std::min(sz.x, sz.y)) - 4.0;
    const double x = (sz.x - d) * 0.5;
    const double y = (sz.y - d) * 0.5;
    if (m_guestMode)
    {
        DrawCloudGuestAvatarCircle(*gc, x, y, d, pal);
    }
    else
    {
        DrawCloudAvatarCircle(*gc, dc, x, y, d, m_displayName, m_email, m_imageValue,
                              m_cachedPhoto.IsOk() ? &m_cachedPhoto : nullptr, pal);
    }

    // Apple Sequoia System Settings avatar hover overlay ("编辑" bottom circular segment)
    if (m_hovered && m_onClick && !m_guestMode)
    {
        if (m_editOverlay && d >= FromDIP(48))
        {
            constexpr double kPi    = 3.14159265358979323846;
            const double     r      = d * 0.5;
            const double     cx     = x + r;
            const double     cy     = y + r;
            const double     ang    = 0.42;  // bottom ~30% chord segment
            wxGraphicsPath   chord  = gc->CreatePath();
            chord.AddArc(cx, cy, r, ang, kPi - ang, true);
            chord.CloseSubpath();
            gc->SetPen(*wxTRANSPARENT_PEN);
            gc->SetBrush(gc->CreateBrush(wxBrush(wxColour(0, 0, 0, 152))));
            gc->FillPath(chord);

            const double   barTop  = cy + r * std::sin(ang);
            const double   barH    = (y + d) - barTop;
            wxFont         ef      = LixteenMakeUiFont(wxFONTWEIGHT_SEMIBOLD, -2.0);
            const wxString editTxt = wxString::FromUTF8("编辑");
            gc->SetFont(ef, wxColour(255, 255, 255));
            double tw = 0.0, th = 0.0, desc = 0.0, ext = 0.0;
            gc->GetTextExtent(editTxt, &tw, &th, &desc, &ext);
            gc->DrawText(editTxt, cx - tw * 0.5, barTop + (barH - th) * 0.42);
        }
        gc->SetBrush(*wxTRANSPARENT_BRUSH);
        gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(pal.accent, 2.0)));
        gc->DrawEllipse(x, y, d, d);
    }
    else if (m_editOverlay && !m_guestMode && d >= FromDIP(52))
    {
        // Subtle Apple ring around large hero avatar
        gc->SetBrush(*wxTRANSPARENT_BRUSH);
        gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(
            pal.dark ? wxColour(255, 255, 255, 36) : wxColour(15, 23, 42, 22), 1.25)));
        gc->DrawEllipse(x - 1.0, y - 1.0, d + 2.0, d + 2.0);
    }
}

// ============================================================================
// LixteenAvatarPresetPicker (8 circular gradient swatches matching Browser)
// ============================================================================

LixteenAvatarPresetPicker::LixteenAvatarPresetPicker(wxWindow* aParent)
    : wxControl(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER)
{
    SetName(wxS("LixteenSkipTheme"));
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    SetCursor(wxCursor(wxCURSOR_HAND));
    SetMinSize(DoGetBestSize());

    Bind(wxEVT_PAINT, &LixteenAvatarPresetPicker::onPaint, this);
    Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
    Bind(wxEVT_MOTION, [this](wxMouseEvent& e)
    {
        const int idx = hitTestSwatch(e.GetPosition());
        if (idx != m_hoverIdx)
        {
            m_hoverIdx = idx;
            const auto& presets = CloudAvatarPresets();
            if (idx >= 0 && static_cast<size_t>(idx) < presets.size())
            {
                SetToolTip(wxString::FromUTF8(presets[static_cast<size_t>(idx)].label_zh));
            }
            Refresh(false);
        }
    });
    Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent&)
    {
        m_hoverIdx = -1;
        Refresh(false);
    });
    Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent& e)
    {
        const int   idx     = hitTestSwatch(e.GetPosition());
        const auto& presets = CloudAvatarPresets();
        if (idx >= 0 && static_cast<size_t>(idx) < presets.size())
        {
            m_selectedId = presets[static_cast<size_t>(idx)].id;
            Refresh(false);
            if (m_onSelected) m_onSelected(m_selectedId);
        }
    });
}

void LixteenAvatarPresetPicker::SetSelectedPreset(const std::string& aPresetId)
{
    m_selectedId = aPresetId;
    Refresh(false);
}

void LixteenAvatarPresetPicker::SetOnSelected(std::function<void(const std::string&)> aFn)
{
    m_onSelected = std::move(aFn);
}

wxSize LixteenAvatarPresetPicker::DoGetBestSize() const
{
    const int n    = static_cast<int>(CloudAvatarPresets().size());
    const int step = FromDIP(34);
    return wxSize(n * step + FromDIP(4), FromDIP(32));
}

int LixteenAvatarPresetPicker::hitTestSwatch(const wxPoint& aPt) const
{
    const int n    = static_cast<int>(CloudAvatarPresets().size());
    const int step = FromDIP(34);
    const int r    = FromDIP(13);
    const int cy   = GetClientSize().y / 2;
    for (int i = 0; i < n; ++i)
    {
        const int cx = FromDIP(16) + i * step;
        const int dx = aPt.x - cx;
        const int dy = aPt.y - cy;
        if (dx * dx + dy * dy <= (r + 3) * (r + 3)) return i;
    }
    return -1;
}

void LixteenAvatarPresetPicker::onPaint(wxPaintEvent&)
{
    wxAutoBufferedPaintDC dc(this);
    const wxSize          sz  = GetClientSize();
    const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
    const wxColour        bg  = GetParent() ? GetParent()->GetBackgroundColour() : pal.cardBg;
    dc.SetBackground(wxBrush(bg));
    dc.Clear();

    std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
    if (!gc) return;
    gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

    const auto&  presets = CloudAvatarPresets();
    const double step    = FromDIP(34);
    const double d       = FromDIP(24);
    const double cy      = sz.y * 0.5;

    for (size_t i = 0; i < presets.size(); ++i)
    {
        const auto&  p  = presets[i];
        const double cx = FromDIP(16) + static_cast<double>(i) * step;
        const double x  = cx - d * 0.5;
        const double y  = cy - d * 0.5;
        const bool   sel = (m_selectedId == p.id);
        const bool   hov = (static_cast<int>(i) == m_hoverIdx);

        if (sel || hov)
        {
            gc->SetBrush(*wxTRANSPARENT_BRUSH);
            gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(sel ? pal.textPrimary : pal.accent, sel ? 2.0 : 1.4)));
            gc->DrawEllipse(x - 2.5, y - 2.5, d + 5.0, d + 5.0);
        }

        gc->SetPen(*wxTRANSPARENT_PEN);
        gc->SetBrush(gc->CreateLinearGradientBrush(
            x, y, x + d, y + d, RgbToColour(p.start_rgb), RgbToColour(p.end_rgb)));
        gc->DrawEllipse(x, y, d, d);

        if (sel)
        {
            gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(wxColour(255, 255, 255), 2.0)));
            wxGraphicsPath chk = gc->CreatePath();
            chk.MoveToPoint(cx - d * 0.22, cy + d * 0.02);
            chk.AddLineToPoint(cx - d * 0.05, cy + d * 0.19);
            chk.AddLineToPoint(cx + d * 0.24, cy - d * 0.17);
            gc->StrokePath(chk);
        }
    }
}

// ============================================================================
// LixteenTopbarAvatarButton (Browser-style circular avatar + sync status dot)
// ============================================================================

LixteenTopbarAvatarButton::LixteenTopbarAvatarButton(wxWindow* aParent, bool aCapsuleStyle)
    : wxControl(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER)
    , m_capsuleStyle(aCapsuleStyle)
    , m_labelUtf8("登录")
{
    SetName(wxS("LixteenSkipTheme"));
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    SetCursor(wxCursor(wxCURSOR_HAND));
    recomputeBestSize();

    Bind(wxEVT_PAINT, &LixteenTopbarAvatarButton::onPaint, this);
    Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
    Bind(wxEVT_ENTER_WINDOW, [this](wxMouseEvent&) { m_hovered = true; Refresh(false); });
    Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent&) { m_hovered = false; m_pressed = false; Refresh(false); });
    Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent&)
    {
        m_pressed = true;
        Refresh(false);
    });
    Bind(wxEVT_LEFT_UP, [this](wxMouseEvent& e)
    {
        const bool inside = GetClientRect().Contains(e.GetPosition());
        const bool wasDown = m_pressed;
        m_pressed = false;
        Refresh(false);
        if (wasDown && inside && m_onClick)
        {
            m_onClick();
        }
    });
}

void LixteenTopbarAvatarButton::SetSignedOut(bool aShowLabel, const std::string& aLabelUtf8)
{
    const bool changed = m_signedIn || m_showLabel != aShowLabel || m_labelUtf8 != aLabelUtf8 ||
                         m_dotTone != SyncDotTone::Hidden;
    m_signedIn   = false;
    m_showLabel  = aShowLabel;
    m_labelUtf8  = aLabelUtf8;
    m_dotTone    = SyncDotTone::Hidden;
    m_displayName.clear();
    m_email.clear();
    m_imageValue.clear();
    if (changed)
    {
        recomputeBestSize();
        Refresh(false);
    }
}

void LixteenTopbarAvatarButton::SetSignedIn(const std::string& aDisplayName,
                                            const std::string& aEmail,
                                            const std::string& aImageValue,
                                            SyncDotTone        aDotTone,
                                            bool               aShowNameLabel,
                                            const std::string& aSuffixUtf8)
{
    std::string shortName = aDisplayName.empty() ? aEmail : aDisplayName;
    if (shortName.size() > 14)
    {
        shortName = TruncateUtf8Codepoints(shortName, 8) + "…";
    }
    const std::string nextLbl = shortName + aSuffixUtf8;
    const bool        changed = !m_signedIn || m_displayName != aDisplayName || m_email != aEmail ||
                         m_imageValue != aImageValue || m_dotTone != aDotTone ||
                         m_showLabel != aShowNameLabel || m_labelUtf8 != nextLbl;
    m_signedIn    = true;
    m_displayName = aDisplayName;
    m_email       = aEmail;
    m_imageValue  = aImageValue;
    m_dotTone     = aDotTone;
    m_showLabel   = aShowNameLabel;
    m_labelUtf8   = nextLbl;

    if (m_cachedPhotoKey != m_imageValue)
    {
        m_cachedPhotoKey = m_imageValue;
        m_cachedPhoto    = wxNullBitmap;
        if (IsSafeCloudAvatarDataUrl(m_imageValue))
        {
            DecodeCloudAvatarBitmap(m_imageValue, m_cachedPhoto);
        }
    }
    if (changed)
    {
        recomputeBestSize();
        Refresh(false);
    }
}

void LixteenTopbarAvatarButton::SetActive(bool aActive)
{
    if (m_active != aActive)
    {
        m_active = aActive;
        Refresh(false);
    }
}

void LixteenTopbarAvatarButton::ApplyTheme(bool)
{
    Refresh(false);
}

void LixteenTopbarAvatarButton::HandleDpiChanged()
{
    recomputeBestSize();
    Refresh(false);
}

void LixteenTopbarAvatarButton::SetOnClick(std::function<void()> aFn)
{
    m_onClick = std::move(aFn);
}

wxSize LixteenTopbarAvatarButton::DoGetBestSize() const
{
    return m_bestSize;
}

void LixteenTopbarAvatarButton::recomputeBestSize()
{
    const int h      = FromDIP(m_capsuleStyle ? 30 : 26);
    const int avD    = FromDIP(m_capsuleStyle ? 22 : 20);
    int       w      = avD + FromDIP(10);
    if (m_showLabel && !m_labelUtf8.empty())
    {
        wxInfoDC dc(this);
        dc.SetFont(LixteenMakeUiFont(wxFONTWEIGHT_SEMIBOLD, -0.8));
        int tw = 0, th = 0;
        dc.GetTextExtent(wxString::FromUTF8(m_labelUtf8), &tw, &th);
        w = FromDIP(6) + avD + FromDIP(6) + tw + FromDIP(10);
    }
    m_bestSize = wxSize(std::max(h, w), h);
    SetMinSize(m_bestSize);
    InvalidateBestSize();
}

void LixteenTopbarAvatarButton::onPaint(wxPaintEvent&)
{
    wxAutoBufferedPaintDC dc(this);
    const wxSize          sz  = GetClientSize();
    const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
    const wxColour        pbg = GetParent() ? GetParent()->GetBackgroundColour() : pal.chromeBg;
    dc.SetBackground(wxBrush(pbg));
    dc.Clear();
    if (sz.x < 12 || sz.y < 12) return;

    const wxFont f = LixteenMakeUiFont(wxFONTWEIGHT_SEMIBOLD, -0.8);
    wxString     wLbl;
    int          tx = 0, ty = 0;
    bool         hasText = false;

    {
        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc) return;
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

        // Background pill
        wxColour fill = wxNullColour;
        wxColour rim  = wxNullColour;
        if (m_active)
        {
            fill = pal.accentBlueSoftBg;
            rim  = pal.pillActiveBorder;
        }
        else if (m_pressed)
        {
            fill = pal.btnPressBg;
            rim  = pal.btnCapsuleBorder;
        }
        else if (m_hovered)
        {
            fill = pal.btnHoverBg;
            rim  = pal.hairline;
        }
        else if (m_capsuleStyle)
        {
            fill = pal.btnCapsuleBg;
            rim  = pal.btnCapsuleBorder;
        }

        if (fill.IsOk())
        {
            gc->SetBrush(gc->CreateBrush(wxBrush(fill)));
            if (rim.IsOk())
                gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(rim, 1.0)));
            else
                gc->SetPen(*wxTRANSPARENT_PEN);
            gc->DrawRoundedRectangle(0.5, 0.5, sz.x - 1.0, sz.y - 1.0,
                                     m_capsuleStyle ? (sz.y * 0.5) : FromDIP(8));
        }

        const double avD = FromDIP(m_capsuleStyle ? 22 : 20);
        const bool   showTxt = (m_showLabel && !m_labelUtf8.empty());
        const double avX = showTxt ? FromDIP(5) : (sz.x - avD) * 0.5;
        const double avY = (sz.y - avD) * 0.5;

        if (m_signedIn)
        {
            DrawCloudAvatarCircle(*gc, dc, avX, avY, avD, m_displayName, m_email, m_imageValue,
                                  m_cachedPhoto.IsOk() ? &m_cachedPhoto : nullptr, pal);

            // Browser-style bottom-right status dot with background cutout ring
            if (m_dotTone != SyncDotTone::Hidden)
            {
                const double dotD = FromDIP(7);
                const double dotX = avX + avD - dotD + FromDIP(1);
                const double dotY = avY + avD - dotD + FromDIP(1);
                wxColour     dotCol = pal.statusGreen;
                if (m_dotTone == SyncDotTone::SyncingBlue) dotCol = pal.accent;
                else if (m_dotTone == SyncDotTone::ConflictAmber) dotCol = pal.statusAmber;

                gc->SetBrush(gc->CreateBrush(wxBrush(fill.IsOk() ? fill : pbg)));
                gc->SetPen(*wxTRANSPARENT_PEN);
                gc->DrawEllipse(dotX - 1.5, dotY - 1.5, dotD + 3.0, dotD + 3.0);

                gc->SetBrush(gc->CreateBrush(wxBrush(dotCol)));
                gc->DrawEllipse(dotX, dotY, dotD, dotD);
            }
        }
        else
        {
            const double icoD = FromDIP(15);
            const double icoX = avX + (avD - icoD) * 0.5;
            const double icoY = (sz.y - icoD) * 0.5;
            DrawMacVectorIcon(*gc, MacIconId::UserAccount, icoX, icoY, icoD,
                              m_active ? pal.accent : pal.textToolbarIdle, 1.55);
        }

        if (showTxt)
        {
            wLbl = wxString::FromUTF8(m_labelUtf8);
            dc.SetFont(f);
            int tw = 0, th = 0;
            dc.GetTextExtent(wLbl, &tw, &th);
            tx      = static_cast<int>(std::lround(avX + avD)) + FromDIP(6);
            ty      = (sz.y - th) / 2;
            hasText = true;
        }
    }

    if (hasText)
    {
        dc.SetBackgroundMode(wxBRUSHSTYLE_TRANSPARENT);
        dc.SetFont(f);
        dc.SetTextForeground(m_active ? pal.accent : pal.textPrimary);
        dc.DrawText(wLbl, tx, ty);
    }
}

// ============================================================================
// LixteenPasswordBox (Apple Sequoia rounded input + embedded Eye reveal toggle)
// ============================================================================

class LixteenPasswordBox::EyeToggleBtn : public wxControl
{
public:
    EyeToggleBtn(wxWindow* aParent, std::function<void()> aOnToggle)
        : wxControl(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER)
        , m_onToggle(std::move(aOnToggle))
    {
        SetName(wxS("LixteenSkipTheme"));
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetCursor(wxCursor(wxCURSOR_HAND));
        SetToolTip(wxString::FromUTF8("显示密码"));
        const wxSize sz(FromDIP(26), FromDIP(22));
        SetMinSize(sz);
        SetMaxSize(sz);

        Bind(wxEVT_PAINT, &EyeToggleBtn::onPaint, this);
        Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
        Bind(wxEVT_ENTER_WINDOW, [this](wxMouseEvent&) { m_hovered = true; Refresh(false); });
        Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent&) { m_hovered = false; Refresh(false); });
        Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent&)
        {
            if (m_onToggle) m_onToggle();
        });
    }

    void SetRevealed(bool aRevealed)
    {
        if (m_revealed != aRevealed)
        {
            m_revealed = aRevealed;
            SetToolTip(wxString::FromUTF8(m_revealed ? "隐藏密码" : "显示密码"));
            Refresh(false);
        }
    }

protected:
    wxSize DoGetBestSize() const override { return wxSize(FromDIP(26), FromDIP(22)); }

private:
    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const wxSize          sz  = GetClientSize();
        const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
        dc.SetBackground(wxBrush(pal.inputBg));
        dc.Clear();
        if (sz.x < 12 || sz.y < 12) return;

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc) return;
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

        if (m_revealed || m_hovered)
        {
            const wxColour pillBg = m_revealed ? pal.accentBlueSoftBg : pal.btnHoverBg;
            gc->SetPen(*wxTRANSPARENT_PEN);
            gc->SetBrush(gc->CreateBrush(wxBrush(pillBg)));
            gc->DrawRoundedRectangle(0.5, 0.5, sz.x - 1.0, sz.y - 1.0, FromDIP(5));
        }

        const wxColour fg = m_revealed ? pal.accent : (m_hovered ? pal.textPrimary : pal.textSecondary);
        const double   cx = sz.x * 0.5;
        const double   cy = sz.y * 0.5;
        const double   rx = FromDIP(6.6);
        const double   ry = FromDIP(4.0);

        // Crisp vector eye outline
        gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(fg, 1.45)));
        gc->SetBrush(*wxTRANSPARENT_BRUSH);
        wxGraphicsPath eye = gc->CreatePath();
        eye.MoveToPoint(cx - rx, cy);
        eye.AddQuadCurveToPoint(cx, cy - ry * 1.45, cx + rx, cy);
        eye.AddQuadCurveToPoint(cx, cy + ry * 1.45, cx - rx, cy);
        gc->StrokePath(eye);

        // Pupil dot
        const double pr = FromDIP(2.0);
        gc->SetPen(*wxTRANSPARENT_PEN);
        gc->SetBrush(gc->CreateBrush(wxBrush(fg)));
        gc->DrawEllipse(cx - pr, cy - pr, pr * 2.0, pr * 2.0);

        // Slash across eye when password is hidden
        if (!m_revealed)
        {
            gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(pal.inputBg, 2.6)));
            gc->StrokeLine(cx - FromDIP(5.4), cy + FromDIP(4.8), cx + FromDIP(5.4), cy - FromDIP(4.8));
            gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(fg, 1.5)));
            gc->StrokeLine(cx - FromDIP(5.4), cy + FromDIP(4.8), cx + FromDIP(5.4), cy - FromDIP(4.8));
        }
    }

    bool                  m_revealed = false;
    bool                  m_hovered  = false;
    std::function<void()> m_onToggle;
};

LixteenPasswordBox::LixteenPasswordBox(wxWindow* aParent, const wxString& aHint, int aMinWidthDip)
    : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER)
{
    SetName(wxS("LixteenSkipTheme"));
    SetBackgroundStyle(wxBG_STYLE_PAINT);

    const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
    SetBackgroundColour(pal.inputBg);
    SetMinSize(wxSize(FromDIP(std::max(100, aMinWidthDip)), FromDIP(LixteenScaleUiDip(30))));

    auto* row = new wxBoxSizer(wxHORIZONTAL);
    m_input   = new wxTextCtrl(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize,
                               wxTE_PASSWORD | wxBORDER_NONE);
    LixteenSetWindowFontRole(m_input, LIXTEEN_FONT_ROLE::BODY_PRIMARY);
    m_input->SetBackgroundColour(pal.inputBg);
    m_input->SetForegroundColour(pal.textPrimary);
    if (!aHint.IsEmpty())
    {
        m_input->SetHint(aHint);
    }
    SyncWindowSubtreeExplorerTheme(m_input, pal.dark);

#ifdef _WIN32
    if (HWND hwnd = reinterpret_cast<HWND>(m_input->GetHandle()))
    {
        const LRESULT ch = ::SendMessageW(hwnd, EM_GETPASSWORDCHAR, 0, 0);
        if (ch != 0)
        {
            m_maskChar = static_cast<unsigned int>(ch);
        }
    }
#else
    // On macOS (Cocoa NSSecureTextField) and GTK, toggling password masking in-place is not supported
    // by wxTextCtrl; keep a paired plain-text wxTextCtrl synced and swap visibility cleanly.
    m_plainInput = new wxTextCtrl(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize,
                                  wxBORDER_NONE);
    LixteenSetWindowFontRole(m_plainInput, LIXTEEN_FONT_ROLE::BODY_PRIMARY);
    m_plainInput->SetBackgroundColour(pal.inputBg);
    m_plainInput->SetForegroundColour(pal.textPrimary);
    if (!aHint.IsEmpty())
    {
        m_plainInput->SetHint(aHint);
    }
    SyncWindowSubtreeExplorerTheme(m_plainInput, pal.dark);
    m_plainInput->Hide();

    m_input->Bind(wxEVT_TEXT, [this](wxCommandEvent& aEvt)
    {
        if (!m_syncingText && m_plainInput)
        {
            m_syncingText = true;
            m_plainInput->ChangeValue(m_input->GetValue());
            m_syncingText = false;
        }
        aEvt.Skip();
    });
    m_plainInput->Bind(wxEVT_TEXT, [this](wxCommandEvent& aEvt)
    {
        if (!m_syncingText && m_input)
        {
            m_syncingText = true;
            m_input->ChangeValue(m_plainInput->GetValue());
            m_syncingText = false;
        }
        aEvt.Skip();
    });
    m_plainInput->Bind(wxEVT_SET_FOCUS, [this](wxFocusEvent& aEvt)
    {
        m_focused = true;
        Refresh(false);
        aEvt.Skip();
    });
    m_plainInput->Bind(wxEVT_KILL_FOCUS, [this](wxFocusEvent& aEvt)
    {
        m_focused = false;
        Refresh(false);
        aEvt.Skip();
    });
#endif

    m_eyeBtn = new EyeToggleBtn(this, [this]()
    {
        SetRevealed(!m_revealed);
        if (wxTextCtrl* active = Input())
        {
            active->SetFocus();
        }
    });

    row->Add(m_input, 1, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP(8));
#ifndef _WIN32
    row->Add(m_plainInput, 1, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP(8));
#endif
    row->Add(m_eyeBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
    SetSizer(row);

    Bind(wxEVT_PAINT, &LixteenPasswordBox::onPaint, this);
    Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
    Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent&)
    {
        if (wxTextCtrl* active = Input()) active->SetFocus();
    });

    m_input->Bind(wxEVT_SET_FOCUS, [this](wxFocusEvent& aEvt)
    {
        m_focused = true;
        Refresh(false);
        aEvt.Skip();
    });
    m_input->Bind(wxEVT_KILL_FOCUS, [this](wxFocusEvent& aEvt)
    {
        m_focused = false;
        Refresh(false);
        aEvt.Skip();
    });
}

wxTextCtrl* LixteenPasswordBox::Input() const
{
#ifndef _WIN32
    if (m_revealed && m_plainInput)
    {
        return m_plainInput;
    }
#endif
    return m_input;
}

wxString LixteenPasswordBox::GetValue() const
{
    wxTextCtrl* active = Input();
    return active ? active->GetValue() : wxString();
}

void LixteenPasswordBox::Clear()
{
#ifndef _WIN32
    m_syncingText = true;
    if (m_input) m_input->Clear();
    if (m_plainInput) m_plainInput->Clear();
    m_syncingText = false;
#else
    if (m_input) m_input->Clear();
#endif
    SetRevealed(false);
}

void LixteenPasswordBox::SetHint(const wxString& aHint)
{
    if (m_input) m_input->SetHint(aHint);
#ifndef _WIN32
    if (m_plainInput) m_plainInput->SetHint(aHint);
#endif
}

void LixteenPasswordBox::SetRevealed(bool aRevealed)
{
    const bool wasRevealed = m_revealed;
    m_revealed             = aRevealed;
    if (m_eyeBtn) m_eyeBtn->SetRevealed(m_revealed);
#ifdef _WIN32
    (void)wasRevealed;
    if (m_input)
    {
        if (HWND hwnd = reinterpret_cast<HWND>(m_input->GetHandle()))
        {
            const WPARAM ch = m_revealed ? static_cast<WPARAM>(0) : static_cast<WPARAM>(m_maskChar ? m_maskChar : L'*');
            ::SendMessageW(hwnd, EM_SETPASSWORDCHAR, ch, 0);
            ::InvalidateRect(hwnd, nullptr, TRUE);
        }
    }
#else
    if (m_input && m_plainInput && wasRevealed != m_revealed)
    {
        wxTextCtrl* fromCtrl = wasRevealed ? m_plainInput : m_input;
        wxTextCtrl* toCtrl   = m_revealed ? m_plainInput : m_input;
        const wxString val   = fromCtrl->GetValue();
        const long     pos   = fromCtrl->GetInsertionPoint();

        m_syncingText = true;
        toCtrl->ChangeValue(val);
        m_syncingText = false;

        fromCtrl->Hide();
        toCtrl->Show();
        Layout();
        toCtrl->SetInsertionPoint(std::clamp<long>(pos, 0, static_cast<long>(val.length())));
        Refresh(false);
    }
#endif
}

void LixteenPasswordBox::onPaint(wxPaintEvent&)
{
    wxAutoBufferedPaintDC dc(this);
    const wxSize          sz  = GetClientSize();
    const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
    const wxColour        pbg = GetParent() ? GetParent()->GetBackgroundColour() : pal.cardBg;
    dc.SetBackground(wxBrush(pbg));
    dc.Clear();
    if (sz.x < 8 || sz.y < 8) return;

    std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
    if (!gc) return;
    gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

    const wxColour rim   = m_focused ? pal.accent : pal.hairline;
    const double   rimW  = m_focused ? 1.5 : 1.0;
    const double   inset = m_focused ? 0.75 : 0.5;
    gc->SetBrush(gc->CreateBrush(wxBrush(pal.inputBg)));
    gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(rim, rimW)));
    gc->DrawRoundedRectangle(inset, inset, sz.x - inset * 2.0, sz.y - inset * 2.0, FromDIP(7));
}

}  // namespace lixteen::wb
