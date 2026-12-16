#pragma once

#include "gpu/D3D12Helpers.h"

#include <DirectXMath.h>
#include <cstdint>
#include <string>
#include <vector>

namespace ge
{
	class GpuDevice;

	/** One corner of a triangle mesh. Matches the input layout in ObjectPass. */
	struct MeshVertex
	{
		DirectX::XMFLOAT3 Position;	// cm, object space
		DirectX::XMFLOAT3 Normal;	// unit length, pointing out of the surface
	};

	/**
	 * A mesh on the CPU, before it is uploaded: vertices and triangle indices.
	 *
	 * Winding: D3D12 treats a triangle as facing the camera when its corners appear clockwise on screen
	 * (FrontCounterClockwise = FALSE). In this engine's left-handed world that holds exactly when
	 * cross(b - a, c - a) points out of the surface. AddTriangle checks that against the vertex normals
	 * and swaps two corners if needed, so the builders below cannot get the winding wrong and back-face
	 * culling is safe.
	 */
	struct MeshData
	{
		std::vector<MeshVertex> Vertices;
		std::vector<uint32_t> Indices;

		uint32_t AddVertex(const DirectX::XMFLOAT3& position, const DirectX::XMFLOAT3& normal);

		/** Adds the triangle with outward winding; skips triangles with no area (the poles of a sphere). */
		void AddTriangle(uint32_t a, uint32_t b, uint32_t c);

		/**
		 * Adds another mesh moved by offset. Merging many small pieces (thousands of seats) into one mesh
		 * means one draw call for all of them instead of thousands.
		 */
		void Append(const MeshData& other, const DirectX::XMFLOAT3& offset);

		/** Adds a box with the given centre and half size. */
		void AppendBox(const DirectX::XMFLOAT3& centre, const DirectX::XMFLOAT3& halfExtents);
	};

	/** Procedural shapes. All are centred on the origin. */
	namespace MeshBuilder
	{
		/** slices around the Z axis, stacks from pole to pole. */
		MeshData Sphere(float radius, uint32_t slices, uint32_t stacks);

		/** Along Z. height is the total length, both rounded ends included (so height >= 2 * radius). */
		MeshData Capsule(float radius, float height, uint32_t slices, uint32_t stacksPerCap);

		/** halfExtents: half the size along each axis. Flat-shaded (4 vertices per face). */
		MeshData Box(const DirectX::XMFLOAT3& halfExtents);
	}

	/**
	 * A mesh in GPU memory: a vertex buffer and a 32-bit index buffer, uploaded once and never changed.
	 */
	class Mesh
	{
	public:
		void Create(GpuDevice& device, const MeshData& data, const std::wstring& debugName);

		/** Binds the buffers and draws all triangles. The pipeline and constants must be set already. */
		void Draw(ID3D12GraphicsCommandList* commandList) const;

		/** Radius of a sphere around the origin that contains the whole mesh (for culling and framing). */
		float GetBoundingRadius() const { return m_BoundingRadius; }

		/** The smallest box, in the mesh's own space, that contains it (for picking). */
		const DirectX::XMFLOAT3& GetBoundsMin() const { return m_BoundsMin; }
		const DirectX::XMFLOAT3& GetBoundsMax() const { return m_BoundsMax; }
		uint32_t GetTriangleCount() const { return m_IndexCount / 3; }

	private:
		ComPtr<ID3D12Resource> m_VertexBuffer;
		ComPtr<ID3D12Resource> m_IndexBuffer;
		D3D12_VERTEX_BUFFER_VIEW m_VertexView = {};
		D3D12_INDEX_BUFFER_VIEW m_IndexView = {};
		uint32_t m_IndexCount = 0;
		float m_BoundingRadius = 0.f;
		DirectX::XMFLOAT3 m_BoundsMin = { 0.f, 0.f, 0.f };
		DirectX::XMFLOAT3 m_BoundsMax = { 0.f, 0.f, 0.f };
	};
}
