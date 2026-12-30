#pragma once

#ifndef UE_LOG
#define UE_LOG(...) ((void)0)
#endif

struct URunWidget {
    static bool IsWorldPanelLayout() { return false; }
};
