#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace ge
{
	/**
	 * The performance overlay (F2, or Window > Performance overlay): a small box in a corner of the
	 * screen for recording videos and GIFs, shown also when the editor is hidden (Tab) and in play mode.
	 *
	 *   RTX 5070  |  2560 x 1369, 4x MSAA  |  Release
	 *   GPU 1.85 ms   CPU 1.88 ms   (532 fps)
	 *   [frame-time graph of the last 4 s: GPU in green, CPU in grey, the 60 fps line]
	 *   Grass.Draw      1.34  ||||||||||||
	 *   Grass.Generate  0.24  ||
	 *   ...
	 *   Blades  340k near   1.00M far   (compute path)
	 *
	 * Frame time in milliseconds first (that is what adds up and what a budget is in), the fps after it.
	 * The pass list is every GPU timer scope the profiler has, largest first, so a new pass appears in
	 * it on its own. It reads only what it is given: App fills the inputs each frame.
	 */
	class PerfOverlay
	{
	public:
		struct Inputs
		{
			std::string GpuName;
			uint32_t Width = 0;
			uint32_t Height = 0;
			uint32_t MsaaSamples = 1;
			const char* Build = "";
			bool VSync = false;
			std::vector<std::pair<std::string, float>> Passes;	// smoothed GPU ms per profiler scope, "Frame" included
			bool GrassEnabled = true;
			uint32_t NearBlades = 0;
			uint32_t FarBlades = 0;
			const char* GrassPath = "";			// "compute path" / "mesh shader path"
			std::string Note;					// e.g. how the mesh path's shaders had to be compiled
		};

		enum class Corner : int
		{
			TopLeft,
			TopRight,
			BottomLeft,
			BottomRight,
		};

		/** Every frame, shown or not, so the graph is full the moment it is switched on. */
		void AddFrame(float cpuMilliseconds, float gpuMilliseconds);

		/** Inside the ImGui frame. */
		void Draw(const Inputs& inputs, Corner corner, float scale) const;

		static const char* GetCornerName(Corner corner);

	private:
		static constexpr int kHistory = 240;		// 4 s at 60 fps
		float m_Cpu[kHistory] = {};
		float m_Gpu[kHistory] = {};
		int m_Next = 0;
		int m_Count = 0;
		float m_SmoothedCpu = 0.f;
	};
}
