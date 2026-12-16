#include "render/TrianglePass.h"

#include "core/Log.h"
#include "gpu/GpuDevice.h"
#include "gpu/ShaderCompiler.h"

namespace ge
{
	namespace
	{
		/** Must match cbuffer TriangleConstants in Triangle.hlsl, including the 16-byte packing. */
		struct TriangleConstants
		{
			float Time;
			float AspectRatio;	// width / height, so the triangle is not stretched
			float Padding[2];
		};
	}

	bool TrianglePass::Initialize(GpuDevice& device)
	{
		ID3D12Device* d3d = device.GetDevice();

		// ---- 1. Root signature ----
		// One root parameter: a constant buffer view at register b0, read by the vertex shader.
		D3D12_ROOT_PARAMETER parameter = {};
		parameter.ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
		parameter.Descriptor.ShaderRegister = 0;
		parameter.Descriptor.RegisterSpace = 0;
		parameter.ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;

		D3D12_ROOT_SIGNATURE_DESC rootDesc = {};
		rootDesc.NumParameters = 1;
		rootDesc.pParameters = &parameter;
		rootDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;	// no input assembler: the shader makes its own vertices

		ComPtr<ID3DBlob> serialized;
		ComPtr<ID3DBlob> errors;
		if (FAILED(D3D12SerializeRootSignature(&rootDesc, D3D_ROOT_SIGNATURE_VERSION_1, &serialized, &errors)))
		{
			GE_LOG("Root signature error: %s", errors ? static_cast<const char*>(errors->GetBufferPointer()) : "?");
			return false;
		}
		GE_CHECK_HR(d3d->CreateRootSignature(0, serialized->GetBufferPointer(), serialized->GetBufferSize(), IID_PPV_ARGS(&m_RootSignature)));
		m_RootSignature->SetName(L"TrianglePass.RootSignature");

		// ---- 2. Shaders and pipeline state ----
		ComPtr<ID3DBlob> vertexShader = CompileShader(L"Triangle.hlsl", "MainVS", "vs_5_1");
		ComPtr<ID3DBlob> pixelShader = CompileShader(L"Triangle.hlsl", "MainPS", "ps_5_1");
		if (!vertexShader || !pixelShader)
		{
			return false;
		}

		D3D12_GRAPHICS_PIPELINE_STATE_DESC pso = {};
		pso.pRootSignature = m_RootSignature.Get();
		pso.VS = { vertexShader->GetBufferPointer(), vertexShader->GetBufferSize() };
		pso.PS = { pixelShader->GetBufferPointer(), pixelShader->GetBufferSize() };

		// Blending off: the pixel shader's colour replaces what is there.
		pso.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
		pso.SampleMask = 0xFFFFFFFFu;	// all samples

		pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
		pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;	// draw both sides
		pso.RasterizerState.DepthClipEnable = TRUE;

		// The triangle ignores depth (it is drawn on top). Real 3D passes use DepthEnable = TRUE with
		// D3D12_COMPARISON_FUNC_GREATER, because the engine uses reversed Z.
		pso.DepthStencilState.DepthEnable = FALSE;
		pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
		pso.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_ALWAYS;
		pso.DSVFormat = GpuDevice::kDepthFormat;

		pso.InputLayout = { nullptr, 0 };
		pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
		pso.NumRenderTargets = 1;
		pso.RTVFormats[0] = GpuDevice::kBackBufferRtvFormat;
		pso.SampleDesc.Count = 1;

		GE_CHECK_HR(d3d->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_Pipeline)));
		m_Pipeline->SetName(L"TrianglePass.Pipeline");
		return true;
	}

	void TrianglePass::Shutdown()
	{
		m_Pipeline.Reset();
		m_RootSignature.Reset();
	}

	void TrianglePass::Render(GpuDevice& device, ID3D12GraphicsCommandList* commandList, float timeSeconds)
	{
		// ---- 3. Per frame ----
		TriangleConstants constants = {};
		constants.Time = timeSeconds;
		constants.AspectRatio = (float)device.GetWidth() / (float)device.GetHeight();
		const D3D12_GPU_VIRTUAL_ADDRESS constantsAddress = device.GetUploadAllocator().PushConstants(constants);

		commandList->SetGraphicsRootSignature(m_RootSignature.Get());
		commandList->SetPipelineState(m_Pipeline.Get());
		commandList->SetGraphicsRootConstantBufferView(0, constantsAddress);
		commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
		commandList->DrawInstanced(3, 1, 0, 0);
	}
}
