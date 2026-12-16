#pragma once

#include "gpu/D3D12Helpers.h"
#include "gpu/DescriptorHeap.h"
#include "gpu/ShaderTypes.h"
#include "render/ShadowCascades.h"
#include "render/ShadowSettings.h"

#include <DirectXMath.h>

namespace ge
{
	class Camera;
	class GpuDevice;

	/**
	 * The sun's cascaded shadow map: up to four square depth images in one texture array, each the
	 * scene seen from the sun with an orthographic camera.
	 *
	 * PrepareFrame fits the cascades to the camera every frame (FitShadowCascades in ShadowCascades.h:
	 * slices of the view, a sphere round each, snapped to whole texels so shadow edges do not shimmer).
	 *
	 * Each frame App records, before the scene: BeginPass, then per cascade BeginCascade and the casters
	 * (ObjectPass::RenderShadow, GrassRenderer::RecordShadow) with frame constants whose ViewProjection
	 * is the cascade's, then EndPass. The receivers get the cascades through FillFrameConstants and read
	 * the texture through GetSrvTable (Shadows.hlsli).
	 *
	 * The texture is in PIXEL_SHADER_RESOURCE state between frames and DEPTH_WRITE only while drawn.
	 */
	class ShadowPass
	{
	public:
		bool Initialize(GpuDevice& device, const ShadowSettings& settings);
		void Shutdown();

		/** Remakes the texture if the resolution changed. Waits for the GPU: call outside a frame. */
		void ApplySettings(GpuDevice& device, const ShadowSettings& settings);

		/** Fits this frame's cascades to the camera and the sun (a unit vector towards it). */
		void PrepareFrame(const Camera& camera, const DirectX::XMFLOAT3& sunDirection, const ShadowSettings& settings);

		/** Copies the cascades into the frame constants every pass reads (count 0 when shadows are off). */
		void FillFrameConstants(shader::FrameConstants& constants) const;

		bool IsActive() const { return m_Active; }
		int GetCascadeCount() const { return m_CascadeCount; }
		const ShadowCascade& GetCascade(int index) const { return m_Cascades[index]; }

		void BeginPass(ID3D12GraphicsCommandList* commandList);
		/** Clears the cascade and makes it the depth target, with a viewport over it. */
		void BeginCascade(ID3D12GraphicsCommandList* commandList, int index);
		void EndPass(ID3D12GraphicsCommandList* commandList);

		/** The shadow map's SRV (a table of one) for the receivers' root signatures. Always valid after Initialize. */
		D3D12_GPU_DESCRIPTOR_HANDLE GetSrvTable() const { return m_Srv.Gpu; }

		/** How far behind a cascade (towards the sun) casters are still drawn, cm: a stand's height and more. */
		static constexpr float kCasterReach = 6000.f;

	private:
		void CreateTexture(GpuDevice& device, int resolution);

		ComPtr<ID3D12Resource> m_Texture;	// R32_TYPELESS array, SHADOW_MAX_CASCADES slices
		DescriptorHandle m_Dsvs[SHADOW_MAX_CASCADES];
		DescriptorHandle m_Srv;
		int m_Resolution = 0;

		ShadowCascade m_Cascades[SHADOW_MAX_CASCADES];
		int m_CascadeCount = 0;
		bool m_Active = false;
		float m_Distance = 0.f;
		float m_FadeStart = 0.f;
		float m_Softness = 0.f;
		float m_NormalBias = 0.f;
		float m_GrassFade = 1.f;
	};
}
