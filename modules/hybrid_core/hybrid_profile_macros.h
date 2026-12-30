/**************************************************************************/
/*  hybrid_profile_macros.h                                               */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             HYBRID ENGINE                              */
/**************************************************************************/

#pragma once

// T083: Zero-cost Tracy profiler macros for Hybrid Engine modules.
// Enable via SCons `tracy=yes` (or `profiler=tracy`). Compiles to no-op when disabled.

#if defined(HYBRID_TRACY_ENABLED) || defined(GODOT_USE_TRACY)
#include "core/profiling/profiling.h"
#define HYBRID_ZONE_SCOPED(m_name) GodotProfileZone(m_name)
#define HYBRID_FRAME_MARK GodotProfileFrameMark
#define HYBRID_TRACY_ACTIVE 1
#else
#define HYBRID_ZONE_SCOPED(m_name) ((void)0)
#define HYBRID_FRAME_MARK ((void)0)
#define HYBRID_TRACY_ACTIVE 0
#endif
