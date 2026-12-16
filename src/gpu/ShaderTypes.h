#pragma once

// HLSL type names for C++, so headers in shaders/ (ShaderShared.h, grass/GrassShared.h) can be
// included by both languages and the CPU and GPU always agree on the layout of a struct.

#include <DirectXMath.h>
#include <cstdint>

namespace ge::shader
{
	using uint = uint32_t;

	struct float2
	{
		float x = 0.f, y = 0.f;
	};

	struct float3
	{
		float x = 0.f, y = 0.f, z = 0.f;
	};

	struct int2
	{
		int32_t x = 0, y = 0;
	};

	struct float4
	{
		float x = 0.f, y = 0.f, z = 0.f, w = 0.f;
	};

	/** Row-major, like DirectXMath. Store with DirectX::XMStoreFloat4x4. */
	using float4x4 = DirectX::XMFLOAT4X4;

	static_assert(sizeof(float2) == 8 && sizeof(float3) == 12 && sizeof(float4) == 16 && sizeof(float4x4) == 64,
		"Shader types must have the HLSL sizes");
}

#include "ShaderShared.h"
#include "ObjectShared.h"

namespace ge::shader
{
	// A constant buffer is a whole number of 16-byte rows.
	static_assert(sizeof(FrameConstants) % 16 == 0, "FrameConstants must be a multiple of 16 bytes");
	static_assert(sizeof(FrameConstants) == 64 * 2 + 16 * 6 + 16 * 7 + 16 + 64 * SHADOW_MAX_CASCADES + 16 * SHADOW_MAX_CASCADES + 16 * 2, "FrameConstants layout changed: check the HLSL packing");
	static_assert(sizeof(SkyConstants) == 64 + 16 * 2, "SkyConstants layout changed: check the HLSL packing");
}
