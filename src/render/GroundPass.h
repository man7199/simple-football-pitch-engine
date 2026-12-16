#pragma once

#include "gpu/D3D12Helpers.h"

namespace ge
{
	class GpuDevice;

	/**
	 * Draws the ground: a quad over the field and a border around it, with the mowing stripes and the
	 * painted pitch lines (shaders/Ground.hlsl). No vertex buffer; the vertex shader makes the corners.
	 *
	 * Reads the frame constants (b0) and the grass constants (b1), so it always matches the grass, and
	 * the sun's shadow map (it receives shadows; it casts none: nothing is below it).
	 */
	class GroundPass
	{
	public:
		bool Initialize(GpuDevice& device);
		void Shutdown();

		/** Recompiles the shaders. Keeps the old pipeline if compiling fails. */
		bool Reload(GpuDevice& device);

		void Render(ID3D12GraphicsCommandList* commandList, D3D12_GPU_VIRTUAL_ADDRESS frameConstants, D3D12_GPU_VIRTUAL_ADDRESS grassConstants,
			D3D12_GPU_DESCRIPTOR_HANDLE shadowMap);

	private:
		ComPtr<ID3D12RootSignature> m_RootSignature;
		ComPtr<ID3D12PipelineState> m_Pipeline;
	};
}
