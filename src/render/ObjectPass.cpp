#include "render/ObjectPass.h"

#include "core/Log.h"
#include "gpu/GpuDevice.h"
#include "gpu/ShaderCompiler.h"
#include "gpu/ShaderTypes.h"
#include "render/Mesh.h"
#include "render/MeshRenderer.h"
#include "render/ShadowCascades.h"
#include "scene/Scene.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>

using namespace DirectX;

namespace ge
{
	static_assert(sizeof(shader::ObjectConstants) == 64 * 2 + 16 * 2, "ObjectConstants layout changed: check the HLSL packing");

	namespace
	{
		// Root parameter indices: the order in OBJECT_ROOT_SIGNATURE.
		constexpr UINT kRootFrame = 0;
		constexpr UINT kRootObject = 1;
		constexpr UINT kRootShadowMap = 2;

		/** A mesh part's bounding sphere in the world (centre, radius), from the mesh's box and the part's matrix. */
		void GetWorldSphere(const Mesh& mesh, FXMMATRIX world, XMFLOAT3& centre, float& radius)
		{
			const XMVECTOR boundsMin = XMLoadFloat3(&mesh.GetBoundsMin());
			const XMVECTOR boundsMax = XMLoadFloat3(&mesh.GetBoundsMax());
			const XMVECTOR localCentre = XMVectorScale(XMVectorAdd(boundsMin, boundsMax), 0.5f);
			const float localRadius = 0.5f * XMVectorGetX(XMVector3Length(XMVectorSubtract(boundsMax, boundsMin)));
			// The largest scale of the three axes keeps the sphere round the scaled mesh.
			const float scale = std::max({ XMVectorGetX(XMVector3Length(world.r[0])), XMVectorGetX(XMVector3Length(world.r[1])), XMVectorGetX(XMVector3Length(world.r[2])) });
			XMStoreFloat3(&centre, XMVector3TransformCoord(localCentre, world));
			radius = localRadius * scale;
		}
	}

	bool ObjectPass::Initialize(GpuDevice& device)
	{
		return Reload(device);
	}

	void ObjectPass::Shutdown()
	{
		m_ShadowPipeline.Reset();
		m_Pipeline.Reset();
		m_RootSignature.Reset();
	}

	bool ObjectPass::Reload(GpuDevice& device)
	{
		ID3D12Device* d3d = device.GetDevice();

		ComPtr<ID3D12RootSignature> rootSignature = CreateRootSignature(d3d, CompileRootSignature(L"RootSignatures.hlsli", L"OBJECT_ROOT_SIGNATURE"), L"Object.RootSignature");
		const ShaderBlob vertexShader = CompileShader(L"Object.hlsl", L"MainVS", L"vs_6_5");
		const ShaderBlob pixelShader = CompileShader(L"Object.hlsl", L"MainPS", L"ps_6_5");
		if (!rootSignature || !vertexShader.IsValid() || !pixelShader.IsValid())
		{
			return false;
		}

		// How the vertex buffer's bytes map to the vertex shader's inputs (MeshVertex).
		const D3D12_INPUT_ELEMENT_DESC inputLayout[] = {
			{ "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(MeshVertex, Position), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
			{ "NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(MeshVertex, Normal), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
		};

		D3D12_GRAPHICS_PIPELINE_STATE_DESC pso = {};
		pso.pRootSignature = rootSignature.Get();
		pso.VS = vertexShader.GetBytecode();
		pso.PS = pixelShader.GetBytecode();
		pso.InputLayout = { inputLayout, (UINT)std::size(inputLayout) };
		pso.BlendState = gpu::OpaqueBlendDesc();
		pso.SampleMask = 0xFFFFFFFFu;
		// Closed meshes with outward winding (MeshData::AddTriangle): the back faces are never visible.
		pso.RasterizerState = gpu::RasterizerDesc(D3D12_CULL_MODE_BACK);
		pso.DepthStencilState = gpu::DepthStencilDesc(true, true);
		pso.DSVFormat = GpuDevice::kDepthFormat;
		pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
		pso.NumRenderTargets = 1;
		pso.RTVFormats[0] = GpuDevice::kBackBufferRtvFormat;
		pso.SampleDesc.Count = GpuDevice::kMsaaSamples;

		ComPtr<ID3D12PipelineState> pipeline;
		if (FAILED(d3d->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&pipeline))))
		{
			GE_LOG("Object pipeline creation failed");
			return false;
		}
		pipeline->SetName(L"Object.Pipeline");

		// The shadow map: the same vertex shader (with the cascade's ViewProjection in the frame
		// constants), no pixel shader and no colour target, only depth.
		D3D12_GRAPHICS_PIPELINE_STATE_DESC shadowPso = pso;
		shadowPso.PS = {};
		shadowPso.RasterizerState = gpu::ShadowRasterizerDesc();
		shadowPso.NumRenderTargets = 0;
		shadowPso.RTVFormats[0] = DXGI_FORMAT_UNKNOWN;
		shadowPso.SampleDesc.Count = 1;
		ComPtr<ID3D12PipelineState> shadowPipeline;
		if (FAILED(d3d->CreateGraphicsPipelineState(&shadowPso, IID_PPV_ARGS(&shadowPipeline))))
		{
			GE_LOG("Object shadow pipeline creation failed");
			return false;
		}
		shadowPipeline->SetName(L"Object.ShadowPipeline");

		m_RootSignature = rootSignature;
		m_Pipeline = pipeline;
		m_ShadowPipeline = shadowPipeline;
		return true;
	}

	void ObjectPass::Render(ID3D12GraphicsCommandList* commandList, UploadAllocator& upload, D3D12_GPU_VIRTUAL_ADDRESS frameConstants,
		const Scene& scene, GameObject::Id highlighted, D3D12_GPU_DESCRIPTOR_HANDLE shadowMap)
	{
		m_DrawCount = 0;

		commandList->SetGraphicsRootSignature(m_RootSignature.Get());
		commandList->SetPipelineState(m_Pipeline.Get());
		commandList->SetGraphicsRootConstantBufferView(kRootFrame, frameConstants);
		commandList->SetGraphicsRootDescriptorTable(kRootShadowMap, shadowMap);
		commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

		for (const std::unique_ptr<GameObject>& object : scene.GetObjects())
		{
			const MeshRenderer* renderer = object->GetComponent<MeshRenderer>();
			if (!object->IsActive() || renderer == nullptr || !renderer->Visible)
			{
				continue;
			}

			const XMMATRIX objectWorld = object->GetTransform().GetMatrix();
			const float highlight = (object->GetId() == highlighted) ? 1.f : 0.f;

			for (const MeshPart& part : renderer->Parts)
			{
				if (part.Geometry == nullptr)
				{
					continue;
				}

				const XMMATRIX world = MeshRenderer::GetPartMatrix(part, objectWorld);
				// Normals need the inverse transpose; the translation row does not matter for directions.
				XMMATRIX linear = world;
				linear.r[3] = XMVectorSet(0.f, 0.f, 0.f, 1.f);
				const XMMATRIX normalWorld = XMMatrixTranspose(XMMatrixInverse(nullptr, linear));

				shader::ObjectConstants constants = {};
				XMStoreFloat4x4(&constants.World, world);
				XMStoreFloat4x4(&constants.NormalWorld, normalWorld);
				constants.BaseColor = { part.Color.x, part.Color.y, part.Color.z };
				constants.Material = part.Material;
				constants.Gloss = part.Gloss;
				constants.Highlight = highlight;

				commandList->SetGraphicsRootConstantBufferView(kRootObject, upload.PushConstants(constants));
				part.Geometry->Draw(commandList);
				++m_DrawCount;
			}
		}
	}

	void ObjectPass::RenderShadow(ID3D12GraphicsCommandList* commandList, UploadAllocator& upload, D3D12_GPU_VIRTUAL_ADDRESS frameConstants,
		const Scene& scene, const ShadowCascade& cascade, bool objects, bool scenery)
	{
		if (!objects && !scenery)
		{
			return;
		}

		commandList->SetGraphicsRootSignature(m_RootSignature.Get());
		commandList->SetPipelineState(m_ShadowPipeline.Get());
		commandList->SetGraphicsRootConstantBufferView(kRootFrame, frameConstants);
		commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

		for (const std::unique_ptr<GameObject>& object : scene.GetObjects())
		{
			const MeshRenderer* renderer = object->GetComponent<MeshRenderer>();
			if (!object->IsActive() || renderer == nullptr || !renderer->Visible)
			{
				continue;
			}
			const bool wanted = (renderer->Shadow == ShadowCaster::Object && objects) || (renderer->Shadow == ShadowCaster::Scenery && scenery);
			if (!wanted)
			{
				continue;
			}

			const XMMATRIX objectWorld = object->GetTransform().GetMatrix();
			for (const MeshPart& part : renderer->Parts)
			{
				if (part.Geometry == nullptr)
				{
					continue;
				}
				const XMMATRIX world = MeshRenderer::GetPartMatrix(part, objectWorld);

				// Only what can throw a shadow into this cascade: a stand far down the ENDLESS run is
				// outside the near cascades' boxes.
				XMFLOAT3 centre;
				float radius;
				GetWorldSphere(*part.Geometry, world, centre, radius);
				if (!cascade.Touches(centre, radius))
				{
					continue;
				}

				// The vertex shader only needs the world matrix.
				shader::ObjectConstants constants = {};
				XMStoreFloat4x4(&constants.World, world);
				commandList->SetGraphicsRootConstantBufferView(kRootObject, upload.PushConstants(constants));
				part.Geometry->Draw(commandList);
				++m_ShadowDrawCount;
			}
		}
	}
}
