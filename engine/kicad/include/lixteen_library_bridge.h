#pragma once

#include <import_export.h>
#include <string>
#include <vector>

class wxWindow;

using LixteenFootprintPickerFn = bool (*)( wxWindow*          aParent,
                                           const std::string& aCurrentFpidUtf8,
                                           const std::string& aSymbolNetlistUtf8,
                                           std::string&       aOutChosenFpidUtf8,
                                           bool*              aOutFallbackNative );

/// M9.1 IPC-7351 Footprint + 3D Wizard cross-DLL callback.
using LixteenFootprintWizardFn = bool (*)( wxWindow*    aParent,
                                           std::string& aOutCreatedFpidUtf8,
                                           std::string& aOutDiskModPathUtf8 );

/// M9.1 Tabular Symbol Wizard (CSV/clipboard -> smart pin group -> BOM DB) cross-DLL callback.
using LixteenSymbolWizardFn = bool (*)( wxWindow*    aParent,
                                        std::string& aOutCreatedSymIdUtf8,
                                        std::string& aOutSymLibPathUtf8 );

/// M9.1 Schematic-to-Local-PartsDB writeback payload (used by DIALOG_SYMBOL_PROPERTIES).
struct KICOMMON_API LixteenSchPartWritebackPayload
{
    std::string ref;
    std::string lib_id;
    std::string value;
    std::string footprint;
    std::string lcsc_part;
    std::string mpn;
    std::string manufacturer;
    std::string package_code;
    std::string specs;
    std::string datasheet_url;
    std::string part_id;
};

using LixteenSchPartWritebackFn = bool (*)( const LixteenSchPartWritebackPayload& aPayload,
                                            std::string*                          aOutStatusUtf8 );

KICOMMON_API void LixteenRegisterFootprintPicker( LixteenFootprintPickerFn aFn );
KICOMMON_API bool LixteenHasFootprintPicker();
KICOMMON_API bool LixteenInvokeFootprintPicker( wxWindow*          aParent,
                                                const std::string& aCurrentFpidUtf8,
                                                const std::string& aSymbolNetlistUtf8,
                                                std::string&       aOutChosenFpidUtf8,
                                                bool*              aOutFallbackNative );

KICOMMON_API void LixteenRegisterFootprintWizard( LixteenFootprintWizardFn aFn );
KICOMMON_API bool LixteenHasFootprintWizard();
KICOMMON_API bool LixteenInvokeFootprintWizard( wxWindow*    aParent,
                                                std::string& aOutCreatedFpidUtf8,
                                                std::string& aOutDiskModPathUtf8 );

KICOMMON_API void LixteenRegisterSymbolWizard( LixteenSymbolWizardFn aFn );
KICOMMON_API bool LixteenHasSymbolWizard();
KICOMMON_API bool LixteenInvokeSymbolWizard( wxWindow*    aParent,
                                             std::string& aOutCreatedSymIdUtf8,
                                             std::string& aOutSymLibPathUtf8 );

KICOMMON_API void LixteenRegisterSchPartWriteback( LixteenSchPartWritebackFn aFn );
KICOMMON_API bool LixteenHasSchPartWriteback();
KICOMMON_API bool LixteenInvokeSchPartWriteback( const LixteenSchPartWritebackPayload& aPayload,
                                                 std::string*                          aOutStatusUtf8 = nullptr );

/// M9.2 Schematic double-click / hotkey quick footprint & LCSC swap payload (preserves all wires).
struct KICOMMON_API LixteenQuickPartSwapPayload
{
    std::string ref;
    std::string lib_id;
    std::string value;
    std::string footprint;
    std::string lcsc_part;
    std::string mpn;
    std::string manufacturer;
    std::string specs;
    std::string datasheet_url;
    std::string package_code;
    std::string part_id;
    int         pin_count             = 2;
    bool        writeback_to_local_db = false;
    bool        open_full_properties  = false;
};

using LixteenQuickPartSwapFn = bool (*)( wxWindow*                    aParent,
                                         LixteenQuickPartSwapPayload& aInOutPayload );

/// M9.2 Schematic custom sequential pin stub & bus label wizard payload.
struct KICOMMON_API LixteenPinStubWizardSpec
{
    std::string ref;
    int         total_signal_pins = 0;
    std::string label_pattern     = "D0..D7";
    int         side_filter       = 0;     ///< matches lixteen::cad::PinFanoutSideFilter
    double      stub_length_mm    = 5.08;
    bool        skip_power_and_nc = true;
    bool        draw_bus_spine    = false;
};

using LixteenPinStubWizardFn = bool (*)( wxWindow*                 aParent,
                                         LixteenPinStubWizardSpec& aInOutSpec );

/// M9.2 PCB Non-Orthogonal DXF Board Outline Import & Precision Origin Alignment payload.
struct KICOMMON_API LixteenDxfOutlinePrimBridge
{
    int    kind      = 0;   ///< 0=Line, 1=Arc, 2=Circle
    double x0_mm     = 0.0;
    double y0_mm     = 0.0;
    double xm_mm     = 0.0;
    double ym_mm     = 0.0;
    double x1_mm     = 0.0;
    double y1_mm     = 0.0;
    double radius_mm = 0.0;
};

struct KICOMMON_API LixteenDxfOutlineDialogSpec
{
    std::string                               dxf_file_path;
    int                                       unit_mode          = 0; ///< 0=Auto, 1=mm, 2=mil, 3=inch
    double                                    snap_tol_mm        = 0.05;
    double                                    line_width_mm      = 0.15;
    bool                                      replace_existing   = true;
    int                                       origin_anchor      = 0; ///< matches OutlineOriginAnchor
    bool                                      translate_board    = false; ///< false=set Aux+Grid origin, true=shift outline
    double                                    target_x_mm        = 0.0;
    double                                    target_y_mm        = 0.0;
    std::vector<LixteenDxfOutlinePrimBridge>  existing_board_outline;
};

using LixteenDxfOutlineDialogFn = bool (*)( wxWindow*                    aParent,
                                            LixteenDxfOutlineDialogSpec& aInOutSpec );

KICOMMON_API void LixteenRegisterQuickPartSwap( LixteenQuickPartSwapFn aFn );
KICOMMON_API bool LixteenHasQuickPartSwap();
KICOMMON_API bool LixteenInvokeQuickPartSwap( wxWindow*                    aParent,
                                              LixteenQuickPartSwapPayload& aInOutPayload );

KICOMMON_API void LixteenRegisterPinStubWizard( LixteenPinStubWizardFn aFn );
KICOMMON_API bool LixteenHasPinStubWizard();
KICOMMON_API bool LixteenInvokePinStubWizard( wxWindow*                 aParent,
                                              LixteenPinStubWizardSpec& aInOutSpec );

KICOMMON_API void LixteenRegisterDxfOutlineDialog( LixteenDxfOutlineDialogFn aFn );
KICOMMON_API bool LixteenHasDxfOutlineDialog();
KICOMMON_API bool LixteenInvokeDxfOutlineDialog( wxWindow*                    aParent,
                                                 LixteenDxfOutlineDialogSpec& aInOutSpec );

/// V2 Library save-back hook (Symbol Editor / Footprint Editor Ctrl+S -> auto-sync SQLite & UI previews).
using LixteenLibrarySavedFn = void (*)( const std::string& aLibNickUtf8,
                                        const std::string& aItemNameUtf8,
                                        bool               aIsSymbolLib );

KICOMMON_API void LixteenRegisterLibrarySavedCallback( LixteenLibrarySavedFn aFn );
KICOMMON_API void LixteenNotifyLibrarySaved( const std::string& aLibNickUtf8,
                                             const std::string& aItemNameUtf8,
                                             bool               aIsSymbolLib );

/// AD-style right-hand Properties inspector reveal & direct Value inline focus callback
/// (single-click component/field -> show Properties tab without stealing focus;
///  Tab key or double-click Value field -> focus & select-all Value edit box in Properties dock).
using LixteenFocusInspectorFn = bool (*)( wxWindow* aFrame, bool aFocusValueInput );

KICOMMON_API void LixteenRegisterFocusInspector( LixteenFocusInspectorFn aFn );
KICOMMON_API bool LixteenHasFocusInspector();
KICOMMON_API bool LixteenInvokeFocusInspector( wxWindow* aFrame, bool aFocusValueInput );

/// Footprint & Symbol Studio interactive Sequoia dialogs (JSON payload across DLL boundary).
using LixteenStudioJsonDialogFn = bool (*)( wxWindow*          aParent,
                                            const std::string& aInputJsonUtf8,
                                            std::string&       aOutResultJsonUtf8 );

KICOMMON_API void LixteenRegisterFpArrayDialog( LixteenStudioJsonDialogFn aFn );
KICOMMON_API bool LixteenHasFpArrayDialog();
KICOMMON_API bool LixteenInvokeFpArrayDialog( wxWindow*          aParent,
                                              const std::string& aInputJsonUtf8,
                                              std::string&       aOutResultJsonUtf8 );

KICOMMON_API void LixteenRegisterFpPadstackDialog( LixteenStudioJsonDialogFn aFn );
KICOMMON_API bool LixteenHasFpPadstackDialog();
KICOMMON_API bool LixteenInvokeFpPadstackDialog( wxWindow*          aParent,
                                                 const std::string& aInputJsonUtf8,
                                                 std::string&       aOutResultJsonUtf8 );

KICOMMON_API void LixteenRegisterSymBatchExcelDialog( LixteenStudioJsonDialogFn aFn );
KICOMMON_API bool LixteenHasSymBatchExcelDialog();
KICOMMON_API bool LixteenInvokeSymBatchExcelDialog( wxWindow*          aParent,
                                                    const std::string& aInputJsonUtf8,
                                                    std::string&       aOutResultJsonUtf8 );
