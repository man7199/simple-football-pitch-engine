#pragma once

// Small helpers for filling in D3D12 structures. Microsoft's samples use a header called d3dx12.h for
// this; these few functions cover what the engine needs and show exactly what is being set.

#include <d3d12.h>
#include <wrl/client.h>

namespace ge
{
	using Microsoft::WRL::ComPtr;

	namespace gpu
	{
		/** Where a resource lives: DEFAULT = GPU memory, UPLOAD = CPU writes / GPU reads, READBACK = GPU writes / CPU reads. */
		inline D3D12_HEAP_PROPERTIES HeapProperties(D3D12_HEAP_TYPE type)
		{
			D3D12_HEAP_PROPERTIES properties = {};
			properties.Type = type;
			properties.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
			properties.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;
			properties.CreationNodeMask = 1;
			properties.VisibleNodeMask = 1;
			return properties;
		}

		inline D3D12_RESOURCE_DESC BufferDesc(UINT64 sizeInBytes, D3D12_RESOURCE_FLAGS flags = D3D12_RESOURCE_FLAG_NONE)
		{
			D3D12_RESOURCE_DESC desc = {};
			desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
			desc.Alignment = 0;
			desc.Width = sizeInBytes;
			desc.Height = 1;
			desc.DepthOrArraySize = 1;
			desc.MipLevels = 1;
			desc.Format = DXGI_FORMAT_UNKNOWN;
			desc.SampleDesc.Count = 1;
			desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;	// buffers are always row major
			desc.Flags = flags;
			return desc;
		}

		inline D3D12_RESOURCE_DESC Texture2DDesc(DXGI_FORMAT format, UINT64 width, UINT height, D3D12_RESOURCE_FLAGS flags = D3D12_RESOURCE_FLAG_NONE, UINT16 mipLevels = 1)
		{
			D3D12_RESOURCE_DESC desc = {};
			desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
			desc.Width = width;
			desc.Height = height;
			desc.DepthOrArraySize = 1;
			desc.MipLevels = mipLevels;
			desc.Format = format;
			desc.SampleDesc.Count = 1;
			desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;		// let the driver pick the fastest layout
			desc.Flags = flags;
			return desc;
		}

		/**
		 * A resource has to be in the right "state" for how it is used next (render target, shader read,
		 * copy destination, ...). The barrier tells the GPU to finish the old use and get the memory
		 * ready for the new one.
		 */
		inline D3D12_RESOURCE_BARRIER TransitionBarrier(ID3D12Resource* resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after)
		{
			D3D12_RESOURCE_BARRIER barrier = {};
			barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
			barrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
			barrier.Transition.pResource = resource;
			barrier.Transition.StateBefore = before;
			barrier.Transition.StateAfter = after;
			barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
			return barrier;
		}

		/**
		 * Two passes that both write the same UAV (or one writes, the next reads it as a UAV) need this
		 * in between, or the second may start before the first has finished writing.
		 */
		inline D3D12_RESOURCE_BARRIER UavBarrier(ID3D12Resource* resource)
		{
			D3D12_RESOURCE_BARRIER barrier = {};
			barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
			barrier.UAV.pResource = resource;
			return barrier;
		}

		/**
		 * Pipeline state defaults. Every enum in these structs has to hold a valid value, even for
		 * features that are switched off (stencil, blending): zero is not a valid blend or stencil op.
		 */
		inline D3D12_BLEND_DESC OpaqueBlendDesc()
		{
			D3D12_BLEND_DESC desc = {};
			for (D3D12_RENDER_TARGET_BLEND_DESC& target : desc.RenderTarget)
			{
				target.BlendEnable = FALSE;
				target.LogicOpEnable = FALSE;
				target.SrcBlend = D3D12_BLEND_ONE;
				target.DestBlend = D3D12_BLEND_ZERO;
				target.BlendOp = D3D12_BLEND_OP_ADD;
				target.SrcBlendAlpha = D3D12_BLEND_ONE;
				target.DestBlendAlpha = D3D12_BLEND_ZERO;
				target.BlendOpAlpha = D3D12_BLEND_OP_ADD;
				target.LogicOp = D3D12_LOGIC_OP_NOOP;
				target.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
			}
			return desc;
		}

		inline D3D12_RASTERIZER_DESC RasterizerDesc(D3D12_CULL_MODE cullMode)
		{
			D3D12_RASTERIZER_DESC desc = {};
			desc.FillMode = D3D12_FILL_MODE_SOLID;
			desc.CullMode = cullMode;
			desc.FrontCounterClockwise = FALSE;
			desc.DepthClipEnable = TRUE;
			desc.ConservativeRaster = D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF;
			return desc;
		}

		/**
		 * For drawing into the shadow map (reversed Z, like the camera: nearer the sun = larger depth).
		 * - Slope-scaled bias: surfaces at a steep angle to the sun get pushed away from it, so the stored
		 *   depth is a little behind them and they do not shadow themselves. Negative, because "away"
		 *   is smaller depth here.
		 * - No depth clip: casters between the sun and the shadow map's near plane are flattened onto
		 *   it ("pancaking") instead of being cut off, so a tall stand still casts its full shadow.
		 * - Both faces drawn: the stands are not all closed meshes, and the grass blades are flat.
		 */
		inline D3D12_RASTERIZER_DESC ShadowRasterizerDesc()
		{
			D3D12_RASTERIZER_DESC desc = RasterizerDesc(D3D12_CULL_MODE_NONE);
			desc.DepthBias = -4;
			desc.SlopeScaledDepthBias = -1.5f;
			desc.DepthBiasClamp = 0.f;
			desc.DepthClipEnable = FALSE;
			return desc;
		}

		/** Depth test with the engine's reversed Z (GREATER = nearer). */
		inline D3D12_DEPTH_STENCIL_DESC DepthStencilDesc(bool depthTest, bool depthWrite)
		{
			D3D12_DEPTH_STENCIL_DESC desc = {};
			desc.DepthEnable = depthTest ? TRUE : FALSE;
			desc.DepthWriteMask = depthWrite ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
			desc.DepthFunc = depthTest ? D3D12_COMPARISON_FUNC_GREATER : D3D12_COMPARISON_FUNC_ALWAYS;
			desc.StencilEnable = FALSE;
			desc.StencilReadMask = (UINT8)D3D12_DEFAULT_STENCIL_READ_MASK;
			desc.StencilWriteMask = (UINT8)D3D12_DEFAULT_STENCIL_WRITE_MASK;
			const D3D12_DEPTH_STENCILOP_DESC keep = { D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP, D3D12_COMPARISON_FUNC_ALWAYS };
			desc.FrontFace = keep;
			desc.BackFace = keep;
			return desc;
		}

		inline UINT64 AlignUp(UINT64 value, UINT64 alignment)
		{
			return (value + alignment - 1) & ~(alignment - 1);
		}
	}
}
