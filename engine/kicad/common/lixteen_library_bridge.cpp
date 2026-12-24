#include <lixteen_library_bridge.h>

#include <atomic>
#include <lixteen_parts_picker.h>

namespace
{
std::atomic<LixteenPartsPickerFn> g_partsPicker{ nullptr };
std::atomic<LixteenFootprintPickerFn>  g_lixteenFootprintPicker{ nullptr };
std::atomic<LixteenFootprintWizardFn>  g_lixteenFootprintWizard{ nullptr };
std::atomic<LixteenSymbolWizardFn>     g_lixteenSymbolWizard{ nullptr };
std::atomic<LixteenSchPartWritebackFn> g_lixteenSchPartWriteback{ nullptr };
std::atomic<LixteenQuickPartSwapFn>    g_lixteenQuickPartSwap{ nullptr };
std::atomic<LixteenPinStubWizardFn>    g_lixteenPinStubWizard{ nullptr };
std::atomic<LixteenDxfOutlineDialogFn> g_lixteenDxfOutlineDialog{ nullptr };
std::atomic<LixteenLibrarySavedFn>      g_lixteenLibrarySaved{ nullptr };
std::atomic<LixteenFocusInspectorFn>    g_lixteenFocusInspector{ nullptr };
std::atomic<LixteenStudioJsonDialogFn>  g_lixteenFpArrayDialog{ nullptr };
std::atomic<LixteenStudioJsonDialogFn>  g_lixteenFpPadstackDialog{ nullptr };
std::atomic<LixteenStudioJsonDialogFn>  g_lixteenSymBatchExcelDialog{ nullptr };
}

void LixteenRegisterPartsPicker( LixteenPartsPickerFn aFn )
{
    g_partsPicker.store( aFn, std::memory_order_release );
}

bool LixteenInvokePartsPicker( wxWindow* aEditor )
{
    const auto fn = g_partsPicker.load( std::memory_order_acquire );
    return fn && fn( aEditor );
}

void LixteenRegisterFootprintPicker( LixteenFootprintPickerFn aFn )
{
    g_lixteenFootprintPicker.store( aFn, std::memory_order_release );
}

bool LixteenHasFootprintPicker()
{
    return g_lixteenFootprintPicker.load( std::memory_order_acquire ) != nullptr;
}

bool LixteenInvokeFootprintPicker( wxWindow*          aParent,
                                   const std::string& aCurrentFpidUtf8,
                                   const std::string& aSymbolNetlistUtf8,
                                   std::string&       aOutChosenFpidUtf8,
                                   bool*              aOutFallbackNative )
{
    if( aOutFallbackNative )
        *aOutFallbackNative = false;

    LixteenFootprintPickerFn fn = g_lixteenFootprintPicker.load( std::memory_order_acquire );
    if( !fn )
    {
        if( aOutFallbackNative )
            *aOutFallbackNative = true;
        return false;
    }

    return fn( aParent, aCurrentFpidUtf8, aSymbolNetlistUtf8, aOutChosenFpidUtf8, aOutFallbackNative );
}

void LixteenRegisterFootprintWizard( LixteenFootprintWizardFn aFn )
{
    g_lixteenFootprintWizard.store( aFn, std::memory_order_release );
}

bool LixteenHasFootprintWizard()
{
    return g_lixteenFootprintWizard.load( std::memory_order_acquire ) != nullptr;
}

bool LixteenInvokeFootprintWizard( wxWindow*    aParent,
                                   std::string& aOutCreatedFpidUtf8,
                                   std::string& aOutDiskModPathUtf8 )
{
    LixteenFootprintWizardFn fn = g_lixteenFootprintWizard.load( std::memory_order_acquire );
    if( !fn )
        return false;
    return fn( aParent, aOutCreatedFpidUtf8, aOutDiskModPathUtf8 );
}

void LixteenRegisterSymbolWizard( LixteenSymbolWizardFn aFn )
{
    g_lixteenSymbolWizard.store( aFn, std::memory_order_release );
}

bool LixteenHasSymbolWizard()
{
    return g_lixteenSymbolWizard.load( std::memory_order_acquire ) != nullptr;
}

bool LixteenInvokeSymbolWizard( wxWindow*    aParent,
                                std::string& aOutCreatedSymIdUtf8,
                                std::string& aOutSymLibPathUtf8 )
{
    LixteenSymbolWizardFn fn = g_lixteenSymbolWizard.load( std::memory_order_acquire );
    if( !fn )
        return false;
    return fn( aParent, aOutCreatedSymIdUtf8, aOutSymLibPathUtf8 );
}

void LixteenRegisterSchPartWriteback( LixteenSchPartWritebackFn aFn )
{
    g_lixteenSchPartWriteback.store( aFn, std::memory_order_release );
}

bool LixteenHasSchPartWriteback()
{
    return g_lixteenSchPartWriteback.load( std::memory_order_acquire ) != nullptr;
}

bool LixteenInvokeSchPartWriteback( const LixteenSchPartWritebackPayload& aPayload,
                                    std::string*                          aOutStatusUtf8 )
{
    LixteenSchPartWritebackFn fn = g_lixteenSchPartWriteback.load( std::memory_order_acquire );
    if( !fn )
        return false;
    return fn( aPayload, aOutStatusUtf8 );
}

void LixteenRegisterQuickPartSwap( LixteenQuickPartSwapFn aFn )
{
    g_lixteenQuickPartSwap.store( aFn, std::memory_order_release );
}

bool LixteenHasQuickPartSwap()
{
    return g_lixteenQuickPartSwap.load( std::memory_order_acquire ) != nullptr;
}

bool LixteenInvokeQuickPartSwap( wxWindow*                    aParent,
                                 LixteenQuickPartSwapPayload& aInOutPayload )
{
    LixteenQuickPartSwapFn fn = g_lixteenQuickPartSwap.load( std::memory_order_acquire );
    if( !fn )
        return false;
    return fn( aParent, aInOutPayload );
}

void LixteenRegisterPinStubWizard( LixteenPinStubWizardFn aFn )
{
    g_lixteenPinStubWizard.store( aFn, std::memory_order_release );
}

bool LixteenHasPinStubWizard()
{
    return g_lixteenPinStubWizard.load( std::memory_order_acquire ) != nullptr;
}

bool LixteenInvokePinStubWizard( wxWindow*                 aParent,
                                 LixteenPinStubWizardSpec& aInOutSpec )
{
    LixteenPinStubWizardFn fn = g_lixteenPinStubWizard.load( std::memory_order_acquire );
    if( !fn )
        return false;
    return fn( aParent, aInOutSpec );
}

void LixteenRegisterDxfOutlineDialog( LixteenDxfOutlineDialogFn aFn )
{
    g_lixteenDxfOutlineDialog.store( aFn, std::memory_order_release );
}

bool LixteenHasDxfOutlineDialog()
{
    return g_lixteenDxfOutlineDialog.load( std::memory_order_acquire ) != nullptr;
}

bool LixteenInvokeDxfOutlineDialog( wxWindow*                    aParent,
                                    LixteenDxfOutlineDialogSpec& aInOutSpec )
{
    LixteenDxfOutlineDialogFn fn = g_lixteenDxfOutlineDialog.load( std::memory_order_acquire );
    if( !fn )
        return false;
    return fn( aParent, aInOutSpec );
}

void LixteenRegisterLibrarySavedCallback( LixteenLibrarySavedFn aFn )
{
    g_lixteenLibrarySaved.store( aFn, std::memory_order_release );
}

void LixteenNotifyLibrarySaved( const std::string& aLibNickUtf8,
                                const std::string& aItemNameUtf8,
                                bool               aIsSymbolLib )
{
    LixteenLibrarySavedFn fn = g_lixteenLibrarySaved.load( std::memory_order_acquire );
    if( fn )
        fn( aLibNickUtf8, aItemNameUtf8, aIsSymbolLib );
}

void LixteenRegisterFocusInspector( LixteenFocusInspectorFn aFn )
{
    g_lixteenFocusInspector.store( aFn, std::memory_order_release );
}

bool LixteenHasFocusInspector()
{
    return g_lixteenFocusInspector.load( std::memory_order_acquire ) != nullptr;
}

bool LixteenInvokeFocusInspector( wxWindow* aFrame, bool aFocusValueInput )
{
    LixteenFocusInspectorFn fn = g_lixteenFocusInspector.load( std::memory_order_acquire );
    if( !fn )
        return false;
    return fn( aFrame, aFocusValueInput );
}

void LixteenRegisterFpArrayDialog( LixteenStudioJsonDialogFn aFn )
{
    g_lixteenFpArrayDialog.store( aFn, std::memory_order_release );
}

bool LixteenHasFpArrayDialog()
{
    return g_lixteenFpArrayDialog.load( std::memory_order_acquire ) != nullptr;
}

bool LixteenInvokeFpArrayDialog( wxWindow*          aParent,
                                 const std::string& aInputJsonUtf8,
                                 std::string&       aOutResultJsonUtf8 )
{
    LixteenStudioJsonDialogFn fn = g_lixteenFpArrayDialog.load( std::memory_order_acquire );
    if( !fn )
        return false;
    return fn( aParent, aInputJsonUtf8, aOutResultJsonUtf8 );
}

void LixteenRegisterFpPadstackDialog( LixteenStudioJsonDialogFn aFn )
{
    g_lixteenFpPadstackDialog.store( aFn, std::memory_order_release );
}

bool LixteenHasFpPadstackDialog()
{
    return g_lixteenFpPadstackDialog.load( std::memory_order_acquire ) != nullptr;
}

bool LixteenInvokeFpPadstackDialog( wxWindow*          aParent,
                                    const std::string& aInputJsonUtf8,
                                    std::string&       aOutResultJsonUtf8 )
{
    LixteenStudioJsonDialogFn fn = g_lixteenFpPadstackDialog.load( std::memory_order_acquire );
    if( !fn )
        return false;
    return fn( aParent, aInputJsonUtf8, aOutResultJsonUtf8 );
}

void LixteenRegisterSymBatchExcelDialog( LixteenStudioJsonDialogFn aFn )
{
    g_lixteenSymBatchExcelDialog.store( aFn, std::memory_order_release );
}

bool LixteenHasSymBatchExcelDialog()
{
    return g_lixteenSymBatchExcelDialog.load( std::memory_order_acquire ) != nullptr;
}

bool LixteenInvokeSymBatchExcelDialog( wxWindow*          aParent,
                                       const std::string& aInputJsonUtf8,
                                       std::string&       aOutResultJsonUtf8 )
{
    LixteenStudioJsonDialogFn fn = g_lixteenSymBatchExcelDialog.load( std::memory_order_acquire );
    if( !fn )
        return false;
    return fn( aParent, aInputJsonUtf8, aOutResultJsonUtf8 );
}
