#include "ui/activity.h"
#ifdef _WIN32
#include <windows.h>
#endif
namespace totems {
void setPerforming(bool on) {
#ifdef _WIN32
    SetThreadExecutionState(on ? ES_CONTINUOUS | ES_SYSTEM_REQUIRED : ES_CONTINUOUS);
#else
    (void)on;
#endif
}
}
