#include "editor/Benchmark.h"

#include "core/Log.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <system_error>

namespace ge
{
	namespace fs = std::filesystem;

	namespace
	{
		std::string Format(const char* format, double value)
		{
			char text[64];
			std::snprintf(text, sizeof(text), format, value);
			return text;
		}

		/** A CSV field: quoted, with quotes doubled, so names with commas stay one field. */
		std::string CsvText(const std::string& text)
		{
			std::string out = "\"";
			for (const char c : text)
			{
				out += c;
				if (c == '"')
				{
					out += '"';
				}
			}
			return out + "\"";
		}

		float FindScope(const Benchmark::Sample& sample, const std::string& name)
		{
			for (const auto& [scope, milliseconds] : sample.GpuMilliseconds)
			{
				if (scope == name)
				{
					return milliseconds;
				}
			}
			return 0.f;
		}

		void ReadOptional(const JsonValue& json, const char* key, std::optional<bool>& target)
		{
			if (json.Has(key))
			{
				target = json.Get(key).AsBool(false);
			}
		}

		void ReadOptional(const JsonValue& json, const char* key, std::optional<int>& target)
		{
			if (json.Has(key))
			{
				target = json.Get(key).AsInt(0);
			}
		}

		template <typename T>
		void WriteOptional(JsonValue& json, const char* key, const std::optional<T>& value)
		{
			if (value.has_value())
			{
				json[key] = JsonValue(*value);
			}
		}

		Benchmark::Setup MakeSetup(const char* name, std::optional<bool> mesh, std::optional<bool> grass, std::optional<bool> shadows, std::optional<bool> shadowGrass)
		{
			Benchmark::Setup setup;
			setup.Name = name;
			setup.MeshShaderPath = mesh;
			setup.Grass = grass;
			setup.Shadows = shadows;
			setup.ShadowGrass = shadowGrass;
			return setup;
		}
	}

	std::string Benchmark::Setup::Describe() const
	{
		std::string text;
		auto add = [&text](const std::string& part) { text += (text.empty() ? "" : ", ") + part; };
		if (MeshShaderPath.has_value())
		{
			add(*MeshShaderPath ? "mesh shader path" : "compute path");
		}
		if (Grass.has_value())
		{
			add(*Grass ? "grass on" : "grass off");
		}
		if (Shadows.has_value())
		{
			add(*Shadows ? "shadows on" : "shadows off");
		}
		if (ShadowObjects.has_value())
		{
			add(*ShadowObjects ? "objects cast" : "objects do not cast");
		}
		if (ShadowScenery.has_value())
		{
			add(*ShadowScenery ? "stands cast" : "stands do not cast");
		}
		if (ShadowGrass.has_value())
		{
			add(*ShadowGrass ? "grass casts" : "grass does not cast");
		}
		if (ShadowResolution.has_value())
		{
			add("shadow map " + std::to_string(*ShadowResolution));
		}
		if (ShadowCascades.has_value())
		{
			add(std::to_string(*ShadowCascades) + " cascades");
		}
		return text.empty() ? "the editor's settings" : text;
	}

	Benchmark::Plan Benchmark::MakeDefaultPlan()
	{
		Plan plan;
		// For the default pitch: centred on the origin, 105 m along X, stands 41 m either side.
		plan.Shots = {
			{ "Touchline, eye height", { 0.f, -3700.f, 170.f }, 90.f, -8.f },
			{ "Along the pitch, low", { -5000.f, -2000.f, 150.f }, 10.f, -4.f },
			{ "Grass close-up", { 0.f, -500.f, 45.f }, 60.f, -30.f },
			{ "High behind the goal", { -7000.f, 0.f, 3500.f }, 0.f, -25.f },
		};

		Setup compute = MakeSetup("Compute, no shadows", false, true, false, std::nullopt);
		Setup computeShadows = MakeSetup("Compute, shadows, grass not casting", false, true, true, false);
		Setup computeAll = MakeSetup("Compute, shadows", false, true, true, true);
		Setup mesh = MakeSetup("Mesh, no shadows", true, true, false, std::nullopt);
		Setup meshShadows = MakeSetup("Mesh, shadows, grass not casting", true, true, true, false);
		Setup meshAll = MakeSetup("Mesh, shadows", true, true, true, true);
		Setup noGrass = MakeSetup("No grass, shadows", std::nullopt, false, true, std::nullopt);
		Setup bigShadows = MakeSetup("Compute, shadows 4096", false, true, true, true);
		bigShadows.ShadowResolution = 4096;
		Setup oneCascade = MakeSetup("Compute, shadows, 2 cascades", false, true, true, true);
		oneCascade.ShadowCascades = 2;
		oneCascade.Enabled = false;		// a variant to switch on when comparing cascade counts
		plan.Setups = { compute, computeShadows, computeAll, mesh, meshShadows, meshAll, noGrass, bigShadows, oneCascade };
		return plan;
	}

	JsonValue Benchmark::SavePlan(const Plan& plan)
	{
		JsonValue json = JsonValue::Object();
		json["warmupFrames"] = plan.WarmupFrames;
		json["measureFrames"] = plan.MeasureFrames;
		JsonValue shots = JsonValue::Array();
		for (const Shot& shot : plan.Shots)
		{
			JsonValue item = JsonValue::Object();
			item["name"] = shot.Name;
			item["position"] = MakeVector(shot.Position.x, shot.Position.y, shot.Position.z);
			item["yaw"] = shot.YawDegrees;
			item["pitch"] = shot.PitchDegrees;
			shots.Push(std::move(item));
		}
		json["shots"] = std::move(shots);
		JsonValue setups = JsonValue::Array();
		for (const Setup& setup : plan.Setups)
		{
			JsonValue item = JsonValue::Object();
			item["name"] = setup.Name;
			item["enabled"] = setup.Enabled;
			WriteOptional(item, "meshShaderPath", setup.MeshShaderPath);
			WriteOptional(item, "grass", setup.Grass);
			WriteOptional(item, "shadows", setup.Shadows);
			WriteOptional(item, "shadowObjects", setup.ShadowObjects);
			WriteOptional(item, "shadowScenery", setup.ShadowScenery);
			WriteOptional(item, "shadowGrass", setup.ShadowGrass);
			WriteOptional(item, "shadowResolution", setup.ShadowResolution);
			WriteOptional(item, "shadowCascades", setup.ShadowCascades);
			setups.Push(std::move(item));
		}
		json["setups"] = std::move(setups);
		return json;
	}

	bool Benchmark::LoadPlan(const JsonValue& json, Plan& plan, std::string& error)
	{
		if (!json.IsObject())
		{
			error = "not a benchmark plan (expected an object)";
			return false;
		}
		Plan loaded = MakeDefaultPlan();
		ReadField(json, "warmupFrames", loaded.WarmupFrames);
		ReadField(json, "measureFrames", loaded.MeasureFrames);
		if (json.Get("shots").IsArray())
		{
			loaded.Shots.clear();
			for (const JsonValue& item : json.Get("shots").GetItems())
			{
				Shot shot;
				ReadField(item, "name", shot.Name);
				ReadVector(item.Get("position"), &shot.Position.x, 3);
				ReadField(item, "yaw", shot.YawDegrees);
				ReadField(item, "pitch", shot.PitchDegrees);
				loaded.Shots.push_back(shot);
			}
		}
		if (json.Get("setups").IsArray())
		{
			loaded.Setups.clear();
			for (const JsonValue& item : json.Get("setups").GetItems())
			{
				Setup setup;
				ReadField(item, "name", setup.Name);
				ReadField(item, "enabled", setup.Enabled);
				ReadOptional(item, "meshShaderPath", setup.MeshShaderPath);
				ReadOptional(item, "grass", setup.Grass);
				ReadOptional(item, "shadows", setup.Shadows);
				ReadOptional(item, "shadowObjects", setup.ShadowObjects);
				ReadOptional(item, "shadowScenery", setup.ShadowScenery);
				ReadOptional(item, "shadowGrass", setup.ShadowGrass);
				ReadOptional(item, "shadowResolution", setup.ShadowResolution);
				ReadOptional(item, "shadowCascades", setup.ShadowCascades);
				loaded.Setups.push_back(setup);
			}
		}
		// At least 2 warm-up frames: the GPU times arrive two frames late (AddSample).
		loaded.WarmupFrames = std::clamp(loaded.WarmupFrames, 2, 10000);
		loaded.MeasureFrames = std::clamp(loaded.MeasureFrames, 1, 100000);
		plan = std::move(loaded);
		return true;
	}

	bool Benchmark::Start(const Context& context)
	{
		m_Plan.WarmupFrames = std::clamp(m_Plan.WarmupFrames, 2, 10000);
		m_Plan.MeasureFrames = std::clamp(m_Plan.MeasureFrames, 1, 100000);
		m_Context = context;
		m_Steps.clear();
		for (int setup = 0; setup < (int)m_Plan.Setups.size(); ++setup)
		{
			if (!m_Plan.Setups[setup].Enabled)
			{
				continue;
			}
			for (int shot = 0; shot < (int)m_Plan.Shots.size(); ++shot)
			{
				m_Steps.push_back({ setup, shot });
			}
		}
		m_Results.clear();
		m_AllSamples.clear();
		m_StepSamples.clear();
		m_StepIndex = 0;
		m_FrameInStep = 0;
		m_Cancelled = false;
		m_CancelRequested = false;
		m_JustFinished = false;
		m_Running = !m_Steps.empty();
		if (!m_Running)
		{
			GE_LOG("Benchmark: nothing to run (no enabled setup, or no shot)");
		}
		return m_Running;
	}

	float Benchmark::GetProgress() const
	{
		if (m_Steps.empty())
		{
			return 0.f;
		}
		const float framesPerStep = (float)(m_Plan.WarmupFrames + m_Plan.MeasureFrames);
		return std::clamp(((float)m_StepIndex + (float)m_FrameInStep / framesPerStep) / (float)m_Steps.size(), 0.f, 1.f);
	}

	void Benchmark::AddSample(const Sample& sample)
	{
		if (m_Running && IsMeasuring() && !sample.GpuMilliseconds.empty())
		{
			m_StepSamples.push_back(sample);
		}
	}

	void Benchmark::EndFrame()
	{
		if (!m_Running)
		{
			return;
		}
		++m_FrameInStep;
		if (m_FrameInStep >= m_Plan.WarmupFrames + m_Plan.MeasureFrames)
		{
			FinishStep();
		}
	}

	void Benchmark::SkipCurrentStep()
	{
		if (!m_Running)
		{
			return;
		}
		StepResult result;
		result.Setup = GetCurrentSetup().Name;
		result.Shot = GetCurrentShot().Name;
		result.Skipped = true;
		m_Results.push_back(result);
		m_AllSamples.emplace_back();
		m_StepSamples.clear();
		++m_StepIndex;
		m_FrameInStep = 0;
		if (m_StepIndex >= (int)m_Steps.size())
		{
			EndRun();
		}
	}

	void Benchmark::Summarise(std::vector<float> values, float& average, float& median, float& p95, float& minimum, float& maximum)
	{
		average = median = p95 = minimum = maximum = 0.f;
		if (values.empty())
		{
			return;
		}
		std::sort(values.begin(), values.end());
		double sum = 0.0;
		for (const float value : values)
		{
			sum += value;
		}
		const size_t count = values.size();
		average = (float)(sum / (double)count);
		median = (count % 2 == 1) ? values[count / 2] : 0.5f * (values[count / 2 - 1] + values[count / 2]);
		const size_t p95Index = (size_t)std::ceil(0.95 * (double)count) - 1;
		p95 = values[std::min(p95Index, count - 1)];
		minimum = values.front();
		maximum = values.back();
	}

	void Benchmark::FinishStep()
	{
		StepResult result;
		result.Setup = GetCurrentSetup().Name;
		result.Shot = GetCurrentShot().Name;
		result.Frames = (int)m_StepSamples.size();

		std::vector<float> gpuFrames;
		std::vector<float> cpuFrames;
		double nearBlades = 0.0;
		double farBlades = 0.0;
		for (const Sample& sample : m_StepSamples)
		{
			gpuFrames.push_back(FindScope(sample, "Frame"));
			cpuFrames.push_back(sample.CpuMilliseconds);
			nearBlades += sample.NearBlades;
			farBlades += sample.FarBlades;
			// Every scope's average, in the order the scopes first appear.
			for (const auto& [scope, milliseconds] : sample.GpuMilliseconds)
			{
				auto found = std::find_if(result.ScopeAverages.begin(), result.ScopeAverages.end(), [&](const auto& entry) { return entry.first == scope; });
				if (found == result.ScopeAverages.end())
				{
					result.ScopeAverages.emplace_back(scope, milliseconds);
				}
				else
				{
					found->second += milliseconds;
				}
			}
		}
		float unused = 0.f;
		Summarise(gpuFrames, result.GpuAverage, result.GpuMedian, result.GpuP95, result.GpuMin, result.GpuMax);
		Summarise(cpuFrames, result.CpuAverage, unused, unused, unused, unused);
		if (result.Frames > 0)
		{
			for (auto& entry : result.ScopeAverages)
			{
				entry.second /= (float)result.Frames;
			}
			result.NearBlades = nearBlades / result.Frames;
			result.FarBlades = farBlades / result.Frames;
		}
		GE_LOG("Benchmark: %-36s %-24s GPU %.2f ms (median %.2f, 95%% %.2f)", result.Setup.c_str(), result.Shot.c_str(), result.GpuAverage, result.GpuMedian, result.GpuP95);
		m_Results.push_back(std::move(result));
		m_AllSamples.push_back(std::move(m_StepSamples));
		m_StepSamples.clear();

		++m_StepIndex;
		m_FrameInStep = 0;
		if (m_StepIndex >= (int)m_Steps.size())
		{
			EndRun();
		}
	}

	void Benchmark::Cancel()
	{
		if (!m_Running)
		{
			return;
		}
		m_Cancelled = true;
		EndRun();
	}

	void Benchmark::EndRun()
	{
		m_Running = false;
		m_CancelRequested = false;
		m_JustFinished = true;
		m_StepSamples.clear();
	}

	std::string Benchmark::MakeReport() const
	{
		std::string text;
		text += "grassengine benchmark\r\n";
		text += "=====================\r\n";
		text += "GPU:          " + m_Context.GpuName + "\r\n";
		text += "Resolution:   " + std::to_string(m_Context.Width) + " x " + std::to_string(m_Context.Height) + " (4x MSAA)\r\n";
		text += "Build:        " + m_Context.Configuration + "\r\n";
		text += "Frames:       " + std::to_string(m_Plan.WarmupFrames) + " warm-up + " + std::to_string(m_Plan.MeasureFrames) + " measured per shot, vsync off\r\n";
		if (m_Cancelled)
		{
			text += "CANCELLED:    only the steps below finished\r\n";
		}
		text += "\r\nSetups\r\n";
		for (const Setup& setup : m_Plan.Setups)
		{
			if (setup.Enabled)
			{
				text += "  " + setup.Name + ": " + setup.Describe() + "\r\n";
			}
		}
		text += "\r\nShots\r\n";
		for (const Shot& shot : m_Plan.Shots)
		{
			text += "  " + shot.Name + Format(": (%.0f, ", shot.Position.x) + Format("%.0f, ", shot.Position.y) + Format("%.0f) cm, ", shot.Position.z) +
				Format("yaw %.0f, ", shot.YawDegrees) + Format("pitch %.0f deg\r\n", shot.PitchDegrees);
		}

		// The table: GPU frame time, median (ms), one row per setup, one column per shot.
		text += "\r\nGPU frame time, median ms (lower is better)\r\n\r\n";
		const size_t nameWidth = 38;
		std::string header = std::string("Setup") + std::string(nameWidth - 5, ' ');
		for (size_t shot = 0; shot < m_Plan.Shots.size(); ++shot)
		{
			header += Format("  shot %-5.0f", (double)(shot + 1));
		}
		text += header + "\r\n";
		for (const Setup& setup : m_Plan.Setups)
		{
			if (!setup.Enabled)
			{
				continue;
			}
			std::string row = setup.Name.substr(0, nameWidth - 1);
			row += std::string(nameWidth - row.size(), ' ');
			bool any = false;
			for (const Shot& shot : m_Plan.Shots)
			{
				const StepResult* found = nullptr;
				for (const StepResult& result : m_Results)
				{
					if (result.Setup == setup.Name && result.Shot == shot.Name)
					{
						found = &result;
					}
				}
				if (found == nullptr)
				{
					row += "  -         ";
				}
				else if (found->Skipped)
				{
					row += "  skipped   ";
					any = true;
				}
				else
				{
					row += Format("  %-10.2f", found->GpuMedian);
					any = true;
				}
			}
			if (any)
			{
				text += row + "\r\n";
			}
		}
		text += "\r\nShots: ";
		for (size_t shot = 0; shot < m_Plan.Shots.size(); ++shot)
		{
			text += (shot == 0 ? "" : ", ") + std::to_string(shot + 1) + " = " + m_Plan.Shots[shot].Name;
		}
		text += "\r\n\r\nsummary.csv has every pass's time per step; frames.csv every measured frame.\r\n";
		if (!m_Context.MeshShadersAvailable)
		{
			text += "The mesh shader path was not available (no mesh shaders, or its pipeline failed: see the log): its setups were skipped.\r\n";
		}
		else if (!m_Context.MeshPathNote.empty())
		{
			text += "Note: the mesh shader path ran with " + m_Context.MeshPathNote + " (the driver refused the -O3 pair), so it may be at a disadvantage.\r\n";
		}
		return text;
	}

	fs::path Benchmark::WriteFiles(const fs::path& parent, const std::string& timestamp) const
	{
		std::error_code code;
		const fs::path folder = parent / timestamp;
		fs::create_directories(folder, code);
		if (code)
		{
			GE_LOG("Benchmark: cannot make %s", folder.string().c_str());
			return {};
		}

		// Every scope that appeared, in first-seen order: the columns.
		std::vector<std::string> scopes;
		for (const StepResult& result : m_Results)
		{
			for (const auto& entry : result.ScopeAverages)
			{
				if (std::find(scopes.begin(), scopes.end(), entry.first) == scopes.end())
				{
					scopes.push_back(entry.first);
				}
			}
		}

		{
			std::ofstream file(folder / "summary.csv", std::ios::binary);
			file << "setup,shot,frames,gpu_avg_ms,gpu_median_ms,gpu_p95_ms,gpu_min_ms,gpu_max_ms,cpu_avg_ms,fps,near_blades,far_blades";
			for (const std::string& scope : scopes)
			{
				file << "," << CsvText(scope + " ms");
			}
			file << "\r\n";
			for (const StepResult& result : m_Results)
			{
				file << CsvText(result.Setup) << "," << CsvText(result.Shot) << ",";
				if (result.Skipped)
				{
					file << "skipped\r\n";
					continue;
				}
				file << result.Frames << Format(",%.4f", result.GpuAverage) << Format(",%.4f", result.GpuMedian) << Format(",%.4f", result.GpuP95)
					<< Format(",%.4f", result.GpuMin) << Format(",%.4f", result.GpuMax) << Format(",%.4f", result.CpuAverage)
					<< Format(",%.1f", result.CpuAverage > 0.f ? 1000.0 / result.CpuAverage : 0.0)
					<< Format(",%.0f", result.NearBlades) << Format(",%.0f", result.FarBlades);
				for (const std::string& scope : scopes)
				{
					float milliseconds = 0.f;
					for (const auto& entry : result.ScopeAverages)
					{
						if (entry.first == scope)
						{
							milliseconds = entry.second;
						}
					}
					file << Format(",%.4f", milliseconds);
				}
				file << "\r\n";
			}
			if (!file)
			{
				GE_LOG("Benchmark: cannot write summary.csv");
				return {};
			}
		}

		{
			std::ofstream file(folder / "frames.csv", std::ios::binary);
			file << "setup,shot,frame,cpu_ms,near_blades,far_blades";
			for (const std::string& scope : scopes)
			{
				file << "," << CsvText(scope + " ms");
			}
			file << "\r\n";
			for (size_t step = 0; step < m_Results.size() && step < m_AllSamples.size(); ++step)
			{
				const std::vector<Sample>& samples = m_AllSamples[step];
				for (size_t frame = 0; frame < samples.size(); ++frame)
				{
					const Sample& sample = samples[frame];
					file << CsvText(m_Results[step].Setup) << "," << CsvText(m_Results[step].Shot) << "," << frame << Format(",%.4f", sample.CpuMilliseconds)
						<< "," << sample.NearBlades << "," << sample.FarBlades;
					for (const std::string& scope : scopes)
					{
						file << Format(",%.4f", FindScope(sample, scope));
					}
					file << "\r\n";
				}
			}
		}

		{
			std::ofstream file(folder / "report.txt", std::ios::binary);
			const std::string report = MakeReport();
			file.write(report.data(), (std::streamsize)report.size());
		}
		return folder;
	}
}
