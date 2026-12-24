#pragma once

#include <class_draw_panel_gal.h>
#include <eda_draw_frame.h>
#include <gal/color4d.h>
#include <gal/definitions.h>
#include <gal/graphics_abstraction_layer.h>
#include <kiway.h>
#include <layer_ids.h>
#include <math/box2.h>
#include <preview_items/simple_overlay_item.h>
#include <view/view.h>

#include <wx/timer.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>
#include <unordered_map>

namespace lixteen::wb
{

class LixteenTargetBeaconOverlay final : public KIGFX::PREVIEW::SIMPLE_OVERLAY_ITEM
{
public:
    LixteenTargetBeaconOverlay() = default;

    void SetTarget( const BOX2I& aTargetBox, double aPhase, double aAlpha, bool aFill = true )
    {
        m_targetBox = aTargetBox;
        m_phase = std::clamp( aPhase, 0.0, 1.0 );
        m_alpha = std::clamp( aAlpha, 0.0, 1.0 );
        m_fill = aFill;
        m_active = true;
    }

    void ClearTarget()
    {
        m_active = false;
    }

    bool IsActive() const
    {
        return m_active;
    }

    const BOX2I ViewBBox() const override
    {
        if( !m_active )
            return BOX2I();

        BOX2I box;
        box.SetMaximum();
        return box;
    }

private:
    void drawPreviewShape( KIGFX::VIEW* aView ) const override
    {
        if( !m_active || !aView )
            return;

        KIGFX::GAL* gal = aView->GetGAL();

        if( !gal )
            return;

        const double alpha = std::clamp( m_alpha, 0.0, 1.0 );

        if( alpha <= 0.01 )
            return;

        const VECTOR2D center( m_targetBox.Centre() );
        const bool     isPointTarget = ( m_targetBox.GetWidth() <= 0 && m_targetBox.GetHeight() <= 0 );
        // Tight 2 px margin around pads + silkscreen boundary so dense 0402/0201 neighbors are
        // never occluded. Only apply a tiny floor (6 px for real geometry, 12 px for 0x0 points)
        // so zoomed-out targets stay visible without inflating zoomed-in components.
        const double   minHalfWorld = std::max( 1.0, aView->ToWorld( isPointTarget ? 12.0 : 6.0 ) );
        const double   padWorld = std::max( 0.5, aView->ToWorld( 2.0 ) );
        const double   halfW = std::max( m_targetBox.GetWidth() * 0.5 + padWorld, minHalfWorld );
        const double   halfH = std::max( m_targetBox.GetHeight() * 0.5 + padWorld, minHalfWorld );

        const VECTOR2D topLeft( center.x - halfW, center.y - halfH );
        const VECTOR2D bottomRight( center.x + halfW, center.y + halfH );

        // Even a translucent overlay writes depth. Keep the schematic
        // interior clear for pin names/numbers rendered in the text pass.
        if( m_fill )
        {
            gal->SetIsStroke( false );
            gal->SetIsFill( true );
            gal->SetFillColor( KIGFX::COLOR4D( 1.00, 0.82, 0.08, 0.16 * alpha ) );
            gal->DrawRectangle( topLeft, bottomRight );
        }

        // 2. Narrow dark contrast halo for crisp visibility on both dark PCB & light Schematic
        gal->SetIsFill( false );
        gal->SetIsStroke( true );
        gal->SetLineWidth( static_cast<float>( std::max( 1.0, aView->ToWorld( 3.2 ) ) ) );
        gal->SetStrokeColor( KIGFX::COLOR4D( 0.08, 0.08, 0.10, 0.65 * alpha ) );
        gal->DrawRectangle( topLeft, bottomRight );

        // 3. Vivid amber-gold primary target frame tightly hugging the 2 px boundary
        gal->SetLineWidth( static_cast<float>( std::max( 0.8, aView->ToWorld( 1.8 ) ) ) );
        gal->SetStrokeColor( KIGFX::COLOR4D( 1.00, 0.78, 0.04, 0.98 * alpha ) );
        gal->DrawRectangle( topLeft, bottomRight );

        // 4. Compact precision corner L-brackets (+2 px outside primary frame) to avoid covering
        //    adjacent components on high-density boards while keeping the target unmistakable
        const double bracketPad = std::max( 0.5, aView->ToWorld( 2.0 ) );
        const double bracketLen = std::min( std::min( halfW, halfH ) * 0.55,
                                            std::max( 2.0, aView->ToWorld( 9.0 ) ) );
        const double bx0 = topLeft.x - bracketPad;
        const double by0 = topLeft.y - bracketPad;
        const double bx1 = bottomRight.x + bracketPad;
        const double by1 = bottomRight.y + bracketPad;
        gal->SetLineWidth( static_cast<float>( std::max( 0.9, aView->ToWorld( 2.2 ) ) ) );
        gal->SetStrokeColor( KIGFX::COLOR4D( 1.00, 0.90, 0.20, 0.98 * alpha ) );
        // Top-left
        gal->DrawLine( VECTOR2D( bx0, by0 + bracketLen ), VECTOR2D( bx0, by0 ) );
        gal->DrawLine( VECTOR2D( bx0, by0 ), VECTOR2D( bx0 + bracketLen, by0 ) );
        // Top-right
        gal->DrawLine( VECTOR2D( bx1 - bracketLen, by0 ), VECTOR2D( bx1, by0 ) );
        gal->DrawLine( VECTOR2D( bx1, by0 ), VECTOR2D( bx1, by0 + bracketLen ) );
        // Bottom-left
        gal->DrawLine( VECTOR2D( bx0, by1 - bracketLen ), VECTOR2D( bx0, by1 ) );
        gal->DrawLine( VECTOR2D( bx0, by1 ), VECTOR2D( bx0 + bracketLen, by1 ) );
        // Bottom-right
        gal->DrawLine( VECTOR2D( bx1 - bracketLen, by1 ), VECTOR2D( bx1, by1 ) );
        gal->DrawLine( VECTOR2D( bx1, by1 ), VECTOR2D( bx1, by1 - bracketLen ) );
    }

    BOX2I  m_targetBox;
    double m_phase = 0.0;
    double m_alpha = 1.0;
    bool   m_active = false;
    bool   m_fill = true;
};

namespace detail
{

struct TargetBeaconEntry
{
    EDA_DRAW_FRAME*                             frame = nullptr;
    std::unique_ptr<LixteenTargetBeaconOverlay> overlay;
    std::unique_ptr<wxTimer>                    timer;
    BOX2I                                       targetBox;
    std::chrono::steady_clock::time_point       startTime{};
    int                                         durationMs = 1800;
    bool                                        attachedToView = false;
    bool                                        active = false;
};

inline std::unordered_map<const EDA_DRAW_FRAME*, std::unique_ptr<TargetBeaconEntry>>& GetTargetBeaconRegistry()
{
    static std::unordered_map<const EDA_DRAW_FRAME*, std::unique_ptr<TargetBeaconEntry>> registry;
    return registry;
}

inline void NotifyHostBeaconState( EDA_DRAW_FRAME* aFrame, bool aActive )
{
    if( aFrame && aFrame->HasKiway() )
    {
        if( KIWAY_EMBEDDED_HOST* host = aFrame->Kiway().GetEmbeddedHost() )
            host->NotifyTargetBeaconState( aFrame->GetFrameType(), aActive );
    }
}

} // namespace detail

inline void LixteenStopTargetBeacon( EDA_DRAW_FRAME* aFrame, bool aDestroyEntry = false )
{
    if( !aFrame )
        return;

    auto& registry = detail::GetTargetBeaconRegistry();
    auto  it = registry.find( aFrame );

    if( it == registry.end() || !it->second )
        return;

    detail::TargetBeaconEntry& entry = *it->second;

    if( entry.timer )
        entry.timer->Stop();

    const bool wasActive = entry.active;
    entry.active = false;

    if( entry.overlay )
        entry.overlay->ClearTarget();

    if( !aFrame->IsBeingDeleted() )
    {
        if( EDA_DRAW_PANEL_GAL* canvas = aFrame->GetCanvas() )
        {
            if( KIGFX::VIEW* view = canvas->GetView() )
            {
                if( entry.attachedToView && entry.overlay )
                {
                    if( aDestroyEntry )
                    {
                        view->Remove( entry.overlay.get() );
                        entry.attachedToView = false;
                    }
                    else
                    {
                        view->Update( entry.overlay.get(), KIGFX::GEOMETRY | KIGFX::REPAINT );
                    }
                }

                view->MarkTargetDirty( KIGFX::TARGET_OVERLAY );
            }

            canvas->Refresh( false );
        }
    }

    if( wasActive )
        detail::NotifyHostBeaconState( aFrame, false );

    if( aDestroyEntry )
        registry.erase( it );
}

inline bool LixteenIsTargetBeaconActive( const EDA_DRAW_FRAME* aFrame )
{
    if( !aFrame )
        return false;

    const auto& registry = detail::GetTargetBeaconRegistry();
    const auto  it = registry.find( aFrame );
    return it != registry.end() && it->second && it->second->active;
}

inline void LixteenTriggerTargetBeacon( EDA_DRAW_FRAME* aFrame, const BOX2I& aTargetBBox,
                                        int aDurationMs = 0 )
{
    if( !aFrame || aFrame->IsBeingDeleted() )
        return;

    EDA_DRAW_PANEL_GAL* canvas = aFrame->GetCanvas();

    if( !canvas )
        return;

    KIGFX::VIEW* view = canvas->GetView();

    if( !view )
        return;

    auto& registry = detail::GetTargetBeaconRegistry();
    auto& entryPtr = registry[aFrame];

    if( !entryPtr )
    {
        entryPtr = std::make_unique<detail::TargetBeaconEntry>();
        entryPtr->frame = aFrame;
        entryPtr->overlay = std::make_unique<LixteenTargetBeaconOverlay>();
        entryPtr->timer = std::make_unique<wxTimer>();
        entryPtr->timer->Bind( wxEVT_TIMER, [aFrame]( wxTimerEvent& )
        {
            LixteenStopTargetBeacon( aFrame, false );
        } );
    }

    detail::TargetBeaconEntry& entry = *entryPtr;
    entry.targetBox = aTargetBBox;
    entry.startTime = std::chrono::steady_clock::now();
    entry.durationMs = aDurationMs;
    entry.active = true;
    entry.overlay->SetTarget( entry.targetBox, 0.0, 1.0, aFrame->GetFrameType() != FRAME_SCH );

    if( !entry.attachedToView )
    {
        view->Add( entry.overlay.get() );
        entry.attachedToView = true;
    }

    view->Update( entry.overlay.get(), KIGFX::ALL );
    view->MarkTargetDirty( KIGFX::TARGET_OVERLAY );
    canvas->Refresh( false );

    detail::NotifyHostBeaconState( aFrame, true );
    if( entry.timer )
        entry.timer->Stop();
    if( aDurationMs > 0 && entry.timer )
        entry.timer->StartOnce( std::max( 400, aDurationMs ) );
}

} // namespace lixteen::wb
