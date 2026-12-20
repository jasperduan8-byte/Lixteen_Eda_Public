#pragma once

#include <string>

class wxWindow;

namespace lixteen::wb
{

/// Opens the Sequoia one-pad multi-side array dialog (Single / Dual SOP / Quad QFN+EP / BGA depop / Circular).
bool ShowLixteenFpArrayDialog(wxWindow*          aParent,
                              const std::string& aInputJsonUtf8,
                              std::string&       aOutResultJsonUtf8);

/// Opens the Sequoia reusable named padstack manager dialog with live solder-mask bridge check.
bool ShowLixteenFpPadstackDialog(wxWindow*          aParent,
                                 const std::string& aInputJsonUtf8,
                                 std::string&       aOutResultJsonUtf8);

/// Opens the Sequoia 4-tab Symbol Studio batch dialog:
///   1) Chip Internal Pin-to-Die Package Length/Delay Excel/CSV/IBIS import
///   2) External Excel/CSV Diff Pin Definition Update (matched by Ball/Pin#)
///   3) Template Batch Pin Placement (BGA balls, diff pairs, 100mil pitch)
///   4) Batch Rename / Type / Flexible Multi-Unit Partition Manager
bool ShowLixteenSymBatchExcelDialog(wxWindow*          aParent,
                                    const std::string& aInputJsonUtf8,
                                    std::string&       aOutResultJsonUtf8);

}  // namespace lixteen::wb
