#include <lixteen/sch/sch_titleblock_engine.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>

#if defined(LIXTEEN_USE_KICAD_JSON_COMMON)
#include <json_common.h>
#else
#include <nlohmann/json.hpp>
#endif

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace lixteen::sch
{
namespace
{

constexpr const char* kAutoDateExpr     = "${CURRENT_DATE}";
constexpr const char* kAutoDateTimeExpr = "${CURRENT_DATE} ${CURRENT_TIME_LOCALE}";

std::string TrimCopy( std::string_view aSv )
{
    std::size_t b = 0;
    std::size_t e = aSv.size();
    while( b < e && std::isspace( static_cast<unsigned char>( aSv[b] ) ) )
        ++b;
    while( e > b && std::isspace( static_cast<unsigned char>( aSv[e - 1] ) ) )
        --e;
    return std::string( aSv.substr( b, e - b ) );
}

std::string FmtMm( double aVal )
{
    char buf[48]{};
    std::snprintf( buf, sizeof( buf ), "%.2f", aVal );
    return std::string( buf );
}

std::string EscapeSExpr( std::string_view aText )
{
    std::string out;
    out.reserve( aText.size() + 8 );
    for( char c : aText )
    {
        if( c == '\\' || c == '"' )
            out.push_back( '\\' );
        if( c != '\r' && c != '\n' )
            out.push_back( c );
    }
    return out;
}

std::string GetEnvUtf8( const char* aName )
{
#ifdef _WIN32
    char*  buf = nullptr;
    size_t len = 0;
    if( _dupenv_s( &buf, &len, aName ) == 0 && buf != nullptr )
    {
        std::string val( buf );
        std::free( buf );
        return val;
    }
    return {};
#else
    const char* v = std::getenv( aName );
    return v ? std::string( v ) : std::string();
#endif
}

std::filesystem::path PathFromUtf8( std::string_view aUtf8 )
{
    std::u8string u8;
    u8.reserve( aUtf8.size() );
    for( char c : aUtf8 )
        u8.push_back( static_cast<char8_t>( static_cast<unsigned char>( c ) ) );
    return std::filesystem::path( u8 );
}

std::string DefaultUserPrefsFilePath()
{
#ifdef _WIN32
    std::string appData = GetEnvUtf8( "APPDATA" );
    if( !appData.empty() )
    {
        std::filesystem::path p = std::filesystem::path( appData ) / "LixteenEDA" / "titleblock_defaults.json";
        return p.u8string().empty() ? p.string() : std::string( reinterpret_cast<const char*>( p.u8string().c_str() ) );
    }
#endif
    std::string home = GetEnvUtf8( "USERPROFILE" );
    if( home.empty() )
        home = GetEnvUtf8( "HOME" );
    if( !home.empty() )
    {
        std::filesystem::path p = std::filesystem::path( home ) / ".lixteen_eda" / "titleblock_defaults.json";
        return p.string();
    }
    return "titleblock_defaults.json";
}

struct RuntimeDefaultsStore
{
    std::mutex             mtx;
    bool                   loaded = false;
    TitleBlockUserDefaults data;
    std::atomic<uint64_t>  revision{ 1 };
};

RuntimeDefaultsStore& GetStore()
{
    static RuntimeDefaultsStore s_store;
    return s_store;
}

}  // namespace

const char* TitleBlockStyleToString( TitleBlockStyle aStyle )
{
    switch( aStyle )
    {
    case TitleBlockStyle::Classic3: return "classic3";
    case TitleBlockStyle::Ultra2:   return "ultra2";
    case TitleBlockStyle::Slim3:
    default:                        return "slim3";
    }
}

TitleBlockStyle TitleBlockStyleFromString( std::string_view aStr )
{
    if( aStr == "classic3" )
        return TitleBlockStyle::Classic3;
    if( aStr == "ultra2" )
        return TitleBlockStyle::Ultra2;
    return TitleBlockStyle::Slim3;
}

const char* TitleBlockLangToString( TitleBlockLang aLang )
{
    return aLang == TitleBlockLang::En ? "en" : "zh";
}

TitleBlockLang TitleBlockLangFromString( std::string_view aStr )
{
    return ( aStr == "en" || aStr == "EN" ) ? TitleBlockLang::En : TitleBlockLang::Zh;
}

const char* TitleBlockDateModeToString( TitleBlockDateMode aMode )
{
    switch( aMode )
    {
    case TitleBlockDateMode::AutoDateTime: return "auto_dt";
    case TitleBlockDateMode::Fixed:        return "fixed";
    case TitleBlockDateMode::AutoDate:
    default:                               return "auto_date";
    }
}

TitleBlockDateMode TitleBlockDateModeFromString( std::string_view aStr )
{
    if( aStr == "auto_dt" )
        return TitleBlockDateMode::AutoDateTime;
    if( aStr == "fixed" || aStr == "manual" )
        return TitleBlockDateMode::Fixed;
    return TitleBlockDateMode::AutoDate;
}

std::string StripLegacyAuthorPrefix( std::string_view aRaw )
{
    std::string s = TrimCopy( aRaw );
    static constexpr const char* kPrefixes[] = { "Author:", "author:", "AUTHOR:", "作者:", "作者：" };
    for( const char* pfx : kPrefixes )
    {
        const std::size_t n = std::char_traits<char>::length( pfx );
        if( s.size() >= n && s.compare( 0, n, pfx ) == 0 )
            return TrimCopy( std::string_view( s ).substr( n ) );
    }
    return s;
}

std::string InferRevisionFromProjectName( std::string_view aProjectName )
{
    const std::string s = TrimCopy( aProjectName );
    if( s.empty() )
        return "V1.0";

    // Look for trailing/delimited version patterns such as _v2, _V1.2, -v3.1, _revB
    for( std::size_t i = s.size(); i > 0; --i )
    {
        const std::size_t pos = i - 1;
        const char        ch  = s[pos];
        if( ch != 'v' && ch != 'V' )
            continue;

        const bool atBoundary = ( pos == 0 ) || s[pos - 1] == '_' || s[pos - 1] == '-'
                                || s[pos - 1] == ' ' || s[pos - 1] == '.';
        if( !atBoundary || pos + 1 >= s.size() )
            continue;

        if( !std::isdigit( static_cast<unsigned char>( s[pos + 1] ) ) )
            continue;

        std::size_t end = pos + 1;
        bool        hasDot = false;
        while( end < s.size() )
        {
            const char c = s[end];
            if( std::isdigit( static_cast<unsigned char>( c ) ) )
            {
                ++end;
            }
            else if( c == '.' && !hasDot && end + 1 < s.size()
                     && std::isdigit( static_cast<unsigned char>( s[end + 1] ) ) )
            {
                hasDot = true;
                ++end;
            }
            else
            {
                break;
            }
        }

        const bool endOk = ( end == s.size() ) || s[end] == '_' || s[end] == '-'
                           || s[end] == ' ' || s[end] == '.';
        if( endOk && end > pos + 1 )
        {
            std::string ver = s.substr( pos + 1, end - ( pos + 1 ) );
            if( !hasDot )
                ver += ".0";
            return "V" + ver;
        }
    }

    return "V1.0";
}

TitleBlockDateMode DetectDateModeFromRawDate( std::string_view aRawDate, TitleBlockDateMode aFallback )
{
    const std::string s = TrimCopy( aRawDate );
    if( s.empty() )
        return aFallback;
    if( s == kAutoDateExpr )
        return TitleBlockDateMode::AutoDate;
    if( s == kAutoDateTimeExpr || ( s.find( "${CURRENT_DATE}" ) != std::string::npos
                                    && s.find( "${CURRENT_TIME" ) != std::string::npos ) )
        return TitleBlockDateMode::AutoDateTime;
    return TitleBlockDateMode::Fixed;
}

std::string DateStringForMode( TitleBlockDateMode aMode, std::string_view aFixedDate )
{
    switch( aMode )
    {
    case TitleBlockDateMode::AutoDate:
        return kAutoDateExpr;
    case TitleBlockDateMode::AutoDateTime:
        return kAutoDateTimeExpr;
    case TitleBlockDateMode::Fixed:
    default:
        return TrimCopy( aFixedDate );
    }
}

ResolvedTitleBlockFields ResolveTitleBlockFields( const TitleBlockFields& aStored,
                                                  const TitleBlockAutoContext& aCtx )
{
    ResolvedTitleBlockFields out;

    // 1. Sheet Title (图纸名称)
    const std::string rawTitle = TrimCopy( aStored.sheetTitle );
    if( !rawTitle.empty() )
    {
        out.effective.sheetTitle = rawTitle;
        out.sheetTitleAuto       = false;
    }
    else
    {
        std::string autoName = TrimCopy( aCtx.sheetName );
        if( autoName.empty() || autoName == "/" || autoName == "Root" )
            autoName = TrimCopy( aCtx.fileNameStem );
        if( autoName.empty() )
            autoName = TrimCopy( aCtx.projectName );
        out.effective.sheetTitle = autoName;
        out.sheetTitleAuto       = true;
    }

    // 2. Project Name (项目名称)
    const std::string rawProj = TrimCopy( aStored.projectName );
    if( !rawProj.empty() )
    {
        out.effective.projectName = rawProj;
        out.projectNameAuto       = false;
    }
    else
    {
        out.effective.projectName = TrimCopy( aCtx.projectName );
        out.projectNameAuto       = true;
    }

    // 3. Company (公司)
    const std::string rawCompany = TrimCopy( aStored.company );
    if( !rawCompany.empty() )
    {
        out.effective.company = rawCompany;
        out.companyAuto       = false;
    }
    else
    {
        out.effective.company = TrimCopy( aCtx.rememberedCompany );
        out.companyAuto       = true;
    }

    // 4. Revision (版本)
    const std::string rawRev = TrimCopy( aStored.revision );
    if( !rawRev.empty() )
    {
        out.effective.revision = rawRev;
        out.revisionAuto       = false;
    }
    else
    {
        const std::string projRef = !out.effective.projectName.empty()
                                            ? out.effective.projectName
                                            : aCtx.projectName;
        out.effective.revision = InferRevisionFromProjectName( projRef );
        out.revisionAuto       = true;
    }

    // 5. Author (作者)
    const std::string rawAuthor = StripLegacyAuthorPrefix( aStored.author );
    if( !rawAuthor.empty() )
    {
        out.effective.author = rawAuthor;
        out.authorAuto       = false;
    }
    else
    {
        std::string cand = TrimCopy( aCtx.rememberedAuthor );
        if( cand.empty() )
            cand = TrimCopy( aCtx.gitUserName );
        if( cand.empty() )
            cand = TrimCopy( aCtx.osUserName );
        out.effective.author = cand;
        out.authorAuto       = true;
    }

    // 6. Reviewer (审核)
    const std::string rawRevBy = TrimCopy( aStored.reviewer );
    if( !rawRevBy.empty() )
    {
        out.effective.reviewer = rawRevBy;
        out.reviewerAuto       = false;
    }
    else
    {
        out.effective.reviewer = TrimCopy( aCtx.rememberedReviewer );
        out.reviewerAuto       = true;
    }

    // 7. Date (日期时间)
    const std::string rawDate = TrimCopy( aStored.date );
    if( rawDate.empty() )
    {
        const TitleBlockDateMode mode = ( aCtx.defaultDateMode == TitleBlockDateMode::Fixed )
                                                ? TitleBlockDateMode::AutoDate
                                                : aCtx.defaultDateMode;
        out.effective.dateMode = mode;
        out.effective.date     = DateStringForMode( mode, "" );
        out.dateAuto           = true;
    }
    else
    {
        out.effective.dateMode = DetectDateModeFromRawDate( rawDate, aCtx.defaultDateMode );
        out.effective.date     = rawDate;
        out.dateAuto           = ( out.effective.dateMode != TitleBlockDateMode::Fixed );
    }

    // 8. Notes (备注)
    const std::string rawNotes = TrimCopy( aStored.notes );
    if( !rawNotes.empty() )
    {
        out.effective.notes = rawNotes;
        out.notesAuto       = false;
    }
    else
    {
        out.effective.notes = TrimCopy( aCtx.rememberedNotes );
        out.notesAuto       = true;
    }

    // Combined Author / Reviewer without dangling slash
    if( !out.effective.author.empty() && !out.effective.reviewer.empty() )
        out.authorReviewerCombined = out.effective.author + " / " + out.effective.reviewer;
    else if( !out.effective.author.empty() )
        out.authorReviewerCombined = out.effective.author;
    else
        out.authorReviewerCombined = out.effective.reviewer;

    return out;
}

TitleBlockLayoutMetrics ComputeTitleBlockLayoutMetrics( double aPageWidthMm,
                                                        double aPageHeightMm,
                                                        const TitleBlockAdaptiveConfig& aCfg )
{
    TitleBlockLayoutMetrics m;
    m.pageWidthMm  = std::clamp( aPageWidthMm, 80.0, 3000.0 );
    m.pageHeightMm = std::clamp( aPageHeightMm, 60.0, 3000.0 );

    const double minSide = std::min( m.pageWidthMm, m.pageHeightMm );
    m.marginMm   = std::clamp( std::round( minSide * 0.032 ), 6.0, 11.0 );
    m.zoneBandMm = aCfg.showZones
                           ? std::clamp( std::round( minSide * 0.022 * 10.0 ) / 10.0, 4.5, 7.0 )
                           : 0.0;

    m.innerWidthMm  = std::max( 40.0, m.pageWidthMm - 2.0 * ( m.marginMm + m.zoneBandMm ) );
    m.innerHeightMm = std::max( 30.0, m.pageHeightMm - 2.0 * ( m.marginMm + m.zoneBandMm ) );

    double baseW = 112.0;
    double baseH = 18.0;
    if( aCfg.style == TitleBlockStyle::Classic3 )
    {
        baseW = 110.0;
        baseH = 17.5;
    }
    else if( aCfg.style == TitleBlockStyle::Ultra2 )
    {
        baseW = 100.0;
        baseH = 13.5;
    }

    double autoFactor = 1.0;
    if( aCfg.autoScale )
    {
        if( m.pageWidthMm >= 820.0 )
            autoFactor = 1.48;
        else if( m.pageWidthMm >= 580.0 )
            autoFactor = 1.28;
        else if( m.pageWidthMm >= 410.0 )
            autoFactor = 1.14;
        else if( m.pageWidthMm < 230.0 || minSide < 170.0 )
            autoFactor = 0.84;
    }

    const double clampedUser = std::clamp( aCfg.userScale, 0.75, 1.50 );
    double       scale       = autoFactor * clampedUser;
    double       tbW         = baseW * scale;
    double       tbH         = baseH * scale;

    // Never crowd small or narrow custom sheets
    const double maxW = m.innerWidthMm * 0.64;
    const double maxH = m.innerHeightMm * 0.25;
    if( tbW > maxW || tbH > maxH )
    {
        const double ratio = std::min( maxW / tbW, maxH / tbH );
        scale *= ratio;
        tbW *= ratio;
        tbH *= ratio;
    }

    m.effectiveScale = std::max( 0.45, scale );
    m.tbWidthMm      = tbW;
    m.tbHeightMm     = tbH;
    m.zoneCols       = std::clamp( static_cast<int>( std::lround( m.innerWidthMm / 50.0 ) ), 4, 12 );
    m.zoneRows       = std::clamp( static_cast<int>( std::lround( m.innerHeightMm / 48.0 ) ), 2, 8 );
    return m;
}

std::string BuildAdaptiveDrawingSheetSExpr( double aPageWidthMm,
                                            double aPageHeightMm,
                                            const TitleBlockAdaptiveConfig& aCfg )
{
    const TitleBlockLayoutMetrics m = ComputeTitleBlockLayoutMetrics( aPageWidthMm, aPageHeightMm, aCfg );
    const double z    = m.zoneBandMm;
    const double tbW  = m.tbWidthMm;
    const double tbH  = m.tbHeightMm;
    const double sc   = m.effectiveScale;
    const double lw   = std::max( 0.12, 0.16 * sc );
    const double lwTh = std::max( 0.10, 0.12 * sc );
    const double pad  = 1.35 * sc;

    const bool zh = ( aCfg.lang == TitleBlockLang::Zh );
    const char* lTitle   = zh ? "图纸名称" : "SHEET NAME";
    const char* lCompany = zh ? "公司"     : "COMPANY";
    const char* lProject = zh ? "项目名称" : "PROJECT";
    const char* lProjSht = zh ? "项目"     : "PROJ";
    const char* lRev     = zh ? "版本"     : "REV";
    const char* lAuthor  = zh ? "作者"     : "BY";
    const char* lCheck   = zh ? "审核"     : "CHK";
    const char* lDate    = zh ? "日期"     : "DATE";
    const char* lNotes   = zh ? "备注"     : "NOTE";
    const char* lSheet   = zh ? "页码"     : "SHEET";

    // Helpers in rbcorner coordinates (where (z, z) is the exact inner bottom-right corner)
    auto colX = [&]( double aFracFromLeft ) -> double { return z + tbW * ( 1.0 - aFracFromLeft ); };
    auto rowY = [&]( double aFracFromTop ) -> double { return z + tbH * ( 1.0 - aFracFromTop ); };

    std::ostringstream os;
    os << "(kicad_wks (version 20210606) (generator pl_editor)\n";
    os << "(setup (textsize " << FmtMm( 1.25 * sc ) << " " << FmtMm( 1.25 * sc ) << ")"
       << "(linewidth " << FmtMm( lw ) << ")(textlinewidth " << FmtMm( std::max( 0.10, 0.13 * sc ) ) << ")\n"
       << "(left_margin " << FmtMm( m.marginMm ) << ")(right_margin " << FmtMm( m.marginMm ) << ")"
       << "(top_margin " << FmtMm( m.marginMm ) << ")(bottom_margin " << FmtMm( m.marginMm ) << "))\n";

    auto addLine = [&]( double x1, double y1, double x2, double y2, double aW )
    {
        os << "(line (name \"\") (start " << FmtMm( x1 ) << " " << FmtMm( y1 ) << ") (end "
           << FmtMm( x2 ) << " " << FmtMm( y2 ) << ") (linewidth " << FmtMm( aW ) << "))\n";
    };

    auto addText = [&]( const std::string& aTxt, double aX, double aY, double aSizeMm,
                        double aMaxLenMm, double aMaxHeightMm, bool aBold, bool aCenter )
    {
        os << "(tbtext \"" << EscapeSExpr( aTxt ) << "\" (name \"\") (pos "
           << FmtMm( aX ) << " " << FmtMm( aY ) << ") ";
        if( aCenter )
            os << "(justify center) ";
        os << "(font (size " << FmtMm( aSizeMm ) << " " << FmtMm( aSizeMm ) << ")"
           << ( aBold ? " bold" : "" ) << ")";
        if( aMaxLenMm > 0.5 )
            os << " (maxlen " << FmtMm( aMaxLenMm ) << ")";
        if( aMaxHeightMm > 0.5 )
            os << " (maxheight " << FmtMm( aMaxHeightMm ) << ")";
        os << ")\n";
    };

    // 1. Page borders & optional adaptive coordinate zones
    if( aCfg.showZones && z > 0.1 )
    {
        os << "(rect (name \"frame_outer\") (start 0 0 ltcorner) (end 0 0) (linewidth "
           << FmtMm( lwTh ) << "))\n";
        os << "(rect (name \"frame_inner\") (start " << FmtMm( z ) << " " << FmtMm( z )
           << " ltcorner) (end " << FmtMm( z ) << " " << FmtMm( z ) << ") (linewidth "
           << FmtMm( lw * 1.15 ) << "))\n";

        const double colStep = m.innerWidthMm / static_cast<double>( m.zoneCols );
        const double rowStep = m.innerHeightMm / static_cast<double>( m.zoneRows );
        const double zFont   = std::clamp( z * 0.42, 1.2, 2.4 );

        for( int c = 0; c < m.zoneCols; ++c )
        {
            const double xLeft = z + c * colStep;
            const double xMid  = xLeft + 0.5 * colStep;
            if( c > 0 )
            {
                os << "(line (name \"\") (start " << FmtMm( xLeft ) << " 0 ltcorner) (end "
                   << FmtMm( xLeft ) << " " << FmtMm( z ) << " ltcorner) (linewidth " << FmtMm( lwTh ) << "))\n";
                os << "(line (name \"\") (start " << FmtMm( xLeft ) << " 0 lbcorner) (end "
                   << FmtMm( xLeft ) << " " << FmtMm( z ) << " lbcorner) (linewidth " << FmtMm( lwTh ) << "))\n";
            }
            const std::string numStr = std::to_string( c + 1 );
            os << "(tbtext \"" << numStr << "\" (name \"\") (pos " << FmtMm( xMid ) << " "
               << FmtMm( z * 0.5 ) << " ltcorner) (justify center) (font (size " << FmtMm( zFont ) << " "
               << FmtMm( zFont ) << ")))\n";
            os << "(tbtext \"" << numStr << "\" (name \"\") (pos " << FmtMm( xMid ) << " "
               << FmtMm( z * 0.5 ) << " lbcorner) (justify center) (font (size " << FmtMm( zFont ) << " "
               << FmtMm( zFont ) << ")))\n";
        }
        for( int r = 0; r < m.zoneRows; ++r )
        {
            const double yTop = z + r * rowStep;
            const double yMid = yTop + 0.5 * rowStep;
            if( r > 0 )
            {
                os << "(line (name \"\") (start 0 " << FmtMm( yTop ) << " ltcorner) (end "
                   << FmtMm( z ) << " " << FmtMm( yTop ) << " ltcorner) (linewidth " << FmtMm( lwTh ) << "))\n";
                os << "(line (name \"\") (start 0 " << FmtMm( yTop ) << " rtcorner) (end "
                   << FmtMm( z ) << " " << FmtMm( yTop ) << " rtcorner) (linewidth " << FmtMm( lwTh ) << "))\n";
            }
            const std::string chStr( 1, static_cast<char>( 'A' + ( r % 26 ) ) );
            os << "(tbtext \"" << chStr << "\" (name \"\") (pos " << FmtMm( z * 0.5 ) << " "
               << FmtMm( yMid ) << " ltcorner) (justify center) (font (size " << FmtMm( zFont ) << " "
               << FmtMm( zFont ) << ")))\n";
            os << "(tbtext \"" << chStr << "\" (name \"\") (pos " << FmtMm( z * 0.5 ) << " "
               << FmtMm( yMid ) << " rtcorner) (justify center) (font (size " << FmtMm( zFont ) << " "
               << FmtMm( zFont ) << ")))\n";
        }
    }
    else
    {
        os << "(rect (name \"frame_inner\") (start 0 0 ltcorner) (end 0 0) (linewidth "
           << FmtMm( lw * 1.15 ) << "))\n";
    }

    // 2. Title block outer frame anchored to inner bottom-right corner (z, z)
    os << "(rect (name \"tb_box\") (start " << FmtMm( colX( 0.0 ) ) << " " << FmtMm( rowY( 0.0 ) )
       << ") (end " << FmtMm( colX( 1.0 ) ) << " " << FmtMm( rowY( 1.0 ) )
       << ") (linewidth " << FmtMm( lw * 1.25 ) << "))\n";

    const double fTiny  = 0.92 * sc;
    const double fSmall = 1.12 * sc;
    const double fVal   = 1.26 * sc;
    const double fTitle = 1.68 * sc;

    if( aCfg.style == TitleBlockStyle::Slim3 )
    {
        // Row 1 (0.00 -> 0.40): 图纸名称 (66%) | 公司 (34%)
        // Row 2 (0.40 -> 0.70): 项目名称 (42%) | 版本 (14%) | 作者 (22%) | 审核 (22%)
        // Row 3 (0.70 -> 1.00): 日期 (42%) | 备注 (32%) | 图幅 · 页码 (26%)
        addLine( colX( 0.0 ), rowY( 0.40 ), colX( 1.0 ), rowY( 0.40 ), lw );
        addLine( colX( 0.0 ), rowY( 0.70 ), colX( 1.0 ), rowY( 0.70 ), lwTh );

        // Row 1 divider & text
        addLine( colX( 0.66 ), rowY( 0.0 ), colX( 0.66 ), rowY( 0.40 ), lwTh );
        addText( lTitle, colX( 0.0 ) - pad, rowY( 0.11 ), fTiny, tbW * 0.64 - pad * 2.0, tbH * 0.14, false, false );
        addText( "${TITLE}", colX( 0.0 ) - pad, rowY( 0.28 ), fTitle, tbW * 0.66 - pad * 2.2, tbH * 0.22, true, false );
        addText( lCompany, colX( 0.66 ) - pad, rowY( 0.11 ), fTiny, tbW * 0.32 - pad * 2.0, tbH * 0.14, false, false );
        addText( "${COMPANY}", colX( 0.66 ) - pad, rowY( 0.28 ), fVal, tbW * 0.34 - pad * 2.2, tbH * 0.20, true, false );

        // Row 2 dividers & text
        addLine( colX( 0.42 ), rowY( 0.40 ), colX( 0.42 ), rowY( 0.70 ), lwTh );
        addLine( colX( 0.56 ), rowY( 0.40 ), colX( 0.56 ), rowY( 0.70 ), lwTh );
        addLine( colX( 0.78 ), rowY( 0.40 ), colX( 0.78 ), rowY( 0.70 ), lwTh );
        const double y2 = rowY( 0.55 );
        addText( std::string( lProject ) + ": ${COMMENT2}", colX( 0.0 ) - pad, y2, fSmall, tbW * 0.42 - pad * 2.0, tbH * 0.22, false, false );
        addText( std::string( lRev ) + ": ${REVISION}", colX( 0.42 ) - pad, y2, fSmall, tbW * 0.14 - pad * 1.8, tbH * 0.22, true, false );
        addText( std::string( lAuthor ) + ": ${COMMENT1}", colX( 0.56 ) - pad, y2, fSmall, tbW * 0.22 - pad * 1.8, tbH * 0.22, false, false );
        addText( std::string( lCheck ) + ": ${COMMENT3}", colX( 0.78 ) - pad, y2, fSmall, tbW * 0.22 - pad * 1.8, tbH * 0.22, false, false );

        // Row 3 dividers & text
        addLine( colX( 0.42 ), rowY( 0.70 ), colX( 0.42 ), rowY( 1.0 ), lwTh );
        addLine( colX( 0.74 ), rowY( 0.70 ), colX( 0.74 ), rowY( 1.0 ), lwTh );
        const double y3 = rowY( 0.85 );
        addText( std::string( lDate ) + ": ${ISSUE_DATE}", colX( 0.0 ) - pad, y3, fSmall, tbW * 0.42 - pad * 2.0, tbH * 0.22, false, false );
        addText( std::string( lNotes ) + ": ${COMMENT4}", colX( 0.42 ) - pad, y3, fSmall, tbW * 0.32 - pad * 2.0, tbH * 0.22, false, false );
        addText( "${PAPER} · " + std::string( lSheet ) + " ${#}/${##}", colX( 0.87 ), y3, fSmall, tbW * 0.25 - pad * 1.4, tbH * 0.22, true, true );
    }
    else if( aCfg.style == TitleBlockStyle::Classic3 )
    {
        // Row 1 (0.00 -> 0.40): 图纸名称 (67%) | 公司 (33%)
        // Row 2 (0.40 -> 0.70): 图幅 (12%) | 项目名称 (46%) | 版本 (14%) | 作者/审核 (28%)
        // Row 3 (0.70 -> 1.00): 日期 (42%) | 备注 (32%) | 页码 X / N (26%)
        addLine( colX( 0.0 ), rowY( 0.40 ), colX( 1.0 ), rowY( 0.40 ), lw );
        addLine( colX( 0.0 ), rowY( 0.70 ), colX( 1.0 ), rowY( 0.70 ), lwTh );

        addLine( colX( 0.67 ), rowY( 0.0 ), colX( 0.67 ), rowY( 0.40 ), lwTh );
        addText( lTitle, colX( 0.0 ) - pad, rowY( 0.11 ), fTiny, tbW * 0.65 - pad * 2.0, tbH * 0.14, false, false );
        addText( "${TITLE}", colX( 0.0 ) - pad, rowY( 0.28 ), fTitle, tbW * 0.67 - pad * 2.2, tbH * 0.22, true, false );
        addText( lCompany, colX( 0.67 ) - pad, rowY( 0.11 ), fTiny, tbW * 0.31 - pad * 2.0, tbH * 0.14, false, false );
        addText( "${COMPANY}", colX( 0.67 ) - pad, rowY( 0.28 ), fVal, tbW * 0.33 - pad * 2.2, tbH * 0.20, true, false );

        addLine( colX( 0.12 ), rowY( 0.40 ), colX( 0.12 ), rowY( 0.70 ), lw );
        addLine( colX( 0.58 ), rowY( 0.40 ), colX( 0.58 ), rowY( 0.70 ), lw );
        addLine( colX( 0.72 ), rowY( 0.40 ), colX( 0.72 ), rowY( 0.70 ), lwTh );
        const double y2 = rowY( 0.55 );
        addText( "${PAPER}", colX( 0.06 ), y2, fVal, tbW * 0.11, tbH * 0.22, true, true );
        addText( std::string( lProject ) + ": ${COMMENT2}", colX( 0.12 ) - pad, y2, fSmall, tbW * 0.46 - pad * 2.0, tbH * 0.22, true, false );
        addText( "${REVISION}", colX( 0.65 ), y2, fVal, tbW * 0.13, tbH * 0.22, true, true );
        addText( "${COMMENT9}", colX( 0.72 ) - pad, y2, fSmall, tbW * 0.28 - pad * 2.0, tbH * 0.22, false, false );

        addLine( colX( 0.42 ), rowY( 0.70 ), colX( 0.42 ), rowY( 1.0 ), lwTh );
        addLine( colX( 0.74 ), rowY( 0.70 ), colX( 0.74 ), rowY( 1.0 ), lwTh );
        const double y3 = rowY( 0.85 );
        addText( std::string( lDate ) + ": ${ISSUE_DATE}", colX( 0.0 ) - pad, y3, fSmall, tbW * 0.42 - pad * 2.0, tbH * 0.22, false, false );
        addText( "${COMMENT4}", colX( 0.42 ) - pad, y3, fSmall, tbW * 0.32 - pad * 2.0, tbH * 0.22, false, false );
        addText( std::string( lSheet ) + " ${#} / ${##}", colX( 0.87 ), y3, fSmall, tbW * 0.25, tbH * 0.22, true, true );
    }
    else
    {
        // Ultra2 (2-row ultra-slim):
        // Row 1 (0.00 -> 0.54): 图纸名称 (58%) | 公司 (25%) | 版本 · 图幅 (17%)
        // Row 2 (0.54 -> 1.00): 项目名称 (38%) | 作者/审核 (22%) | 日期 (26%) | 页码 (14%)
        addLine( colX( 0.0 ), rowY( 0.54 ), colX( 1.0 ), rowY( 0.54 ), lw );
        addLine( colX( 0.58 ), rowY( 0.0 ), colX( 0.58 ), rowY( 0.54 ), lwTh );
        addLine( colX( 0.83 ), rowY( 0.0 ), colX( 0.83 ), rowY( 0.54 ), lwTh );

        addText( lTitle, colX( 0.0 ) - pad, rowY( 0.14 ), fTiny * 0.95, tbW * 0.56 - pad * 2.0, tbH * 0.18, false, false );
        addText( "${TITLE}", colX( 0.0 ) - pad, rowY( 0.37 ), fTitle * 0.90, tbW * 0.58 - pad * 2.2, tbH * 0.28, true, false );
        addText( lCompany, colX( 0.58 ) - pad, rowY( 0.14 ), fTiny * 0.95, tbW * 0.24 - pad * 1.8, tbH * 0.18, false, false );
        addText( "${COMPANY}", colX( 0.58 ) - pad, rowY( 0.37 ), fSmall * 1.05, tbW * 0.25 - pad * 1.8, tbH * 0.26, true, false );
        addText( "${REVISION} · ${PAPER}", colX( 0.915 ), rowY( 0.28 ), fSmall, tbW * 0.16, tbH * 0.30, true, true );

        addLine( colX( 0.38 ), rowY( 0.54 ), colX( 0.38 ), rowY( 1.0 ), lwTh );
        addLine( colX( 0.60 ), rowY( 0.54 ), colX( 0.60 ), rowY( 1.0 ), lwTh );
        addLine( colX( 0.86 ), rowY( 0.54 ), colX( 0.86 ), rowY( 1.0 ), lwTh );
        const double y2 = rowY( 0.77 );
        addText( std::string( lProjSht ) + ": ${COMMENT2}", colX( 0.0 ) - pad, y2, fSmall * 0.96, tbW * 0.38 - pad * 2.0, tbH * 0.30, false, false );
        addText( "${COMMENT9}", colX( 0.38 ) - pad, y2, fSmall * 0.96, tbW * 0.22 - pad * 1.8, tbH * 0.30, false, false );
        addText( "${ISSUE_DATE}", colX( 0.60 ) - pad, y2, fSmall * 0.92, tbW * 0.26 - pad * 1.8, tbH * 0.30, false, false );
        addText( "${#}/${##}", colX( 0.93 ), y2, fSmall, tbW * 0.13, tbH * 0.30, true, true );
    }

    os << ")\n";
    return os.str();
}

std::uint64_t ComputeTitleBlockLayoutCacheKey( double aPageWidthMm,
                                               double aPageHeightMm,
                                               const TitleBlockAdaptiveConfig& aCfg )
{
    const uint64_t w10   = static_cast<uint64_t>( std::llround( std::clamp( aPageWidthMm, 1.0, 9999.0 ) * 10.0 ) );
    const uint64_t h10   = static_cast<uint64_t>( std::llround( std::clamp( aPageHeightMm, 1.0, 9999.0 ) * 10.0 ) );
    const uint64_t sc100 = static_cast<uint64_t>( std::llround( std::clamp( aCfg.userScale, 0.5, 2.0 ) * 100.0 ) );
    uint64_t       key   = ( w10 << 40 ) ^ ( h10 << 20 ) ^ ( sc100 << 8 );
    key ^= ( static_cast<uint64_t>( aCfg.style ) & 0x7ULL );
    key ^= ( static_cast<uint64_t>( aCfg.lang ) & 0x3ULL ) << 3;
    key ^= ( aCfg.showZones ? 1ULL : 0ULL ) << 5;
    key ^= ( aCfg.autoScale ? 1ULL : 0ULL ) << 6;
    return key;
}

std::string DetectSystemUserName()
{
#ifdef _WIN32
    wchar_t wbuf[256]{};
    DWORD   sz = static_cast<DWORD>( std::size( wbuf ) );
    if( ::GetUserNameW( wbuf, &sz ) && sz > 1 )
    {
        const int need = ::WideCharToMultiByte( CP_UTF8, 0, wbuf, -1, nullptr, 0, nullptr, nullptr );
        if( need > 1 )
        {
            std::string utf8( static_cast<std::size_t>( need - 1 ), '\0' );
            ::WideCharToMultiByte( CP_UTF8, 0, wbuf, -1, utf8.data(), need, nullptr, nullptr );
            return TrimCopy( utf8 );
        }
    }
#endif
    std::string u = GetEnvUtf8( "USERNAME" );
    if( u.empty() )
        u = GetEnvUtf8( "USER" );
    return TrimCopy( u );
}

std::string DetectGitUserName()
{
    std::string home = GetEnvUtf8( "USERPROFILE" );
    if( home.empty() )
        home = GetEnvUtf8( "HOME" );
    if( home.empty() )
        return {};

    std::error_code ec;
    const auto cfgPath = std::filesystem::path( home ) / ".gitconfig";
    if( !std::filesystem::is_regular_file( cfgPath, ec ) )
        return {};

    std::ifstream ifs( cfgPath );
    if( !ifs.is_open() )
        return {};

    std::string line;
    bool        inUserSection = false;
    while( std::getline( ifs, line ) )
    {
        const std::string t = TrimCopy( line );
        if( t.empty() || t[0] == '#' || t[0] == ';' )
            continue;
        if( t.front() == '[' )
        {
            inUserSection = ( t.rfind( "[user]", 0 ) == 0 );
            continue;
        }
        if( inUserSection )
        {
            const std::size_t eq = t.find( '=' );
            if( eq != std::string::npos )
            {
                const std::string key = TrimCopy( std::string_view( t ).substr( 0, eq ) );
                if( key == "name" )
                {
                    std::string val = TrimCopy( std::string_view( t ).substr( eq + 1 ) );
                    if( val.size() >= 2 && val.front() == '"' && val.back() == '"' )
                        val = val.substr( 1, val.size() - 2 );
                    return TrimCopy( val );
                }
            }
        }
    }
    return {};
}

std::string FormatCurrentLocalDateIso()
{
    const std::time_t now = std::time( nullptr );
    std::tm           tmLocal{};
#ifdef _WIN32
    localtime_s( &tmLocal, &now );
#else
    localtime_r( &now, &tmLocal );
#endif
    char buf[32]{};
    std::strftime( buf, sizeof( buf ), "%Y-%m-%d", &tmLocal );
    return std::string( buf );
}

std::string FormatCurrentLocalDateTime()
{
    const std::time_t now = std::time( nullptr );
    std::tm           tmLocal{};
#ifdef _WIN32
    localtime_s( &tmLocal, &now );
#else
    localtime_r( &now, &tmLocal );
#endif
    char buf[32]{};
    std::strftime( buf, sizeof( buf ), "%Y-%m-%d %H:%M", &tmLocal );
    return std::string( buf );
}

bool LoadTitleBlockDefaultsFromFile( const std::string& aPathUtf8, TitleBlockUserDefaults& aOut )
{
    std::error_code ec;
    const std::filesystem::path p = PathFromUtf8( aPathUtf8 );
    if( !std::filesystem::is_regular_file( p, ec ) )
        return false;

    std::ifstream ifs( p, std::ios::binary );
    if( !ifs.is_open() )
        return false;

    const std::string content( ( std::istreambuf_iterator<char>( ifs ) ),
                               std::istreambuf_iterator<char>() );
    const nlohmann::json j = nlohmann::json::parse( content, nullptr, false );
    if( !j.is_object() )
        return false;

    TitleBlockUserDefaults d;
    d.config.style     = TitleBlockStyleFromString( j.value( "style", std::string( "slim3" ) ) );
    d.config.lang      = TitleBlockLangFromString( j.value( "lang", std::string( "zh" ) ) );
    d.config.showZones = j.value( "show_zones", false );
    d.config.autoScale = j.value( "auto_scale", true );
    d.config.userScale = std::clamp( j.value( "user_scale", 1.0 ), 0.75, 1.50 );
    d.defaultDateMode  = TitleBlockDateModeFromString( j.value( "date_mode", std::string( "auto_date" ) ) );
    d.company          = j.value( "company", std::string() );
    d.author           = j.value( "author", std::string() );
    d.reviewer         = j.value( "reviewer", std::string() );
    d.notes            = j.value( "notes", std::string() );
    aOut               = std::move( d );
    return true;
}

bool SaveTitleBlockDefaultsToFile( const std::string& aPathUtf8, const TitleBlockUserDefaults& aDefaults )
{
    std::error_code ec;
    const std::filesystem::path p = PathFromUtf8( aPathUtf8 );
    if( p.has_parent_path() )
        std::filesystem::create_directories( p.parent_path(), ec );

    nlohmann::json j = {
        { "style", TitleBlockStyleToString( aDefaults.config.style ) },
        { "lang", TitleBlockLangToString( aDefaults.config.lang ) },
        { "show_zones", aDefaults.config.showZones },
        { "auto_scale", aDefaults.config.autoScale },
        { "user_scale", std::clamp( aDefaults.config.userScale, 0.75, 1.50 ) },
        { "date_mode", TitleBlockDateModeToString( aDefaults.defaultDateMode ) },
        { "company", aDefaults.company },
        { "author", aDefaults.author },
        { "reviewer", aDefaults.reviewer },
        { "notes", aDefaults.notes },
    };

    std::ofstream ofs( p, std::ios::binary | std::ios::trunc );
    if( !ofs.is_open() )
        return false;
    const std::string dumpStr = j.dump( 2 );
    ofs.write( dumpStr.data(), static_cast<std::streamsize>( dumpStr.size() ) );
    return ofs.good();
}

TitleBlockUserDefaults GetActiveTitleBlockDefaults()
{
    auto& st = GetStore();
    std::lock_guard<std::mutex> lk( st.mtx );
    if( !st.loaded )
    {
        LoadTitleBlockDefaultsFromFile( DefaultUserPrefsFilePath(), st.data );
        st.loaded = true;
    }
    return st.data;
}

void SetActiveTitleBlockDefaults( const TitleBlockUserDefaults& aDefaults, bool aPersistToDisk )
{
    auto& st = GetStore();
    {
        std::lock_guard<std::mutex> lk( st.mtx );
        st.data                  = aDefaults;
        st.data.config.userScale = std::clamp( st.data.config.userScale, 0.75, 1.50 );
        st.loaded                = true;
    }
    st.revision.fetch_add( 1, std::memory_order_relaxed );
    if( aPersistToDisk )
        SaveTitleBlockDefaultsToFile( DefaultUserPrefsFilePath(), aDefaults );
}

std::uint64_t GetTitleBlockDefaultsRevision()
{
    return GetStore().revision.load( std::memory_order_relaxed );
}

BoardFrameCollisionInfo EvaluateBoardFrameCollision(
        double aPageWidthMm, double aPageHeightMm, const TitleBlockAdaptiveConfig& aCfg,
        bool aHasBoard, double aMinXMm, double aMinYMm, double aMaxXMm, double aMaxYMm,
        bool aFrameVisible )
{
    const TitleBlockLayoutMetrics m   = ComputeTitleBlockLayoutMetrics( aPageWidthMm, aPageHeightMm, aCfg );
    const double                  ins = m.marginMm + m.zoneBandMm;

    BoardFrameCollisionInfo info;
    info.hasBoard      = aHasBoard && ( aMaxXMm > aMinXMm + 0.05 ) && ( aMaxYMm > aMinYMm + 0.05 );
    info.innerLeftMm   = ins;
    info.innerTopMm    = ins;
    info.innerRightMm  = m.pageWidthMm - ins;
    info.innerBottomMm = m.pageHeightMm - ins;
    info.tbRightMm     = info.innerRightMm;
    info.tbBottomMm    = info.innerBottomMm;
    info.tbLeftMm      = std::max( info.innerLeftMm, info.tbRightMm - m.tbWidthMm );
    info.tbTopMm       = std::max( info.innerTopMm, info.tbBottomMm - m.tbHeightMm );

    if( !info.hasBoard || !aFrameVisible )
        return info;

    constexpr double kTolMm = 0.5;
    info.outsideFrame = ( aMinXMm < info.innerLeftMm - kTolMm )
                        || ( aMinYMm < info.innerTopMm - kTolMm )
                        || ( aMaxXMm > info.innerRightMm + kTolMm )
                        || ( aMaxYMm > info.innerBottomMm + kTolMm );

    const double ix1 = std::max( aMinXMm, info.tbLeftMm );
    const double iy1 = std::max( aMinYMm, info.tbTopMm );
    const double ix2 = std::min( aMaxXMm, info.tbRightMm );
    const double iy2 = std::min( aMaxYMm, info.tbBottomMm );
    info.hitsTitleBlock = ( ix2 > ix1 + kTolMm ) && ( iy2 > iy1 + kTolMm );
    return info;
}

BoardAutoFitResult ComputeBoardAutoFitPage(
        const TitleBlockAdaptiveConfig& aCfg, bool aHasBoard,
        double aMinXMm, double aMinYMm, double aMaxXMm, double aMaxYMm,
        bool aCustomTight, bool aKeepBoardCoords )
{
    BoardAutoFitResult res;
    if( !aHasBoard || aMaxXMm <= aMinXMm + 0.05 || aMaxYMm <= aMinYMm + 0.05 )
    {
        res.sizeCode     = "A4";
        res.isCustom     = false;
        res.portrait     = false;
        res.pageWidthMm  = 297.0;
        res.pageHeightMm = 210.0;
        return res;
    }

    const double boardW = aMaxXMm - aMinXMm;
    const double boardH = aMaxYMm - aMinYMm;

    auto fitsInPlaceCleanly = [&]( double aPageW, double aPageH ) -> bool
    {
        const TitleBlockLayoutMetrics m         = ComputeTitleBlockLayoutMetrics( aPageW, aPageH, aCfg );
        const double                  ins       = m.marginMm + m.zoneBandMm;
        const double                  edgeClear = 0.5;
        if( aMinXMm < ins + edgeClear || aMinYMm < ins + edgeClear )
            return false;
        if( aMaxXMm > aPageW - ins - edgeClear || aMaxYMm > aPageH - ins - edgeClear )
            return false;
        const double tbLeft     = aPageW - ins - m.tbWidthMm;
        const double tbTop      = aPageH - ins - m.tbHeightMm;
        const bool   clearAbove = ( aMaxYMm <= tbTop - 4.0 );
        const bool   clearLeft  = ( aMaxXMm <= tbLeft - 4.0 );
        return clearAbove || clearLeft;
    };

    auto computeCenterShift = [&]( double aPageW, double aPageH, double& aOutDx, double& aOutDy ) -> bool
    {
        const TitleBlockLayoutMetrics m       = ComputeTitleBlockLayoutMetrics( aPageW, aPageH, aCfg );
        const double                  ins     = m.marginMm + m.zoneBandMm;
        const double                  pad     = 8.0;
        const double                  innerW  = std::max( 20.0, aPageW - 2.0 * ins );
        const double                  innerH  = std::max( 20.0, aPageH - 2.0 * ins );
        const double                  safeH   = std::max( 10.0, innerH - m.tbHeightMm - pad );
        const double                  safeW   = std::max( 10.0, innerW - m.tbWidthMm - pad );

        // Prefer centering above the bottom-right title block band (balanced engineering look)
        if( boardW + 2.0 * pad <= innerW && boardH + 2.0 * pad <= safeH )
        {
            const double targetMinX = ins + ( innerW - boardW ) * 0.5;
            const double targetMinY = ins + std::max( pad, ( safeH - boardH ) * 0.5 );
            aOutDx = std::round( targetMinX - aMinXMm );
            aOutDy = std::round( targetMinY - aMinYMm );
            return true;
        }
        // Fallback: fit to the left of title block if tall narrow board
        if( boardW + 2.0 * pad <= safeW && boardH + 2.0 * pad <= innerH )
        {
            const double targetMinX = ins + std::max( pad, ( safeW - boardW ) * 0.5 );
            const double targetMinY = ins + ( innerH - boardH ) * 0.5;
            aOutDx = std::round( targetMinX - aMinXMm );
            aOutDy = std::round( targetMinY - aMinYMm );
            return true;
        }
        return false;
    };

    if( !aCustomTight )
    {
        struct IsoSpec
        {
            const char* code;
            double      landW;
            double      landH;
        };
        static constexpr IsoSpec kIso[] = {
            { "A4", 297.0, 210.0 },
            { "A3", 420.0, 297.0 },
            { "A2", 594.0, 420.0 },
            { "A1", 841.0, 594.0 },
            { "A0", 1189.0, 841.0 },
        };
        const bool preferPortrait = ( boardH > boardW * 1.18 );

        for( const auto& sp : kIso )
        {
            const double candW[2]    = { preferPortrait ? sp.landH : sp.landW, preferPortrait ? sp.landW : sp.landH };
            const double candH[2]    = { preferPortrait ? sp.landW : sp.landH, preferPortrait ? sp.landH : sp.landW };
            const bool   candPort[2] = { preferPortrait, !preferPortrait };

            for( int k = 0; k < 2; ++k )
            {
                if( aKeepBoardCoords && fitsInPlaceCleanly( candW[k], candH[k] ) )
                {
                    res.sizeCode     = sp.code;
                    res.isCustom     = false;
                    res.portrait     = candPort[k];
                    res.pageWidthMm  = candW[k];
                    res.pageHeightMm = candH[k];
                    res.shiftXMm     = 0.0;
                    res.shiftYMm     = 0.0;
                    res.movedBoard   = false;
                    return res;
                }
                double dx = 0.0, dy = 0.0;
                if( computeCenterShift( candW[k], candH[k], dx, dy ) )
                {
                    res.sizeCode     = sp.code;
                    res.isCustom     = false;
                    res.portrait     = candPort[k];
                    res.pageWidthMm  = candW[k];
                    res.pageHeightMm = candH[k];
                    res.shiftXMm     = dx;
                    res.shiftYMm     = dy;
                    res.movedBoard   = ( std::abs( dx ) > 0.05 || std::abs( dy ) > 0.05 );
                    return res;
                }
            }
        }
    }

    // Tight custom page (or board exceeds A0)
    const double baseTbH = ( aCfg.style == TitleBlockStyle::Ultra2 ) ? 18.0 : 24.0;
    const double zoneAdd = aCfg.showZones ? 14.0 : 0.0;

    if( aKeepBoardCoords && aMinXMm >= 14.0 + zoneAdd * 0.5 && aMinYMm >= 14.0 + zoneAdd * 0.5 )
    {
        const double cw = std::clamp( std::ceil( ( aMaxXMm + 20.0 + zoneAdd * 0.5 ) / 10.0 ) * 10.0, 140.0, 2000.0 );
        const double ch = std::clamp( std::ceil( ( aMaxYMm + baseTbH + 22.0 + zoneAdd * 0.5 ) / 10.0 ) * 10.0, 100.0, 2000.0 );
        if( fitsInPlaceCleanly( cw, ch ) )
        {
            res.sizeCode     = "User";
            res.isCustom     = true;
            res.portrait     = ( ch > cw );
            res.pageWidthMm  = cw;
            res.pageHeightMm = ch;
            res.shiftXMm     = 0.0;
            res.shiftYMm     = 0.0;
            res.movedBoard   = false;
            return res;
        }
    }

    const double cw = std::clamp( std::ceil( ( boardW + 44.0 + zoneAdd ) / 10.0 ) * 10.0, 140.0, 2000.0 );
    const double ch = std::clamp( std::ceil( ( boardH + baseTbH + 38.0 + zoneAdd ) / 10.0 ) * 10.0, 100.0, 2000.0 );
    double dx = 0.0, dy = 0.0;
    computeCenterShift( cw, ch, dx, dy );
    res.sizeCode     = "User";
    res.isCustom     = true;
    res.portrait     = ( ch > cw );
    res.pageWidthMm  = cw;
    res.pageHeightMm = ch;
    res.shiftXMm     = dx;
    res.shiftYMm     = dy;
    res.movedBoard   = ( std::abs( dx ) > 0.05 || std::abs( dy ) > 0.05 );
    return res;
}

int HealCorruptedSchematicTextSizeIu( int aSizeIu, int aDefaultIu )
{
    if( aSizeIu > 300000 )
    {
        int v = aSizeIu;
        while( v > 300000 )
        {
            v = static_cast<int>( std::lround( static_cast<double>( v ) / 254.0 ) );
        }
        if( v <= 3600 )
        {
            v = aDefaultIu;
        }
        return v;
    }
    return aSizeIu;
}

}  // namespace lixteen::sch
