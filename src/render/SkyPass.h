#pragma once

#include "gpu/D3D12Helpers.h"

#include "render/SkySettings.h"

#include <DirectXMath.h>

namespace ge
{
	class GpuDevice;
	class UploadAllocator;

	/**
	 * Draws the sky (shaders/Sky.hlsl): a horizon-to-zenith gradient, a glow around the sun and the sun's
	 * disc. One full-screen triangle, drawn first without depth, so everything else covers it. The sun is
	 * the frame constants' SunDirection, so the disc is always where the light comes from; the look is
	 * SkySettings (the "Sun and sky" settings).
	 */
	class SkyPass
	{
	public:
		bool Initialize(GpuDevice& device);
		void Shutdown();

		/** Recompiles the shaders. Keeps the old pipeline if compiling fails. */
		bool Reload(GpuDevice& device);

		/** The look (colours, disc) comes from settings; the sun's direction from the frame constants. */
		void Render(ID3D12GraphicsCommandList* commandList, UploadAllocator& upload, D3D12_GPU_VIRTUAL_ADDRESS frameConstants, DirectX::FXMMATRIX viewProjection, const SkySettings& settings);

	private:
		ComPtr<ID3D12RootSignature> m_RootSignature;
		ComPtr<ID3D12PipelineState> m_Pipeline;
	};
}
