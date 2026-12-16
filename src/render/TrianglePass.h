#pragma once

#include "gpu/D3D12Helpers.h"

namespace ge
{
	class GpuDevice;

	/**
	 * EXAMPLE PASS: a spinning triangle. Delete it once the ground pass works.
	 *
	 * It is here to show the pattern every draw in the engine follows:
	 *   1. Root signature: the list of inputs the shaders take (here one constant buffer at register b0).
	 *   2. Pipeline state object (PSO): the compiled shaders plus all fixed settings (blending, depth
	 *      test, render target format, ...). Created once, at load time, because creating it is slow.
	 *   3. Each frame: write the constants, bind root signature + PSO + constants, draw.
	 *
	 * The triangle has no vertex buffer: the vertex shader makes the three corners from SV_VertexID.
	 */
	class TrianglePass
	{
	public:
		bool Initialize(GpuDevice& device);
		void Shutdown();
		void Render(GpuDevice& device, ID3D12GraphicsCommandList* commandList, float timeSeconds);

	private:
		ComPtr<ID3D12RootSignature> m_RootSignature;
		ComPtr<ID3D12PipelineState> m_Pipeline;
	};
}
