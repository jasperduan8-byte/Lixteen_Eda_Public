#pragma once

#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>

namespace lixteen::theme_detail
{

bool InstallAppleEditSubclass( HWND aHwnd );
void InstallAppleButtonSubclass( HWND aHwnd );
void InstallAppleComboSubclass( HWND aHwnd );
void InstallAppleCheckboxRadioSubclass( HWND aHwnd );
void InstallAppleTabControlSubclass( HWND aHwnd );
void InstallAppleStatusBarSubclass( HWND aHwnd );
void InstallAppleTrackBarSubclass( HWND aHwnd );
void InstallAppleProgressBarSubclass( HWND aHwnd );
void InstallUpDownThemeSubclass( HWND aHwnd );

}  // namespace lixteen::theme_detail
#endif
