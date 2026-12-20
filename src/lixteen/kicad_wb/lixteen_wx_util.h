#pragma once

#include "kicad_wb/lixteen_mac_widgets.h"
#include "lixteen/util/fs.h"

#include <wx/app.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/string.h>
#include <wx/textctrl.h>
#include <wx/weakref.h>
#include <wx/window.h>

#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace lixteen::wb
{

inline std::string SafeUtf8(const wxString& aStr)
{
    const wxScopedCharBuffer buf = aStr.ToUTF8();
    return buf ? std::string(buf.data(), buf.length()) : std::string();
}

/// Cross-thread UI lifetime guard shared with background worker threads.
/// Atomic alive/cancel flags can be read from any worker thread safely (unlike wxWeakRef).
struct UiAliveState
{
    std::atomic<bool> alive{true};
    std::atomic<bool> cancel{false};

    void RequestClose() noexcept
    {
        cancel.store(true, std::memory_order_release);
        alive.store(false, std::memory_order_release);
    }

    bool IsAlive() const noexcept { return alive.load(std::memory_order_acquire); }
    bool IsCancelled() const noexcept { return cancel.load(std::memory_order_acquire); }
};

template <typename WindowT, typename Fn>
inline void PostToUiIfAlive(const std::shared_ptr<UiAliveState>& aState,
                            WindowT*                             aWindow,
                            Fn&&                                 aFn)
{
    if (!aState || !aState->IsAlive() || !wxTheApp)
    {
        return;
    }
    auto fn = std::forward<Fn>(aFn);
    wxTheApp->CallAfter([aState, aWindow, fn = std::move(fn)]() mutable {
        if (!aState || !aState->IsAlive() || !aWindow || aWindow->IsBeingDeleted())
        {
            return;
        }
        fn(aWindow);
    });
}

inline wxString Wx(std::string_view aUtf8)
{
    return wxString::FromUTF8(aUtf8.data(), aUtf8.size());
}

inline wxString PathToWx(const std::filesystem::path& aPath)
{
    return Wx(lixteen::util::PathToUtf8(aPath));
}

inline double ParseDoubleOr(std::string_view aText, double aFallback)
{
    if (aText.empty()) return aFallback;
    double val = aFallback;
    if (wxString::FromUTF8(aText.data(), aText.size()).ToCDouble(&val))
    {
        return val;
    }
    return aFallback;
}

inline double ParseDoubleOr(const wxTextCtrl* aCtrl, double aFallback)
{
    if (!aCtrl)
    {
        return aFallback;
    }
    double val = aFallback;
    if (aCtrl->GetValue().ToCDouble(&val))
    {
        return val;
    }
    return aFallback;
}

inline void StyleInputCtrl(wxTextCtrl* aCtrl, const MacThemePalette& aPal)
{
    if (!aCtrl)
    {
        return;
    }
    aCtrl->SetBackgroundColour(aPal.inputBg);
    aCtrl->SetForegroundColour(aPal.textPrimary);
}

inline void StyleTextsRecursive(wxWindow*              aRoot,
                                const MacThemePalette& aPal,
                                bool                   aSyncStaticTextBg = true)
{
    if (!aRoot)
    {
        return;
    }
    const wxColour parentBg = aRoot->GetBackgroundColour();
    for (wxWindow* child : aRoot->GetChildren())
    {
        if (auto* st = dynamic_cast<wxStaticText*>(child))
        {
            st->SetForegroundColour(aPal.textPrimary);
            if (aSyncStaticTextBg)
            {
                st->SetBackgroundColour(parentBg);
            }
        }
        else if (auto* tc = dynamic_cast<wxTextCtrl*>(child))
        {
            StyleInputCtrl(tc, aPal);
        }
        StyleTextsRecursive(child, aPal, aSyncStaticTextBg);
    }
}

inline void DeferDestroyWindowSafe(wxWindow* aWin)
{
    if (!aWin || aWin->IsBeingDeleted())
    {
        return;
    }
    if (aWin->HasCapture())
    {
        aWin->ReleaseMouse();
    }
    aWin->Hide();
    if (wxTheApp)
    {
        wxWindowRef ref(aWin);
        wxTheApp->CallAfter([ref]()
        {
            if (ref && !ref->IsBeingDeleted())
            {
                ref->Destroy();
            }
        });
    }
    else
    {
        aWin->Destroy();
    }
}

inline void SafeClearSizer(wxSizer* aSizer)
{
    if (!aSizer)
    {
        return;
    }
    std::vector<wxWindow*> toDestroy;
    std::function<void(wxSizer*)> collect = [&](wxSizer* aS)
    {
        if (!aS)
        {
            return;
        }
        for (wxSizerItem* item : aS->GetChildren())
        {
            if (!item)
            {
                continue;
            }
            if (wxWindow* w = item->GetWindow())
            {
                toDestroy.push_back(w);
            }
            else if (wxSizer* sub = item->GetSizer())
            {
                collect(sub);
            }
        }
    };
    collect(aSizer);
    aSizer->Clear(false);
    for (wxWindow* w : toDestroy)
    {
        DeferDestroyWindowSafe(w);
    }
}

inline void SafeDestroyChildren(wxWindow* aParent)
{
    if (!aParent)
    {
        return;
    }
    if (wxSizer* sz = aParent->GetSizer())
    {
        SafeClearSizer(sz);
        aParent->SetSizer(nullptr, true);
    }
    std::vector<wxWindow*> children;
    for (wxWindow* child : aParent->GetChildren())
    {
        if (child)
        {
            children.push_back(child);
        }
    }
    for (wxWindow* child : children)
    {
        DeferDestroyWindowSafe(child);
    }
}

}  // namespace lixteen::wb
