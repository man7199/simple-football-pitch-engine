#pragma once

#include "gpu/ShaderTypes.h"
#include "render/ShadowSettings.h"
#include "render/SkySettings.h"

#include <cstdint>

namespace ge
{
	/** View settings that both the hotkeys (App) and the editor's panels change. */
	struct RenderOptions
	{
		bool VSync = true;
		uint32_t DebugMode = DEBUG_MODE_NONE;	// DEBUG_MODE_* in ShaderShared.h
		bool FreezeCulling = false;				// culling and LOD keep the camera of the moment it was switched on
		bool ShowUi = true;						// Tab hides every panel
		bool ShowPerfOverlay = false;			// F2: frame time, GPU passes and a graph in a corner (editor/PerfOverlay)
		int PerfOverlayCorner = 2;				// PerfOverlay::Corner: 0 top left, 1 top right, 2 bottom left (clear of the HUD), 3 bottom right
		float PerfOverlayScale = 1.3f;			// text size for recordings
		SkySettings Sky;						// the sun and the sky
		ShadowSettings Shadows;					// the sun's shadows
	};
}
