#include "editor/PerfOverlay.h"

#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace ge
{
	namespace
	{
		const ImU32 kGpuColor = IM_COL32(120, 220, 110, 255);
		const ImU32 kCpuColor = IM_COL32(200, 200, 200, 150);
		const ImU32 kGridColor = IM_COL32(255, 255, 255, 40);
		const ImU32 kBudgetColor = IM_COL32(255, 190, 80, 140);

		/** 1200000 -> "1.20M", 340000 -> "340k", 950 -> "950". */
		std::string FormatCount(uint32_t count)
		{
			char text[32];
			if (count >= 1000000)
			{
				std::snprintf(text, sizeof(text), "%.2fM", count / 1000000.0);
			}
			else if (count >= 1000)
			{
				std::snprintf(text, sizeof(text), "%.0fk", count / 1000.0);
			}
			else
			{
				std::snprintf(text, sizeof(text), "%u", count);
			}
			return text;
		}

		/** The graph's top: a round number of ms above the highest value, at least 2 ms. */
		float NiceScale(float highest)
		{
			const float steps[] = { 2.f, 4.f, 5.f, 8.f, 10.f, 16.7f, 20.f, 25.f, 33.3f, 50.f, 100.f };
			for (const float step : steps)
			{
				if (highest * 1.1f <= step)
				{
					return step;
				}
			}
			return std::ceil(highest * 1.1f / 50.f) * 50.f;
		}
	}

	void PerfOverlay::AddFrame(float cpuMilliseconds, float gpuMilliseconds)
	{
		m_Cpu[m_Next] = cpuMilliseconds;
		m_Gpu[m_Next] = gpuMilliseconds;
		m_Next = (m_Next + 1) % kHistory;
		m_Count = std::min(m_Count + 1, kHistory);
		// The CPU number is the frame's wall time: smoothed a little so the text can be read.
		m_SmoothedCpu += (cpuMilliseconds - m_SmoothedCpu) * (m_SmoothedCpu == 0.f ? 1.f : 0.05f);
	}

	const char* PerfOverlay::GetCornerName(Corner corner)
	{
		switch (corner)
		{
		case Corner::TopLeft: return "Top left";
		case Corner::TopRight: return "Top right";
		case Corner::BottomLeft: return "Bottom left";
		default: return "Bottom right";
		}
	}

	void PerfOverlay::Draw(const Inputs& inputs, Corner corner, float scale) const
	{
		// ---- Where: a corner of the screen, clear of the edge ----
		const ImGuiViewport* viewport = ImGui::GetMainViewport();
		const float margin = 12.f * scale;
		const bool right = corner == Corner::TopRight || corner == Corner::BottomRight;
		const bool bottom = corner == Corner::BottomLeft || corner == Corner::BottomRight;
		const ImVec2 position(right ? viewport->WorkPos.x + viewport->WorkSize.x - margin : viewport->WorkPos.x + margin,
			bottom ? viewport->WorkPos.y + viewport->WorkSize.y - margin : viewport->WorkPos.y + margin);
		ImGui::SetNextWindowPos(position, ImGuiCond_Always, ImVec2(right ? 1.f : 0.f, bottom ? 1.f : 0.f));
		ImGui::SetNextWindowBgAlpha(0.62f);
		const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav
			| ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_AlwaysAutoResize;
		if (!ImGui::Begin("##PerfOverlay", nullptr, flags))
		{
			ImGui::End();
			return;
		}
		// Bigger text for a recording: Dear ImGui 1.92+ renders fonts at any size, so this stays sharp.
		ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * scale);

		// ---- What it runs on: without this line a number means nothing ----
		ImGui::TextDisabled("%s  |  %u x %u, %ux MSAA  |  %s", inputs.GpuName.c_str(), inputs.Width, inputs.Height, inputs.MsaaSamples, inputs.Build);

		// ---- The frame ----
		float gpuFrame = 0.f;
		for (const auto& [name, milliseconds] : inputs.Passes)
		{
			if (name == "Frame")
			{
				gpuFrame = milliseconds;
			}
		}
		const float fps = m_SmoothedCpu > 0.f ? 1000.f / m_SmoothedCpu : 0.f;
		ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kGpuColor), "GPU %.2f ms", gpuFrame);
		ImGui::SameLine();
		ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kCpuColor), "  CPU %.2f ms", m_SmoothedCpu);
		ImGui::SameLine();
		ImGui::TextDisabled("  (%.0f fps)", fps);
		if (inputs.VSync)
		{
			ImGui::TextDisabled("vsync on: the CPU time waits for the display (V turns it off)");
		}

		// ---- The last 4 seconds: is it steady? ----
		const float graphWidth = 300.f * scale;
		const float graphHeight = 56.f * scale;
		const ImVec2 origin = ImGui::GetCursorScreenPos();
		ImDrawList* draw = ImGui::GetWindowDrawList();
		float highest = 0.f;
		for (int i = 0; i < m_Count; ++i)
		{
			highest = std::max({ highest, m_Gpu[i], inputs.VSync ? 0.f : m_Cpu[i] });
		}
		const float top = NiceScale(highest);
		draw->AddRectFilled(origin, ImVec2(origin.x + graphWidth, origin.y + graphHeight), IM_COL32(0, 0, 0, 90));
		draw->AddLine(ImVec2(origin.x, origin.y + graphHeight * 0.5f), ImVec2(origin.x + graphWidth, origin.y + graphHeight * 0.5f), kGridColor);
		if (top > 16.7f)
		{
			// The 60 fps budget, when the scale reaches it.
			const float y = origin.y + graphHeight * (1.f - 16.7f / top);
			draw->AddLine(ImVec2(origin.x, y), ImVec2(origin.x + graphWidth, y), kBudgetColor);
		}
		auto plot = [&](const float* values, ImU32 color)
		{
			ImVec2 previous;
			for (int i = 0; i < m_Count; ++i)
			{
				// Oldest on the left, newest on the right.
				const int index = (m_Next - m_Count + i + kHistory) % kHistory;
				const float x = origin.x + graphWidth * (float)(kHistory - m_Count + i) / (float)(kHistory - 1);
				const float y = origin.y + graphHeight * (1.f - std::min(values[index] / top, 1.f));
				const ImVec2 point(x, y);
				if (i > 0)
				{
					draw->AddLine(previous, point, color, 1.5f * scale);
				}
				previous = point;
			}
		};
		if (!inputs.VSync)
		{
			plot(m_Cpu, kCpuColor);
		}
		plot(m_Gpu, kGpuColor);
		char scaleText[32];
		std::snprintf(scaleText, sizeof(scaleText), "%.1f ms", top);
		draw->AddText(ImVec2(origin.x + 4.f * scale, origin.y + 2.f * scale), IM_COL32(255, 255, 255, 120), scaleText);
		ImGui::Dummy(ImVec2(graphWidth, graphHeight));

		// ---- Where the GPU time goes: every pass, largest first, with a bar ----
		std::vector<std::pair<std::string, float>> passes;
		for (const auto& pass : inputs.Passes)
		{
			if (pass.first != "Frame" && pass.second >= 0.005f)
			{
				passes.push_back(pass);
			}
		}
		std::sort(passes.begin(), passes.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
		if (!passes.empty() && ImGui::BeginTable("##passes", 3, ImGuiTableFlags_SizingFixedFit))
		{
			const float barWidth = 110.f * scale;
			for (const auto& [name, milliseconds] : passes)
			{
				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				ImGui::TextUnformatted(name.c_str());
				ImGui::TableNextColumn();
				ImGui::Text("%5.2f", milliseconds);
				ImGui::TableNextColumn();
				const ImVec2 bar = ImGui::GetCursorScreenPos();
				const float share = gpuFrame > 0.f ? std::min(milliseconds / gpuFrame, 1.f) : 0.f;
				const float height = ImGui::GetTextLineHeight() * 0.6f;
				const float y = bar.y + (ImGui::GetTextLineHeight() - height) * 0.5f;
				draw->AddRectFilled(ImVec2(bar.x, y), ImVec2(bar.x + barWidth * share, y + height), kGpuColor);
				ImGui::Dummy(ImVec2(barWidth, ImGui::GetTextLineHeight()));
			}
			ImGui::EndTable();
		}

		// ---- How much grass that was ----
		if (inputs.GrassEnabled)
		{
			ImGui::Text("Blades  %s near  %s far", FormatCount(inputs.NearBlades).c_str(), FormatCount(inputs.FarBlades).c_str());
			ImGui::SameLine();
			ImGui::TextDisabled("(%s)", inputs.GrassPath);
		}
		else
		{
			ImGui::TextDisabled("Grass off (G)");
		}
		if (!inputs.Note.empty())
		{
			ImGui::TextDisabled("%s", inputs.Note.c_str());
		}
		ImGui::PopFont();
		ImGui::End();
	}
}
