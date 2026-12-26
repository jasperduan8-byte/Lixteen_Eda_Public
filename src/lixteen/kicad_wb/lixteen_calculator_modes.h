#pragma once

#include "lixteen/calc/engineering_calculator.h"

namespace lixteen::wb
{
// UI order is ReverseRtop, ForwardVout, ReverseRbot, AutoE96Pair.
// The persisted solver enum has ForwardVout first.
constexpr calc::DcdcFbSolveMode DcdcModeForButton(int index)
{
    using Mode = calc::DcdcFbSolveMode;
    switch (index)
    {
    case 1: return Mode::ForwardVout;
    case 2: return Mode::ReverseRbot;
    case 3: return Mode::AutoE96Pair;
    default: return Mode::ReverseRtop;
    }
}
} // namespace lixteen::wb
