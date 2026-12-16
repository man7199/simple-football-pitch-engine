#pragma once

#include "core/Json.h"

#include <DirectXMath.h>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace ge
{
	/**
	 * The benchmark (Window > Benchmark, or start the program with -benchmark): the same camera shots
	 * under several setups, each measured with the GPU timers, written to CSV files.
	 *
	 * A run is a list of steps, one per (setup, shot). Each step holds still for WarmupFrames (the new
	 * settings settle: buffers grow, the shadow map is remade, the timings catch up) and then records
	 * MeasureFrames. Shots are still cameras rather than a flight, so every frame of a step shows the
	 * same image and the numbers are comparable between setups and between runs.
	 *
	 * This class only plans and counts: App applies each step's setup and camera, feeds in every frame's
	 * timings (AddSample) and calls EndFrame. It has no GPU code, so the sequencing, the statistics and
	 * the files are tested without one.
	 */
	class Benchmark
	{
	public:
		/** A still camera: where it is and where it looks. */
		struct Shot
		{
			std::string Name;
			DirectX::XMFLOAT3 Position = { 0.f, 0.f, 170.f };	// cm
			float YawDegrees = 90.f;						// compass: 0 = +X, 90 = +Y (Camera)
			float PitchDegrees = 0.f;						// up is positive
		};

		/** One set of settings to measure. A field left empty keeps whatever the editor has. */
		struct Setup
		{
			std::string Name;
			bool Enabled = true;
			std::optional<bool> MeshShaderPath;			// false = compute path
			std::optional<bool> Grass;
			std::optional<bool> Shadows;
			std::optional<bool> ShadowObjects;
			std::optional<bool> ShadowScenery;
			std::optional<bool> ShadowGrass;
			std::optional<int> ShadowResolution;
			std::optional<int> ShadowCascades;

			/** A short list of what it changes, for the report ("mesh path, shadows on, ..."). */
			std::string Describe() const;
		};

		struct Plan
		{
			int WarmupFrames = 90;
			int MeasureFrames = 300;
			std::vector<Shot> Shots;
			std::vector<Setup> Setups;
		};

		/** One frame's numbers, as App reads them (GPU times are a couple of frames old: see AddSample). */
		struct Sample
		{
			std::vector<std::pair<std::string, float>> GpuMilliseconds;	// per profiler scope ("Frame" = the whole frame)
			float CpuMilliseconds = 0.f;		// wall time of the frame on the CPU (vsync is off while measuring)
			uint32_t NearBlades = 0;
			uint32_t FarBlades = 0;
		};

		/** A finished step's statistics. */
		struct StepResult
		{
			std::string Setup;
			std::string Shot;
			bool Skipped = false;				// the setup could not run (no mesh shaders)
			int Frames = 0;
			float GpuAverage = 0.f;				// "Frame" scope, ms
			float GpuMedian = 0.f;
			float GpuP95 = 0.f;					// 95 % of frames were at most this
			float GpuMin = 0.f;
			float GpuMax = 0.f;
			float CpuAverage = 0.f;
			double NearBlades = 0.0;			// average per frame
			double FarBlades = 0.0;
			std::vector<std::pair<std::string, float>> ScopeAverages;	// every scope seen, average ms
		};

		/** What the run was on: written into the report. */
		struct Context
		{
			std::string GpuName;
			uint32_t Width = 0;
			uint32_t Height = 0;
			std::string Configuration;			// "Release" / "Debug"
			bool MeshShadersAvailable = true;
			std::string MeshPathNote;			// "" or how its shaders had to be compiled (GrassRenderer)
		};

		// ---- The plan ----
		/** The default shots (for the pitch at the origin, 105 x 68 m) and setups. */
		static Plan MakeDefaultPlan();
		static JsonValue SavePlan(const Plan& plan);
		/** Reads a plan; keys that are missing keep the default's. False (and why) if it is not a plan at all. */
		static bool LoadPlan(const JsonValue& json, Plan& plan, std::string& error);

		Plan& EditPlan() { return m_Plan; }
		const Plan& GetPlan() const { return m_Plan; }

		// ---- Running ----
		/** The editor's button (or -benchmark): App starts the run when it can. */
		void RequestStart() { m_StartRequested = true; }
		bool ConsumeStartRequest() { const bool requested = m_StartRequested; m_StartRequested = false; return requested; }
		void RequestCancel() { m_CancelRequested = true; }

		/** Builds the steps from the enabled setups and the shots. False if there is nothing to run. */
		bool Start(const Context& context);
		bool IsRunning() const { return m_Running; }
		bool WasCancelRequested() const { return m_CancelRequested; }

		/** The step running now; check IsRunning first. */
		const Setup& GetCurrentSetup() const { return m_Plan.Setups[m_Steps[m_StepIndex].SetupIndex]; }
		const Shot& GetCurrentShot() const { return m_Plan.Shots[m_Steps[m_StepIndex].ShotIndex]; }
		/** True on the first frame of a step: App applies its setup. */
		bool IsStepStarting() const { return m_FrameInStep == 0; }
		bool IsMeasuring() const { return m_FrameInStep >= m_Plan.WarmupFrames; }
		int GetStepIndex() const { return m_StepIndex; }
		int GetStepCount() const { return (int)m_Steps.size(); }
		/** 0..1 of the whole run. */
		float GetProgress() const;

		/** The step cannot run (no mesh shaders): it is recorded as skipped and the run moves on. */
		void SkipCurrentStep();

		/**
		 * This frame's numbers. They are kept only while the step is measuring. The GPU times arrive two
		 * frames late; WarmupFrames is at least 2, so they always belong to a frame of the same step.
		 */
		void AddSample(const Sample& sample);

		/** After the frame: counts it, and moves to the next step when this one has its frames. */
		void EndFrame();

		/** Stops early; the steps finished so far stay in the results. */
		void Cancel();

		// ---- Results ----
		const std::vector<StepResult>& GetResults() const { return m_Results; }
		bool WasCancelled() const { return m_Cancelled; }
		/** True once after a run ended (finished or cancelled): App restores the editor's settings and writes the files. */
		bool ConsumeFinished() { const bool finished = m_JustFinished; m_JustFinished = false; return finished; }

		/**
		 * Writes summary.csv (one row per step), frames.csv (every measured frame) and report.txt (what it
		 * ran on, and a table) into a new folder under parent named after the time. Returns that folder,
		 * or an empty path on failure.
		 */
		std::filesystem::path WriteFiles(const std::filesystem::path& parent, const std::string& timestamp) const;

		/** Where the last run's files went (App sets it after WriteFiles), for the editor's Open button. */
		void SetLastFolder(const std::filesystem::path& folder) { m_LastFolder = folder; }
		const std::filesystem::path& GetLastFolder() const { return m_LastFolder; }

		/** The same as report.txt (for the log and for tests). */
		std::string MakeReport() const;

		/** Statistics of one list of frame times: exposed for the tests. */
		static void Summarise(std::vector<float> values, float& average, float& median, float& p95, float& minimum, float& maximum);

	private:
		struct Step
		{
			int SetupIndex = 0;
			int ShotIndex = 0;
		};

		void FinishStep();
		void EndRun();

		Plan m_Plan = MakeDefaultPlan();
		Context m_Context;
		std::vector<Step> m_Steps;
		int m_StepIndex = 0;
		int m_FrameInStep = 0;
		bool m_Running = false;
		bool m_StartRequested = false;
		bool m_CancelRequested = false;
		bool m_Cancelled = false;
		bool m_JustFinished = false;

		std::vector<Sample> m_StepSamples;					// the step being measured
		std::vector<std::vector<Sample>> m_AllSamples;		// per finished step (frames.csv)
		std::vector<StepResult> m_Results;
		std::filesystem::path m_LastFolder;
	};
}
