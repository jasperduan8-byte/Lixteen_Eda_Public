#pragma once

#include <string>

class LIXTEEN_WORKBENCH_HOST;
class wxWindow;

namespace lixteen::wb
{

struct LrcVerifyModalRequest
{
    std::string part_id;
    std::string symbol_id;
    std::string footprint_id;
    std::string category;
    std::string source_kind;
    std::string title;
};

/// Modal dialog showing `<LibRoot>` single-source-of-truth directory, Open Folder,
/// and live directory change + non-destructive migration (hot-reloads without restart).
/// Returns true if the library root was changed.
bool ShowLibrarySettingsModal(wxWindow* aParent, LIXTEEN_WORKBENCH_HOST* aHost);

/// Modal LRC 6-rule audit & Pin<->Pad interactive cross-highlight verification drawer.
/// Clicking any Pin<->Pad row highlights the exact pin and pad on the live vector canvases.
/// Returns true if the user signed off ("标记已校验") or changed verify status.
bool ShowLrcVerifyAndSignOffModal(wxWindow*                    aParent,
                                  LIXTEEN_WORKBENCH_HOST*      aHost,
                                  const LrcVerifyModalRequest& aReq);

/// Modal dialog to create or edit a user category / subcategory and its custom filter facet keys.
/// Returns true if a category was saved.
bool ShowCategoryEditorModal(wxWindow*               aParent,
                             LIXTEEN_WORKBENCH_HOST* aHost,
                             const std::string&      aEditCode          = {},
                             const std::string&      aDefaultParentCode = {});

/// Modal dialog to manually add a multi-vendor AVL alternate entry for `aPartId`.
/// Returns true if an alternate record was added.
bool ShowAddAlternateVendorModal(wxWindow*               aParent,
                                 LIXTEEN_WORKBENCH_HOST* aHost,
                                 const std::string&      aPartId);

/// Silent, Apple/Lixteen-styled confirmation modal (replaces native Windows wxMessageBox —
/// zero system chime, zero beep, zero vibration). Returns true iff user clicks confirm.
bool ShowLixteenConfirmDialog(wxWindow*               aParent,
                              LIXTEEN_WORKBENCH_HOST* aHost,
                              const std::string&      aTitle,
                              const std::string&      aMessage,
                              const std::string&      aConfirmLabel = "确认删除",
                              bool                    aDestructive  = true);

}  // namespace lixteen::wb
