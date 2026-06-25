// AeroBoost - SehGuard.cpp
#include "SehGuard.h"

#include <Windows.h>

namespace aeroboost {

// NOTE: this function intentionally contains NO C++ objects that require
// unwinding (only POD locals), which is what lets __try/__except compile here
// (MSVC C2712 otherwise). All non-trivial work happens behind the function
// pointers, in their own frames.
unsigned long RunGuarded(void (*body)(void*), void* bodyCtx,
                         void (*onCrash)(void*, unsigned long), void* crashCtx) {
    unsigned long code = 0;
    __try {
        body(bodyCtx);
    } __except (code = ::GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        if (onCrash != nullptr) {
            onCrash(crashCtx, code);
        }
    }
    return code;
}

}  // namespace aeroboost
