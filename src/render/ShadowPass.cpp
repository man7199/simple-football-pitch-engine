#include "render/ShadowPass.h"

#include "core/Log.h"
#include "gpu/GpuDevice.h"
#include "render/Camera.h"

#include <algorithm>

using namespace DirectX;

namespace ge
{
	bool ShadowPass::Initialize(GpuDevice& device, const ShadowSettings& settings)
	{
		// Slots that live as long as the program; CreateTexture rewrites the views in them.
		for (DescriptorHandle& dsv : m_Dsvs)
		{
			dsv = device.GetDsvHeap().Allocate();
		}
		m_Srv = device.GetShaderHeap().Allocate();
		CreateTexture(device, settings.Resolution);
		return m_Texture != nullptr;
	}

	void ShadowPass::Shutdown()
	{
		m_Texture.Reset();
	}

	void ShadowPass::ApplySettings(GpuDevice& device, const ShadowSettings& settings)
	{
		if (settings.Resolution != m_Resolution)
		{
			// Frames in flight may still be drawing into or reading the old texture.
			device.WaitForIdle();
			CreateTexture(device, settings.Resolution);
		}
	}

	void ShadowPass::CreateTexture(GpuDevice& device, int resolution)
	{
		ID3D12Device* d3d = device.GetDevice();
		m_Texture.Reset();
		m_Resolution = resolution;

		// Typeless, so it can be a depth target (D32_FLOAT) and a texture to sample (R32_FLOAT).
		D3D12_RESOURCE_DESC desc = gpu::Texture2DDesc(DXGI_FORMAT_R32_TYPELESS, (UINT64)resolution, (UINT)resolution, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
		desc.DepthOrArraySize = SHADOW_MAX_CASCADES;
		D3D12_CLEAR_VALUE clear = {};
		clear.Format = GpuDevice::kDepthFormat;
		clear.DepthStencil.Depth = 0.f;	// reversed Z: 0 is as far from the sun as the cascade goes
		const D3D12_HEAP_PROPERTIES heap = gpu::HeapProperties(D3D12_HEAP_TYPE_DEFAULT);
		if (FAILED(d3d->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &clear, IID_PPV_ARGS(&m_Texture))))
		{
			GE_LOG("Shadow map (%d x %d x %d) could not be created", resolution, resolution, SHADOW_MAX_CASCADES);
			m_Texture.Reset();
			return;
		}
		m_Texture->SetName(L"ShadowMap");

		for (UINT slice = 0; slice < SHADOW_MAX_CASCADES; ++slice)
		{
			D3D12_DEPTH_STENCIL_VIEW_DESC dsv = {};
			dsv.Format = GpuDevice::kDepthFormat;
			dsv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DARRAY;
			dsv.Texture2DArray.MipSlice = 0;
			dsv.Texture2DArray.FirstArraySlice = slice;
			dsv.Texture2DArray.ArraySize = 1;
			d3d->CreateDepthStencilView(m_Texture.Get(), &dsv, m_Dsvs[slice].Cpu);
		}

		D3D12_SHADER_RESOURCE_VIEW_DESC srv = {};
		srv.Format = DXGI_FORMAT_R32_FLOAT;
		srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
		srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		srv.Texture2DArray.MostDetailedMip = 0;
		srv.Texture2DArray.MipLevels = 1;
		srv.Texture2DArray.FirstArraySlice = 0;
		srv.Texture2DArray.ArraySize = SHADOW_MAX_CASCADES;
		d3d->CreateShaderResourceView(m_Texture.Get(), &srv, m_Srv.Cpu);

		GE_LOG("Shadow map: %d x %d, %d cascades (%.0f MB)", resolution, resolution, SHADOW_MAX_CASCADES,
			(double)resolution * resolution * 4.0 * SHADOW_MAX_CASCADES / (1024.0 * 1024.0));
	}

	void ShadowPass::PrepareFrame(const Camera& camera, const XMFLOAT3& sunDirection, const ShadowSettings& settings)
	{
		m_Active = settings.Enabled && m_Texture != nullptr && sunDirection.z > 0.01f;
		m_CascadeCount = m_Active ? std::clamp(settings.CascadeCount, 1, (int)SHADOW_MAX_CASCADES) : 0;
		if (!m_Active)
		{
			return;
		}

		m_Distance = std::min(settings.Distance, camera.GetFarZ());
		m_FadeStart = m_Distance * (1.f - settings.FadeFraction);
		m_Softness = settings.Softness;
		m_NormalBias = settings.NormalBias;
		// Without grass in the shadow map there is nothing to fade: a huge distance turns the bias off.
		m_GrassFade = settings.GrassCasts ? settings.GrassShadowFade : 1.0e9f;

		ShadowFitInput input;
		XMStoreFloat4x4(&input.CameraView, camera.GetView());
		input.VerticalFov = camera.GetVerticalFov();
		input.AspectRatio = camera.GetAspectRatio();
		input.NearZ = camera.GetNearZ();
		input.Distance = m_Distance;
		input.SunDirection = sunDirection;
		input.CascadeCount = m_CascadeCount;
		input.Resolution = m_Resolution;
		input.SplitBlend = settings.SplitBlend;
		input.CasterReach = kCasterReach;
		FitShadowCascades(input, m_Cascades);
	}

	void ShadowPass::FillFrameConstants(shader::FrameConstants& constants) const
	{
		constants.ShadowCascadeCount = m_Active ? (uint32_t)m_CascadeCount : 0u;
		if (!m_Active)
		{
			return;
		}
		for (int i = 0; i < m_CascadeCount; ++i)
		{
			constants.ShadowViewProjection[i] = m_Cascades[i].ViewProjection;
			constants.ShadowCascadeParams[i] = { m_Cascades[i].TexelSize, 0.f, 0.f, 0.f };
		}
		constants.ShadowSoftness = m_Softness;
		constants.ShadowNormalBias = m_NormalBias;
		constants.ShadowInvResolution = 1.f / (float)std::max(m_Resolution, 1);
		constants.ShadowFadeStart = m_FadeStart;
		constants.ShadowDistance = m_Distance;
		constants.ShadowGrassFade = m_GrassFade;
	}

	void ShadowPass::BeginPass(ID3D12GraphicsCommandList* commandList)
	{
		const D3D12_RESOURCE_BARRIER toDepth = gpu::TransitionBarrier(m_Texture.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_DEPTH_WRITE);
		commandList->ResourceBarrier(1, &toDepth);
	}

	void ShadowPass::BeginCascade(ID3D12GraphicsCommandList* commandList, int index)
	{
		const D3D12_CPU_DESCRIPTOR_HANDLE dsv = m_Dsvs[index].Cpu;
		commandList->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 0.f, 0, 0, nullptr);
		commandList->OMSetRenderTargets(0, nullptr, FALSE, &dsv);
		const D3D12_VIEWPORT viewport = { 0.f, 0.f, (float)m_Resolution, (float)m_Resolution, 0.f, 1.f };
		const D3D12_RECT scissor = { 0, 0, (LONG)m_Resolution, (LONG)m_Resolution };
		commandList->RSSetViewports(1, &viewport);
		commandList->RSSetScissorRects(1, &scissor);
	}

	void ShadowPass::EndPass(ID3D12GraphicsCommandList* commandList)
	{
		const D3D12_RESOURCE_BARRIER toRead = gpu::TransitionBarrier(m_Texture.Get(), D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
		commandList->ResourceBarrier(1, &toRead);
	}
}
