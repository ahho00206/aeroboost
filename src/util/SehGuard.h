// AeroBoost - SehGuard.h
// Structured Exception Handling guard for the boosted session.
//
// This is the second crash-safety layer (the first is RAII in the engine). If a
// structured exception (access violation, etc.) escapes `body`, `onCrash` is
// invoked so the engine can resume frozen processes and restore the timer before
// the process dies.
//
// SEH (__try/__except) cannot live in a function that also has C++ objects with
// destructors, so the guard takes plain function pointers + opaque context
// pointers and the real work lives in ordinary C++ functions called through them.
#pragma once

namespace aeroboost {

// Runs body(bodyCtx). If a structured exception escapes it, calls
// onCrash(crashCtx, exceptionCode) and returns that code; otherwise returns 0.
unsigned long RunGuarded(void (*body)(void*), void* bodyCtx,
                         void (*onCrash)(void*, unsigned long), void* crashCtx);

}  // namespace aeroboost
