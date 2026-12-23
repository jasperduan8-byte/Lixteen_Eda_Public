#pragma once

#if defined(LIXTEEN_STANDALONE_CORE)
#define LIXTEEN_SCH_TB_API
#elif defined(LIXTEEN_BUILD_KICAD_HOST)
#include <kicommon.h>
#define LIXTEEN_SCH_TB_API KICOMMON_API
#else
#include <kicommon.h>
#define LIXTEEN_SCH_TB_API KICOMMON_API
#endif

#include <cstdint>
#include <string>
#include <string_view>

namespace lixteen::sch
{

enum class TitleBlockStyle : int
{
    Slim3    = 0,  // 3-row compact engineering layout (default)
    Classic3 = 1,  // 3-row classic two-zone industrial layout
    Ultra2   = 2   // 2-row ultra-slim space-saving layout
};

enum class TitleBlockLang : int
{
    Zh = 0,
    En = 1
};

enum class TitleBlockDateMode : int
{
    AutoDate     = 0,  // Dynamic ${CURRENT_DATE}
    AutoDateTime = 1,  // Dynamic ${CURRENT_DATE} ${CURRENT_TIME_LOCALE}
    Fixed        = 2   // User-specified fixed date/time text
};

struct TitleBlockAdaptiveConfig
{
    TitleBlockStyle style     = TitleBlockStyle::Slim3;
    TitleBlockLang  lang      = TitleBlockLang::Zh;
    bool            showZones = false;
    bool            autoScale = true;
    double          userScale = 1.0;  // Clamped to [0.75, 1.50]
};

struct TitleBlockUserDefaults
{
    TitleBlockAdaptiveConfig config;
    TitleBlockDateMode       defaultDateMode = TitleBlockDateMode::AutoDate;
    std::string              company;
    std::string              author;
    std::string              reviewer;
    std::string              notes;
};

struct TitleBlockAutoContext
{
    std::string projectName;
    std::string sheetName;
    std::string fileNameStem;
    std::string osUserName;
    std::string gitUserName;
    std::string rememberedCompany;
    std::string rememberedAuthor;
    std::string rememberedReviewer;
    std::string rememberedNotes;
    TitleBlockDateMode defaultDateMode = TitleBlockDateMode::AutoDate;
};

// Raw fields mapped cleanly onto KiCad TITLE_BLOCK slots:
//   sheetTitle  <-> TITLE_BLOCK::GetTitle()
//   company     <-> TITLE_BLOCK::GetCompany()
//   revision    <-> TITLE_BLOCK::GetRevision()
//   date        <-> TITLE_BLOCK::GetDate()
//   author      <-> TITLE_BLOCK::GetComment(0)  (strips legacy "Author: " prefix on read)
//   projectName <-> TITLE_BLOCK::GetComment(1)
//   reviewer    <-> TITLE_BLOCK::GetComment(2)
//   notes       <-> TITLE_BLOCK::GetComment(3)
struct TitleBlockFields
{
    std::string        sheetTitle;
    std::string        projectName;
    std::string        company;
    std::string        revision;
    std::string        author;
    std::string        reviewer;
    std::string        date;
    std::string        notes;
    TitleBlockDateMode dateMode = TitleBlockDateMode::AutoDate;
};

struct ResolvedTitleBlockFields
{
    TitleBlockFields effective;
    std::string      authorReviewerCombined;
    bool             sheetTitleAuto  = false;
    bool             projectNameAuto = false;
    bool             companyAuto     = false;
    bool             revisionAuto    = false;
    bool             authorAuto      = false;
    bool             reviewerAuto    = false;
    bool             dateAuto        = false;
    bool             notesAuto       = false;
};

struct TitleBlockLayoutMetrics
{
    double pageWidthMm    = 297.0;
    double pageHeightMm   = 210.0;
    double marginMm       = 8.0;
    double zoneBandMm     = 0.0;
    double innerWidthMm   = 281.0;
    double innerHeightMm  = 194.0;
    double tbWidthMm      = 112.0;
    double tbHeightMm     = 18.0;
    double effectiveScale = 1.0;
    int    zoneCols       = 6;
    int    zoneRows       = 4;
};

LIXTEEN_SCH_TB_API const char* TitleBlockStyleToString( TitleBlockStyle aStyle );
LIXTEEN_SCH_TB_API TitleBlockStyle TitleBlockStyleFromString( std::string_view aStr );
LIXTEEN_SCH_TB_API const char* TitleBlockLangToString( TitleBlockLang aLang );
LIXTEEN_SCH_TB_API TitleBlockLang TitleBlockLangFromString( std::string_view aStr );
LIXTEEN_SCH_TB_API const char* TitleBlockDateModeToString( TitleBlockDateMode aMode );
LIXTEEN_SCH_TB_API TitleBlockDateMode TitleBlockDateModeFromString( std::string_view aStr );

LIXTEEN_SCH_TB_API std::string StripLegacyAuthorPrefix( std::string_view aRaw );
LIXTEEN_SCH_TB_API std::string InferRevisionFromProjectName( std::string_view aProjectName );
LIXTEEN_SCH_TB_API TitleBlockDateMode DetectDateModeFromRawDate( std::string_view aRawDate,
                                                                 TitleBlockDateMode aFallback );
LIXTEEN_SCH_TB_API std::string DateStringForMode( TitleBlockDateMode aMode,
                                                  std::string_view aFixedDate );

LIXTEEN_SCH_TB_API ResolvedTitleBlockFields ResolveTitleBlockFields(
        const TitleBlockFields& aStored, const TitleBlockAutoContext& aCtx );

LIXTEEN_SCH_TB_API TitleBlockLayoutMetrics ComputeTitleBlockLayoutMetrics(
        double aPageWidthMm, double aPageHeightMm, const TitleBlockAdaptiveConfig& aCfg );

// Generates a complete KiCad .kicad_wks S-expression string anchored strictly to inner bottom-right.
LIXTEEN_SCH_TB_API std::string BuildAdaptiveDrawingSheetSExpr(
        double aPageWidthMm, double aPageHeightMm, const TitleBlockAdaptiveConfig& aCfg );

LIXTEEN_SCH_TB_API std::uint64_t ComputeTitleBlockLayoutCacheKey(
        double aPageWidthMm, double aPageHeightMm, const TitleBlockAdaptiveConfig& aCfg );

// Process-wide persisted user defaults (loaded lazily from %APPDATA%\LixteenEDA\titleblock_defaults.json)
LIXTEEN_SCH_TB_API TitleBlockUserDefaults GetActiveTitleBlockDefaults();
LIXTEEN_SCH_TB_API void SetActiveTitleBlockDefaults( const TitleBlockUserDefaults& aDefaults,
                                                     bool aPersistToDisk = true );
LIXTEEN_SCH_TB_API std::uint64_t GetTitleBlockDefaultsRevision();
LIXTEEN_SCH_TB_API std::string DetectSystemUserName();
LIXTEEN_SCH_TB_API std::string DetectGitUserName();
LIXTEEN_SCH_TB_API std::string FormatCurrentLocalDateIso();
LIXTEEN_SCH_TB_API std::string FormatCurrentLocalDateTime();

// JSON helpers (also testable directly with custom paths in unit tests)
LIXTEEN_SCH_TB_API bool LoadTitleBlockDefaultsFromFile( const std::string& aPathUtf8,
                                                        TitleBlockUserDefaults& aOut );
LIXTEEN_SCH_TB_API bool SaveTitleBlockDefaultsToFile( const std::string& aPathUtf8,
                                                      const TitleBlockUserDefaults& aDefaults );

// PCB board-vs-drawing-sheet collision & auto-fit helpers (shared by Pcbnew & unit tests)
struct BoardFrameCollisionInfo
{
    bool   hasBoard       = false;
    bool   outsideFrame   = false;
    bool   hitsTitleBlock = false;
    double innerLeftMm    = 0.0;
    double innerTopMm     = 0.0;
    double innerRightMm   = 0.0;
    double innerBottomMm  = 0.0;
    double tbLeftMm       = 0.0;
    double tbTopMm        = 0.0;
    double tbRightMm      = 0.0;
    double tbBottomMm     = 0.0;
};

struct BoardAutoFitResult
{
    std::string sizeCode     = "A4";  // "A4".."A0" or "User"
    bool        isCustom     = false;
    bool        portrait     = false;
    double      pageWidthMm  = 297.0;
    double      pageHeightMm = 210.0;
    double      shiftXMm     = 0.0;
    double      shiftYMm     = 0.0;
    bool        movedBoard   = false;
};

LIXTEEN_SCH_TB_API BoardFrameCollisionInfo EvaluateBoardFrameCollision(
        double aPageWidthMm, double aPageHeightMm, const TitleBlockAdaptiveConfig& aCfg,
        bool aHasBoard, double aMinXMm, double aMinYMm, double aMaxXMm, double aMaxYMm,
        bool aFrameVisible = true );

LIXTEEN_SCH_TB_API BoardAutoFitResult ComputeBoardAutoFitPage(
        const TitleBlockAdaptiveConfig& aCfg, bool aHasBoard,
        double aMinXMm, double aMinYMm, double aMaxXMm, double aMaxYMm,
        bool aCustomTight = false, bool aKeepBoardCoords = true );

// Heals legacy x254 unit-corrupted schematic text heights/widths in schematic IU
// (1 mm = 10,000 schIU; standard 1.27 mm = 50 mils = 12,700 schIU) purely in-memory
// without marking the schematic dirty on disk.
LIXTEEN_SCH_TB_API int HealCorruptedSchematicTextSizeIu( int aSizeIu, int aDefaultIu = 12700 );

}  // namespace lixteen::sch
