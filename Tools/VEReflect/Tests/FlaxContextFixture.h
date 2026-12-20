#pragma once
#if !defined(PLATFORM_WINDOWS) || !defined(BUILD_DEVELOPMENT) || !defined(USE_EDITOR)
#error Expected Flax's selected platform, configuration and editor definitions
#endif
#ifndef VE_CONTEXT_COUNT
#define VE_CONTEXT_COUNT 3
#endif
struct FlaxContextFixture { int Values[VE_CONTEXT_COUNT]; };