#include <lixteen_brand_icon.h>

#include <kiplatform/environment.h>

#include <wx/bitmap.h>
#include <wx/frame.h>
#include <wx/graphics.h>
#include <wx/icon.h>
#include <wx/iconbndl.h>
#include <wx/image.h>
#include <wx/toplevel.h>

#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>

namespace
{
std::unique_ptr<wxIconBundle> g_cachedAppIconBundle;
}  // namespace

void LixteenResetAppIconCache()
{
    g_cachedAppIconBundle.reset();
}

wxBitmap LixteenRenderBrandBitmap( int aSizePx )
{
    const int sz       = std::clamp( aSizePx, 16, 512 );
    const int super    = ( sz <= 64 ) ? 2 : 1;
    const int canvasSz = sz * super;

    wxImage img( canvasSz, canvasSz, true );
    img.InitAlpha();
    if( unsigned char* alpha = img.GetAlpha() )
    {
        std::memset( alpha, 0, static_cast<size_t>( canvasSz ) * static_cast<size_t>( canvasSz ) );
    }

    {
        std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( img ) );
        if( !gc )
        {
            return wxBitmap( sz, sz, 32 );
        }

        gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
        gc->SetInterpolationQuality( wxINTERPOLATION_BEST );

        const double padFrac = ( sz <= 24 ) ? 0.032 : 0.052;
        const double pad     = static_cast<double>( canvasSz ) * padFrac;
        const double inner   = static_cast<double>( canvasSz ) - 2.0 * pad;

        auto pt = [&]( double u, double v ) -> wxPoint2DDouble
        {
            return wxPoint2DDouble( pad + inner * u, pad + inner * v );
        };

        auto makeSquircle = [&]( double x, double y, double size, double exponent = 4.5 ) -> wxGraphicsPath
        {
            wxGraphicsPath path = gc->CreatePath();
            constexpr int  steps = 128;
            const double   p     = 2.0 / exponent;
            const double   cx    = x + size * 0.5;
            const double   cy    = y + size * 0.5;
            const double   half  = size * 0.5;
            constexpr double kTwoPi = 6.28318530717958647692;

            for( int i = 0; i < steps; ++i )
            {
                const double t  = ( kTwoPi * i ) / steps;
                const double c  = std::cos( t );
                const double s  = std::sin( t );
                const double rx = ( ( c >= 0.0 ) ? 1.0 : -1.0 ) * std::pow( std::abs( c ), p );
                const double ry = ( ( s >= 0.0 ) ? 1.0 : -1.0 ) * std::pow( std::abs( s ), p );
                const double px = cx + half * rx;
                const double py = cy + half * ry;
                if( i == 0 )
                    path.MoveToPoint( px, py );
                else
                    path.AddLineToPoint( px, py );
            }
            path.CloseSubpath();
            return path;
        };

        // 1. Rich sapphire-cobalt anodized IC package superellipse (exponent = 4.5)
        wxGraphicsPath squirclePath = makeSquircle( pad, pad, inner, 4.5 );
        {
            wxGraphicsGradientStops bgStops( wxColour( 12, 28, 74 ), wxColour( 15, 114, 186 ) );
            bgStops.Add( wxColour( 18, 60, 134 ), 0.48f );
            gc->SetBrush( gc->CreateLinearGradientBrush(
                pad, pad, pad + inner, pad + inner, bgStops ) );
            gc->SetPen( *wxTRANSPARENT_PEN );
            gc->FillPath( squirclePath );
        }

        // 2. Ambient cyan core glow (sz >= 24), clipped inside package
        if( sz >= 24 )
        {
            const double gcx = pad + inner * 0.53;
            const double gcy = pad + inner * 0.54;
            const double gr  = inner * 0.46;
            gc->PushState();
            gc->Clip( wxRegion( static_cast<int>( std::floor( pad ) ),
                                static_cast<int>( std::floor( pad ) ),
                                static_cast<int>( std::ceil( inner ) ),
                                static_cast<int>( std::ceil( inner ) ) ) );
            gc->SetBrush( gc->CreateRadialGradientBrush(
                gcx, gcy, gcx, gcy, gr,
                wxColour( 34, 211, 238, 64 ), wxColour( 14, 165, 233, 0 ) ) );
            gc->SetPen( *wxTRANSPARENT_PEN );
            gc->DrawEllipse( gcx - gr, gcy - gr, gr * 2.0, gr * 2.0 );
            gc->PopState();
        }

        // 3. Upper glass specular sheen (top 46%)
        {
            gc->PushState();
            gc->Clip( pad, pad, inner, inner * 0.46 );
            gc->SetBrush( gc->CreateLinearGradientBrush(
                pad, pad, pad, pad + inner * 0.46,
                wxColour( 148, 224, 255, 44 ), wxColour( 56, 189, 248, 0 ) ) );
            gc->SetPen( *wxTRANSPARENT_PEN );
            gc->FillPath( squirclePath );
            gc->PopState();
        }

        // 4. Recessed dark silicon die micro-cavity + subtle 5x5 grid + bevel (sz >= 32)
        if( sz >= 32 )
        {
            const double   dieXY   = pad + inner * 0.148;
            const double   dieW    = inner * 0.704;
            wxGraphicsPath diePath = makeSquircle( dieXY, dieXY, dieW, 4.2 );

            {
                wxGraphicsGradientStops dieStops(
                    wxColour( 5, 11, 30, 176 ), wxColour( 8, 22, 52, 162 ) );
                gc->SetBrush( gc->CreateLinearGradientBrush(
                    dieXY, dieXY, dieXY + dieW, dieXY + dieW, dieStops ) );
                gc->SetPen( *wxTRANSPARENT_PEN );
                gc->FillPath( diePath );
            }

            if( sz >= 96 )
            {
                const double dotR = inner * 0.0045;
                gc->SetBrush( gc->CreateBrush( wxBrush( wxColour( 125, 211, 252, 24 ) ) ) );
                gc->SetPen( *wxTRANSPARENT_PEN );
                for( double gu : { 0.26, 0.38, 0.50, 0.62, 0.74 } )
                {
                    for( double gv : { 0.26, 0.38, 0.50, 0.62, 0.74 } )
                    {
                        const wxPoint2DDouble dp = pt( gu, gv );
                        gc->DrawEllipse( dp.m_x - dotR, dp.m_y - dotR, dotR * 2.0, dotR * 2.0 );
                    }
                }
            }

            {
                const double diePenW = std::max( 0.9 * super, inner * 0.011 );
                wxGraphicsGradientStops dieRimStops(
                    wxColour( 56, 189, 248, 52 ), wxColour( 125, 211, 252, 112 ) );
                gc->SetBrush( *wxTRANSPARENT_BRUSH );
                gc->SetPen( gc->CreatePen(
                    wxGraphicsPenInfo( wxColour( 125, 211, 252, 90 ), diePenW )
                        .LinearGradient( dieXY, dieXY, dieXY + dieW, dieXY + dieW, dieRimStops ) ) );
                gc->StrokePath( diePath );
            }
        }

        // 5. Metallic gradient QFN peripheral leads + bond ticks (sz >= 40) + Pin-1 index dot (sz >= 48)
        if( sz >= 40 )
        {
            const double leadShort = inner * 0.036;
            const double leadLong  = inner * 0.052;
            const double leadRad   = leadShort * 0.38;
            const double edgeOff   = 0.050;
            const double farOff    = 0.898;

            for( double s : { 0.36, 0.50, 0.64 } )
            {
                const double cx = pad + inner * s;
                const double cy = pad + inner * s;

                gc->SetPen( *wxTRANSPARENT_PEN );

                // Top lead (Gold)
                {
                    const double tx = cx - leadShort * 0.5;
                    const double ty = pad + inner * edgeOff;
                    wxGraphicsGradientStops gs(
                        wxColour( 254, 240, 138, 232 ), wxColour( 245, 158, 11, 232 ) );
                    gc->SetBrush( gc->CreateLinearGradientBrush(
                        tx, ty, tx + leadShort, ty + leadLong, gs ) );
                    gc->DrawRoundedRectangle( tx, ty, leadShort, leadLong, leadRad );
                }

                // Right lead (Gold)
                {
                    const double rx = pad + inner * farOff;
                    const double ry = cy - leadShort * 0.5;
                    wxGraphicsGradientStops gs(
                        wxColour( 254, 240, 138, 232 ), wxColour( 245, 158, 11, 232 ) );
                    gc->SetBrush( gc->CreateLinearGradientBrush(
                        rx, ry, rx + leadLong, ry + leadShort, gs ) );
                    gc->DrawRoundedRectangle( rx, ry, leadLong, leadShort, leadRad );
                }

                // Left lead (Platinum-Cyan)
                {
                    const double lx = pad + inner * edgeOff;
                    const double ly = cy - leadShort * 0.5;
                    wxGraphicsGradientStops cs(
                        wxColour( 224, 242, 254, 212 ), wxColour( 56, 189, 248, 212 ) );
                    gc->SetBrush( gc->CreateLinearGradientBrush(
                        lx, ly, lx + leadLong, ly + leadShort, cs ) );
                    gc->DrawRoundedRectangle( lx, ly, leadLong, leadShort, leadRad );
                }

                // Bottom lead (Platinum-Cyan)
                {
                    const double bx = cx - leadShort * 0.5;
                    const double by = pad + inner * farOff;
                    wxGraphicsGradientStops cs(
                        wxColour( 224, 242, 254, 212 ), wxColour( 56, 189, 248, 212 ) );
                    gc->SetBrush( gc->CreateLinearGradientBrush(
                        bx, by, bx + leadShort, by + leadLong, cs ) );
                    gc->DrawRoundedRectangle( bx, by, leadShort, leadLong, leadRad );
                }

                if( sz >= 64 )
                {
                    const double tickW = inner * 0.009;
                    gc->SetBrush( *wxTRANSPARENT_BRUSH );
                    gc->SetPen( gc->CreatePen(
                        wxGraphicsPenInfo( wxColour( 251, 191, 36, 92 ), tickW ).Cap( wxCAP_ROUND ) ) );
                    gc->StrokeLine( cx, pad + inner * 0.102, cx, pad + inner * 0.146 );
                    gc->StrokeLine( pad + inner * 0.898, cy, pad + inner * 0.854, cy );

                    gc->SetPen( gc->CreatePen(
                        wxGraphicsPenInfo( wxColour( 125, 211, 252, 86 ), tickW ).Cap( wxCAP_ROUND ) ) );
                    gc->StrokeLine( pad + inner * 0.102, cy, pad + inner * 0.146, cy );
                    gc->StrokeLine( cx, pad + inner * 0.898, cx, pad + inner * 0.854 );
                }
            }
        }

        if( sz >= 48 )
        {
            const wxPoint2DDouble p1Dot = pt( 0.098, 0.098 );
            const double          pin1R = inner * 0.016;
            gc->SetPen( *wxTRANSPARENT_PEN );
            gc->SetBrush( gc->CreateBrush( wxBrush( wxColour( 253, 230, 138, 215 ) ) ) );
            gc->DrawEllipse( p1Dot.m_x - pin1R, p1Dot.m_y - pin1R, pin1R * 2.0, pin1R * 2.0 );
        }

        // 6. Optically centered, true-parallel 45-degree differential 'L' traces
        const wxPoint2DDouble p0 = pt( 0.300, 0.270 );
        const wxPoint2DDouble p1 = pt( 0.300, 0.585 );
        const wxPoint2DDouble p2 = pt( 0.420, 0.705 );
        const wxPoint2DDouble p3 = pt( 0.705, 0.705 );

        const wxPoint2DDouble q0 = pt( 0.475, 0.305 );
        const wxPoint2DDouble q1 = pt( 0.475, 0.455 );
        const wxPoint2DDouble q2 = pt( 0.550, 0.530 );
        const wxPoint2DDouble q3 = pt( 0.705, 0.530 );

        wxGraphicsPath pPath = gc->CreatePath();
        pPath.MoveToPoint( p0 );
        pPath.AddLineToPoint( p1 );
        pPath.AddLineToPoint( p2 );
        pPath.AddLineToPoint( p3 );

        wxGraphicsPath qPath = gc->CreatePath();
        qPath.MoveToPoint( q0 );
        qPath.AddLineToPoint( q1 );
        qPath.AddLineToPoint( q2 );
        qPath.AddLineToPoint( q3 );

        const double primaryW = ( sz <= 24 ) ? ( inner * 0.124 ) : ( inner * 0.094 );
        const double goldW    = ( sz <= 24 ) ? ( inner * 0.092 ) : ( inner * 0.070 );

        gc->SetBrush( *wxTRANSPARENT_BRUSH );
        if( sz >= 32 )
        {
            for( const auto& pass : { std::pair<double, int>( 0.176, 22 ), std::pair<double, int>( 0.132, 40 ) } )
            {
                gc->SetPen( gc->CreatePen(
                    wxGraphicsPenInfo( wxColour( 34, 211, 238, pass.second ), inner * pass.first )
                        .Cap( wxCAP_ROUND )
                        .Join( wxJOIN_ROUND ) ) );
                gc->StrokePath( pPath );
            }
            for( const auto& pass : { std::pair<double, int>( 0.138, 20 ), std::pair<double, int>( 0.102, 36 ) } )
            {
                gc->SetPen( gc->CreatePen(
                    wxGraphicsPenInfo( wxColour( 251, 191, 36, pass.second ), inner * pass.first )
                        .Cap( wxCAP_ROUND )
                        .Join( wxJOIN_ROUND ) ) );
                gc->StrokePath( qPath );
            }

            const double   shOff = inner * 0.014;
            wxGraphicsPath pSh   = gc->CreatePath();
            pSh.MoveToPoint( p0.m_x, p0.m_y + shOff );
            pSh.AddLineToPoint( p1.m_x, p1.m_y + shOff );
            pSh.AddLineToPoint( p2.m_x, p2.m_y + shOff );
            pSh.AddLineToPoint( p3.m_x, p3.m_y + shOff );
            gc->SetPen( gc->CreatePen(
                wxGraphicsPenInfo( wxColour( 3, 8, 24, 90 ), primaryW )
                    .Cap( wxCAP_ROUND ).Join( wxJOIN_ROUND ) ) );
            gc->StrokePath( pSh );

            wxGraphicsPath qSh = gc->CreatePath();
            qSh.MoveToPoint( q0.m_x, q0.m_y + shOff );
            qSh.AddLineToPoint( q1.m_x, q1.m_y + shOff );
            qSh.AddLineToPoint( q2.m_x, q2.m_y + shOff );
            qSh.AddLineToPoint( q3.m_x, q3.m_y + shOff );
            gc->SetPen( gc->CreatePen(
                wxGraphicsPenInfo( wxColour( 3, 8, 24, 90 ), goldW )
                    .Cap( wxCAP_ROUND ).Join( wxJOIN_ROUND ) ) );
            gc->StrokePath( qSh );
        }

        {
            wxGraphicsGradientStops pStops( wxColour( 255, 255, 255 ), wxColour( 34, 211, 238 ) );
            pStops.Add( wxColour( 165, 232, 255 ), 0.50f );
            gc->SetPen( gc->CreatePen(
                wxGraphicsPenInfo( wxColour( 165, 232, 255 ), primaryW )
                    .LinearGradient( p0.m_x, p0.m_y, p3.m_x, p3.m_y, pStops )
                    .Cap( wxCAP_ROUND )
                    .Join( wxJOIN_ROUND ) ) );
            gc->StrokePath( pPath );
        }

        {
            wxGraphicsGradientStops qStops( wxColour( 254, 243, 162 ), wxColour( 245, 158, 11 ) );
            qStops.Add( wxColour( 251, 191, 36 ), 0.50f );
            gc->SetPen( gc->CreatePen(
                wxGraphicsPenInfo( wxColour( 251, 191, 36 ), goldW )
                    .LinearGradient( q0.m_x, q0.m_y, q3.m_x, q3.m_y, qStops )
                    .Cap( wxCAP_ROUND )
                    .Join( wxJOIN_ROUND ) ) );
            gc->StrokePath( qPath );
        }

        // 7. Plated annular via pads
        const bool addBevel    = ( sz >= 48 );
        const bool addInnerRim = ( sz >= 64 );
        auto       drawVia     = [&]( const wxPoint2DDouble& c, double outerR, const wxColour& ringCol )
        {
            gc->SetPen( *wxTRANSPARENT_PEN );
            if( addBevel )
            {
                const double haloR = outerR * 1.16;
                gc->SetBrush( gc->CreateBrush( wxBrush( wxColour( 4, 10, 28, 165 ) ) ) );
                gc->DrawEllipse( c.m_x - haloR, c.m_y - haloR, haloR * 2.0, haloR * 2.0 );
            }
            gc->SetBrush( gc->CreateBrush( wxBrush( ringCol ) ) );
            gc->DrawEllipse( c.m_x - outerR, c.m_y - outerR, outerR * 2.0, outerR * 2.0 );

            const double holeR = outerR * 0.42;
            gc->SetBrush( gc->CreateBrush( wxBrush( wxColour( 7, 15, 38 ) ) ) );
            gc->DrawEllipse( c.m_x - holeR, c.m_y - holeR, holeR * 2.0, holeR * 2.0 );

            if( addInnerRim )
            {
                const double barrelW = std::max( 0.8 * super, outerR * 0.08 );
                gc->SetBrush( *wxTRANSPARENT_BRUSH );
                gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( wxColour( 255, 255, 255, 90 ), barrelW ) ) );
                gc->DrawEllipse( c.m_x - holeR, c.m_y - holeR, holeR * 2.0, holeR * 2.0 );
            }
        };

        const double bigPadR   = ( sz <= 24 ) ? ( inner * 0.088 ) : ( inner * 0.073 );
        const double smallPadR = ( sz <= 24 ) ? ( inner * 0.072 ) : ( inner * 0.060 );
        drawVia( p0, bigPadR, wxColour( 255, 255, 255 ) );
        drawVia( p3, bigPadR, wxColour( 56, 205, 248 ) );
        drawVia( q3, smallPadR, wxColour( 251, 191, 36 ) );
        if( sz >= 24 )
        {
            drawVia( q0, smallPadR * 0.96, wxColour( 254, 235, 152 ) );
        }

        // 8. Anodized outer rim highlight
        {
            const double   rimW    = std::max( 0.9 * super, inner * 0.016 );
            const double   inset   = rimW * 0.5;
            wxGraphicsPath rimPath = makeSquircle( pad + inset, pad + inset, inner - 2.0 * inset, 4.5 );
            wxGraphicsGradientStops rimStops(
                wxColour( 175, 232, 255, 160 ), wxColour( 56, 189, 248, 58 ) );
            gc->SetBrush( *wxTRANSPARENT_BRUSH );
            gc->SetPen( gc->CreatePen(
                wxGraphicsPenInfo( wxColour( 175, 232, 255, 128 ), rimW )
                    .LinearGradient( pad, pad, pad + inner, pad + inner, rimStops ) ) );
            gc->StrokePath( rimPath );
        }
    }

    if( canvasSz != sz )
    {
        img.Rescale( sz, sz, wxIMAGE_QUALITY_HIGH );
    }

    return wxBitmap( img, 32 );
}

const wxIconBundle& LixteenGetAppIconBundle()
{
    if( !g_cachedAppIconBundle )
    {
        auto bundle = std::make_unique<wxIconBundle>();
#ifdef __WXMSW__
        HMODULE exeMod     = ::GetModuleHandleW( nullptr );
        WORD    foundResId = 0;
        if( exeMod )
        {
            for( WORD candidate : { WORD( 100 ), WORD( 101 ), WORD( 102 ), WORD( 103 ),
                                    WORD( 104 ), WORD( 105 ), WORD( 106 ) } )
            {
                if( ::FindResourceW( exeMod, MAKEINTRESOURCEW( candidate ), RT_GROUP_ICON ) != nullptr )
                {
                    foundResId = candidate;
                    break;
                }
            }
        }
#endif
        for( int sz : { 16, 20, 24, 32, 40, 48, 64, 96, 128, 256 } )
        {
            bool added = false;
#ifdef __WXMSW__
            if( exeMod && foundResId != 0 )
            {
                HICON hIcon = static_cast<HICON>( ::LoadImageW(
                    exeMod, MAKEINTRESOURCEW( foundResId ), IMAGE_ICON, sz, sz, LR_DEFAULTCOLOR ) );
                if( hIcon )
                {
                    wxIcon ic;
                    if( ic.CreateFromHICON( reinterpret_cast<WXHICON>( hIcon ) ) && ic.IsOk() )
                    {
                        bundle->AddIcon( ic );
                        added = true;
                    }
                    else
                    {
                        ::DestroyIcon( hIcon );
                    }
                }
            }
#endif
            if( !added )
            {
                wxBitmap bmp = LixteenRenderBrandBitmap( sz );
                if( bmp.IsOk() )
                {
                    wxIcon ic;
                    ic.CopyFromBitmap( bmp );
                    if( ic.IsOk() )
                    {
                        bundle->AddIcon( ic );
                    }
                }
            }
        }
        g_cachedAppIconBundle = std::move( bundle );
    }
    return *g_cachedAppIconBundle;
}

void LixteenApplyAppWindowIcon( wxTopLevelWindow* aTopLevel )
{
    if( !aTopLevel )
    {
        return;
    }

#ifdef __WXMSW__
    static ATOM s_iconStampedAtom = ::GlobalAddAtomW( L"LixteenAppIconStampedV1" );
    HWND        hwnd              = static_cast<HWND>( aTopLevel->GetHWND() );
    const bool  alreadyStamped =
        ( hwnd && s_iconStampedAtom != 0 &&
          ::GetPropW( hwnd, MAKEINTATOM( s_iconStampedAtom ) ) != nullptr );
    if( !alreadyStamped )
    {
        aTopLevel->SetIcons( LixteenGetAppIconBundle() );
        if( hwnd )
        {
            HMODULE exeMod     = ::GetModuleHandleW( nullptr );
            WORD    foundResId = 0;
            if( exeMod )
            {
                for( WORD candidate : { WORD( 100 ), WORD( 101 ), WORD( 102 ), WORD( 103 ),
                                        WORD( 104 ), WORD( 105 ), WORD( 106 ) } )
                {
                    if( ::FindResourceW( exeMod, MAKEINTRESOURCEW( candidate ), RT_GROUP_ICON ) != nullptr )
                    {
                        foundResId = candidate;
                        break;
                    }
                }
            }
            if( exeMod && foundResId != 0 )
            {
                const int smW = std::max( 16, ::GetSystemMetrics( SM_CXSMICON ) );
                const int smH = std::max( 16, ::GetSystemMetrics( SM_CYSMICON ) );
                const int lgW = std::max( 32, ::GetSystemMetrics( SM_CXICON ) );
                const int lgH = std::max( 32, ::GetSystemMetrics( SM_CYICON ) );
                HICON     hSmall = static_cast<HICON>( ::LoadImageW(
                    exeMod, MAKEINTRESOURCEW( foundResId ), IMAGE_ICON, smW, smH,
                    LR_DEFAULTCOLOR | LR_SHARED ) );
                HICON     hBig = static_cast<HICON>( ::LoadImageW(
                    exeMod, MAKEINTRESOURCEW( foundResId ), IMAGE_ICON, lgW, lgH,
                    LR_DEFAULTCOLOR | LR_SHARED ) );
                if( hSmall )
                {
                    ::SendMessageW( hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>( hSmall ) );
                }
                if( hBig )
                {
                    ::SendMessageW( hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>( hBig ) );
                }
            }

            if( wxDynamicCast( aTopLevel, wxFrame ) != nullptr )
            {
                KIPLATFORM::ENV::SetAppDetailsForWindow( aTopLevel, wxEmptyString,
                                                         wxS( "Lixteen EDA 2.0" ) );
            }
            if( s_iconStampedAtom != 0 )
            {
                ::SetPropW( hwnd, MAKEINTATOM( s_iconStampedAtom ), reinterpret_cast<HANDLE>( 1 ) );
            }
        }
    }
#else
    aTopLevel->SetIcons( LixteenGetAppIconBundle() );
#endif
}
