#pragma once

#undef ns
#undef us
#undef ms

#include <SDL3/SDL.h>
#include <Windows.h>

#undef ns
#undef us
#undef ms

#define ns *0.000'000'001
#define us *0.000'001
#define ms *0.001

#undef GetCurrentTime