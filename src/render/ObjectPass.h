#pragma once

#include "gpu/D3D12Helpers.h"
#include "scene/GameObject.h"

namespace ge
{
	class GpuDevice;
	class Scene;
	class UploadAllocator;
	struct ShadowCascade;

	/**
	 * Draws every active game object that has a MeshRenderer (shaders/Object.hlsl).
	 *
	 * One draw per mesh part, each with its own small constant buffer (world matrix, colour, material)
	 * written into the frame's upload memory, and one per skinned mesh (MeshRenderer::Skin: the
	 * bones and colour slots in a second buffer). That is plenty for a football match (22 players of
	 * 7 parts and a ball, about 160 draws). Instancing would be the next step for crowds.
	 *
	 * Drawn after the ground and before the grass, so the GPU can skip grass hidden behind players.
	 */
	class ObjectPass
	{
	public:
		bool Initialize(GpuDevice& device);
		void Shutdown();
		bool Reload(GpuDevice& device);

		/**
		 * highlighted: the object drawn with the selection glow (GameObject::kInvalidId for none).
		 * shadowMap: the shadow map's SRV table (ShadowPass::GetSrvTable).
		 */
		void Render(ID3D12GraphicsCommandList* commandList, UploadAllocator& upload, D3D12_GPU_VIRTUAL_ADDRESS frameConstants,
			const Scene& scene, GameObject::Id highlighted, D3D12_GPU_DESCRIPTOR_HANDLE shadowMap);

		/**
		 * Draws the casters into one shadow cascade: depth only, the parts whose bounding sphere touches
		 * the cascade's box, from the groups that are switched on. frameConstants hold the cascade's
		 * ViewProjection.
		 */
		void RenderShadow(ID3D12GraphicsCommandList* commandList, UploadAllocator& upload, D3D12_GPU_VIRTUAL_ADDRESS frameConstants,
			const Scene& scene, const ShadowCascade& cascade, bool objects, bool scenery);

		uint32_t GetDrawCount() const { return m_DrawCount; }
		/** Parts drawn into the shadow cascades this frame (all cascades together). */
		uint32_t GetShadowDrawCount() const { return m_ShadowDrawCount; }
		void ResetShadowDrawCount() { m_ShadowDrawCount = 0; }

	private:
		ComPtr<ID3D12RootSignature> m_RootSignature;
		ComPtr<ID3D12PipelineState> m_Pipeline;
		ComPtr<ID3D12PipelineState> m_ShadowPipeline;	// MainVS, no pixel shader, the shadow map's depth format
		ComPtr<ID3D12PipelineState> m_SkinnedPipeline;			// SkinnedVS (SkinnedVertex), MainPS
		ComPtr<ID3D12PipelineState> m_SkinnedShadowPipeline;
		uint32_t m_DrawCount = 0;
		uint32_t m_ShadowDrawCount = 0;
	};
}
