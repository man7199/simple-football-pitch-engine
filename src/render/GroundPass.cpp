#include "render/GroundPass.h"

#include "core/Log.h"
#include "gpu/GpuDevice.h"
#include "gpu/ShaderCompiler.h"

namespace ge
{
	bool GroundPass::Initialize(GpuDevice& device)
	{
		return Reload(device);
	}

	void GroundPass::Shutdown()
	{
		m_Pipeline.Reset();
		m_RootSignature.Reset();
	}

	bool GroundPass::Reload(GpuDevice& device)
	{
		ID3D12Device* d3d = device.GetDevice();

		// The root signature is written in HLSL (GROUND_ROOT_SIGNATURE in RootSignatures.hlsli) and compiled by DXC.
		ComPtr<ID3D12RootSignature> rootSignature = CreateRootSignature(d3d, CompileRootSignature(L"RootSignatures.hlsli", L"GROUND_ROOT_SIGNATURE"), L"Ground.RootSignature");
		const ShaderBlob vertexShader = CompileShader(L"Ground.hlsl", L"MainVS", L"vs_6_5");
		const ShaderBlob pixelShader = CompileShader(L"Ground.hlsl", L"MainPS", L"ps_6_5");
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
		// Reversed Z: nearer surfaces have larger depth, so the test is GREATER.
		pso.DepthStencilState = gpu::DepthStencilDesc(true, true);
		pso.DSVFormat = GpuDevice::kDepthFormat;

		pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
		pso.NumRenderTargets = 1;
		pso.RTVFormats[0] = GpuDevice::kBackBufferRtvFormat;
		pso.SampleDesc.Count = GpuDevice::kMsaaSamples;

		ComPtr<ID3D12PipelineState> pipeline;
		if (FAILED(d3d->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&pipeline))))
		{
			GE_LOG("Ground pipeline creation failed");
			return false;
		}
		pipeline->SetName(L"Ground.Pipeline");

		m_RootSignature = rootSignature;
		m_Pipeline = pipeline;
		return true;
	}

	void GroundPass::Render(ID3D12GraphicsCommandList* commandList, D3D12_GPU_VIRTUAL_ADDRESS frameConstants, D3D12_GPU_VIRTUAL_ADDRESS grassConstants,
		D3D12_GPU_DESCRIPTOR_HANDLE shadowMap)
	{
		commandList->SetGraphicsRootSignature(m_RootSignature.Get());
		commandList->SetPipelineState(m_Pipeline.Get());
		commandList->SetGraphicsRootConstantBufferView(0, frameConstants);
		commandList->SetGraphicsRootConstantBufferView(1, grassConstants);
		commandList->SetGraphicsRootDescriptorTable(2, shadowMap);	// GROUND_ROOT_SIGNATURE: the shadow map table
		commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
		commandList->DrawInstanced(6, 1, 0, 0);
	}
}
