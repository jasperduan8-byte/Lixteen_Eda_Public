#pragma once

#include <string>
#include <unordered_set>

// The provider loop is synchronous. Install an observer only around the
// workbench run, restoring its predecessor on cancellation or an exception.
struct DRC_RUN_OBSERVER
{
    inline static thread_local DRC_RUN_OBSERVER* active = nullptr;
    DRC_RUN_OBSERVER* previous = active;
    std::unordered_set<std::string> finished;
    bool complete = false;
    bool netlistFetched = false;
    bool refilled = false;

    DRC_RUN_OBSERVER() { active = this; }
    DRC_RUN_OBSERVER( const DRC_RUN_OBSERVER& ) = delete;
    DRC_RUN_OBSERVER& operator=( const DRC_RUN_OBSERVER& ) = delete;
    ~DRC_RUN_OBSERVER() { active = previous; }
};
