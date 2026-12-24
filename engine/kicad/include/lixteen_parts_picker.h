#pragma once

#include <import_export.h>

class wxWindow;

// Optional workbench hook for an unparameterized "Place Symbol" action.
using LixteenPartsPickerFn = bool (*)( wxWindow* );
KICOMMON_API void LixteenRegisterPartsPicker( LixteenPartsPickerFn aFn );
KICOMMON_API bool LixteenInvokePartsPicker( wxWindow* aEditor );
