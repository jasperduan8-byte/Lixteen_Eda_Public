#pragma once

#include <math/box2.h>
#include <progress_reporter.h>
#include <sch_sheet_path.h>
#include <wx/string.h>

#include <string>
#include <unordered_set>
#include <vector>

class SCH_EDIT_FRAME;
class SCH_SYMBOL;

namespace lixteen::sch_mail
{

class LIXTEEN_SCH_SILENT_PROGRESS_REPORTER : public PROGRESS_REPORTER
{
public:
    void SetNumPhases( int ) override {}
    void AddPhases( int ) override {}
    void BeginPhase( int ) override {}
    void AdvancePhase() override {}
    void AdvancePhase( const wxString& ) override {}
    void Report( const wxString& ) override {}
    void SetCurrentProgress( double ) override {}
    void SetMaxProgress( int ) override {}
    void AdvanceProgress() override {}
    bool KeepRefreshing( bool = false ) override { return true; }
    void SetTitle( const wxString& ) override {}
    bool IsCancelled() const override { return false; }
};

struct LixteenSchNetSheetHit
{
    SCH_SHEET_PATH sheet_path;
    std::string    sheet_path_str;
    std::string    sheet_title;
    int            page_num      = 1;
    int            hit_count     = 0;
    BOX2I          focus_box;
    bool           has_focus_box = false;
    std::string    sample_uuid;
};

std::string SchUtf8( const wxString& aStr );

void UpsertSymbolHiddenUserField( SCH_SYMBOL* aSym, const wxString& aName, const wxString& aValue,
                                  bool aAllowClear = false );

std::unordered_set<const SCH_EDIT_FRAME*>& LixteenAutoHighlightedSchFrames();

BOX2I PadSchZoomBox( const BOX2I& aBox );

void EnsureSchGraphReady( SCH_EDIT_FRAME* aFrame );

std::vector<LixteenSchNetSheetHit> CollectSchNetSheetHits( SCH_EDIT_FRAME* aFrame,
                                                           const wxString& aNetName );

BOX2I ComputeFocusBoxOnSheet( SCH_EDIT_FRAME* aFrame, const wxString& aNetName,
                              const std::vector<LixteenSchNetSheetHit>& aHits );

void EmitLixteenSchLinkContext( SCH_EDIT_FRAME* aFrame, const std::string& aAction = {},
                                const std::string& aForcedNet = {},
                                bool aIncludeSelectedNet = false );

}  // namespace lixteen::sch_mail
