#pragma once

#include <DirectXMath.h>
#include <cstdint>
#include <string>
#include <vector>

namespace ge
{
	/**
	 * Immediate-mode debug shapes in the 3D world: call Line / Circle / Cone / Text from anywhere during
	 * the frame, and they are drawn on top of the frame once, then forgotten. The standard engine tool
	 * for seeing what code is thinking (UE's DrawDebugLine, Unity's Debug.DrawLine).
	 *
	 * This class only collects shapes; it knows nothing about how they are drawn. The editor draws them
	 * as an overlay (editor/DebugDrawOverlay), so game code can use it without depending on the UI.
	 * Main thread only (the AI thinks on worker threads and draws afterwards, from what it stored).
	 *
	 * Colours are 0xAABBGGRR (the ImGui order), e.g. kRed = 0xFF4040FF.
	 */
	class DebugDraw
	{
	public:
		static constexpr uint32_t kWhite = 0xFFFFFFFF;
		static constexpr uint32_t kRed = 0xFF4646F0;
		static constexpr uint32_t kGreen = 0xFF50E060;
		static constexpr uint32_t kBlue = 0xFFF0A040;
		static constexpr uint32_t kYellow = 0xFF40E0F0;
		static constexpr uint32_t kOrange = 0xFF2090FF;
		static constexpr uint32_t kGrey = 0xFF909090;
		static constexpr uint32_t kCyan = 0xFFF0E040;
		static constexpr uint32_t kMagenta = 0xFFF060F0;

		struct Line
		{
			DirectX::XMFLOAT3 A;
			DirectX::XMFLOAT3 B;
			uint32_t Color;
			float Thickness;
		};
		struct Label
		{
			DirectX::XMFLOAT3 Position;
			std::string Text;
			uint32_t Color;
		};

		static DebugDraw& Get();

		void AddLine(const DirectX::XMFLOAT3& a, const DirectX::XMFLOAT3& b, uint32_t color, float thickness = 1.5f);
		/** A circle lying on the ground (or at center.z). */
		void AddCircle(const DirectX::XMFLOAT3& center, float radius, uint32_t color, int segments = 24, float thickness = 1.5f);
		/** A vision cone on the ground: two edges and the arc, from origin, yaw and half angle in degrees. */
		void AddCone(const DirectX::XMFLOAT3& origin, float yawDegrees, float halfAngleDegrees, float range, uint32_t color, float thickness = 1.5f);
		/** A small cross. */
		void AddPoint(const DirectX::XMFLOAT3& position, float size, uint32_t color, float thickness = 2.f);
		/** A line with an arrow head at b. */
		void AddArrow(const DirectX::XMFLOAT3& a, const DirectX::XMFLOAT3& b, uint32_t color, float thickness = 2.f);
		void AddText(const DirectX::XMFLOAT3& position, std::string text, uint32_t color = kWhite);

		const std::vector<Line>& GetLines() const { return m_Lines; }
		const std::vector<Label>& GetLabels() const { return m_Labels; }
		/** After drawing: start the next frame empty. */
		void Clear();

		/** Off: every Add call is ignored (no cost beyond the call). */
		bool Enabled = true;

	private:
		std::vector<Line> m_Lines;
		std::vector<Label> m_Labels;
	};
}
