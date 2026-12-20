#pragma once

#include <kicommon.h>
#include <lixteen/pcb/stackup_impedance.h>
#include <wx/string.h>

#include <filesystem>

// Shares the live in-dialog StackupSnapshot edited inside DIALOG_BOARD_SETUP
// (before OK is pressed) so Netclasses / Tracks & Vias panels calculate against
// uncommitted JLCPCB or custom stackup changes immediately.
KICOMMON_API void LixteenSetLiveDialogStackup( const lixteen::pcb::StackupSnapshot* aSnapshot );
KICOMMON_API bool LixteenGetLiveDialogStackup( lixteen::pcb::StackupSnapshot& aOutSnapshot );

// Resolves <project_dir>/<project_stem>.lixteen_impedance.json from a project path string.
KICOMMON_API std::filesystem::path LixteenResolveProjectImpedanceJsonPath( const wxString& aProjectFullPath );
