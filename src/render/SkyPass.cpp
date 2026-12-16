#include "render/SkyPass.h"

#include "core/Log.h"
#include "gpu/GpuDevice.h"
#include "gpu/ShaderCompiler.h"
#include "gpu/ShaderTypes.h"
#include "gpu/UploadAllocator.h"

using namespace DirectX;

namespace ge
{
	bool SkyPass::Initialize(GpuDevice& device)
	{
		return Reload(device);
	}

	void SkyPass::Shutdown()
	{
		m_Pipeline.Reset();
		m_RootSignature.Reset();
	}

	bool SkyPass::Reload(GpuDevice& device)
	{
		ID3D12Device* d3d = device.GetDevice();

		ComPtr<ID3D12RootSignature> rootSignature = CreateRootSignature(d3d, CompileRootSignature(L"RootSignatures.hlsli", L"SKY_ROOT_SIGNATURE"), L"Sky.RootSignature");
		const ShaderBlob vertexShader = CompileShader(L"Sky.hlsl", L"MainVS", L"vs_6_5");
		const ShaderBlob pixelShader = CompileShader(L"Sky.hlsl", L"MainPS", L"ps_6_5");
		if (!rootSignature || !vertexShader.IsValid() || !pixelShader.IsValid())
		{
			return false;
		}

		D3D12_GRAPHICS_PIPELINE_STATE_DESC pso = {};
		pso.pRootSignature = rootSignature.Get();
		pso.VS = vertexShader.GetBytecode();
		pso.PS = pixelShader.GetBytecode();
		pso.BlendState = gpu::OpaqueBlendDesc();
		pso.SampleMask = 0xFFFFFFFFu;
		pso.RasterizerState = gpu::RasterizerDesc(D3D12_CULL_MODE_NONE);
		// Drawn first, behind everything: no depth test, no depth written (the depth stays "far").
		pso.DepthStencilState = gpu::DepthStencilDesc(false, false);
		pso.DSVFormat = GpuDevice::kDepthFormat;

		pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
		pso.NumRenderTargets = 1;
		pso.RTVFormats[0] = GpuDevice::kBackBufferRtvFormat;
		pso.SampleDesc.Count = GpuDevice::kMsaaSamples;

		ComPtr<ID3D12PipelineState> pipeline;
		if (FAILED(d3d->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&pipeline))))
		{
			GE_LOG("Sky pipeline creation failed");
			return false;
		}
		pipeline->SetName(L"Sky.Pipeline");

		m_RootSignature = rootSignature;
		m_Pipeline = pipeline;
		return true;
	}

	void SkyPass::Render(ID3D12GraphicsCommandList* commandList, UploadAllocator& upload, D3D12_GPU_VIRTUAL_ADDRESS frameConstants, FXMMATRIX viewProjection, const SkySettings& settings)
	{
		shader::SkyConstants constants = {};
		XMStoreFloat4x4(&constants.InvViewProjection, XMMatrixInverse(nullptr, viewProjection));
		constants.ZenithColor = { settings.ZenithColor[0], settings.ZenithColor[1], settings.ZenithColor[2] };
		constants.HorizonColor = { settings.HorizonColor[0], settings.HorizonColor[1], settings.HorizonColor[2] };
		constants.SunDiscRadius = XMConvertToRadians(settings.SunDiscRadius);
		constants.SunDiscBrightness = settings.SunDiscBrightness;

		commandList->SetGraphicsRootSignature(m_RootSignature.Get());
		commandList->SetPipelineState(m_Pipeline.Get());
		commandList->SetGraphicsRootConstantBufferView(0, frameConstants);
		commandList->SetGraphicsRootConstantBufferView(1, upload.PushConstants(constants));
		commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
		commandList->DrawInstanced(3, 1, 0, 0);
	}
}
