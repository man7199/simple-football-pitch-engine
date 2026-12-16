#pragma once

#include "render/Mesh.h"

#include <map>
#include <memory>
#include <string>

namespace ge
{
	class GpuDevice;

	/**
	 * Owns every mesh, by name, for the whole program. Game objects only point at meshes, so a hundred
	 * players share one set of buffers, and destroying an object never frees GPU memory that a frame
	 * in flight may still be drawing from.
	 *
	 * Built-in: "Sphere" (radius 1) and "Box" (half size 1); scale them with the mesh part. Shapes that
	 * cannot be scaled into each other (capsules of different proportions) are added by name, e.g. the
	 * bot's body parts in game/Prefabs.cpp.
	 *
	 * Meshes are uploaded with GpuDevice::UploadBuffer, which waits for the GPU: add them while loading.
	 */
	class MeshLibrary
	{
	public:
		static constexpr const char* kSphere = "Sphere";
		static constexpr const char* kBox = "Box";

		void Initialize(GpuDevice& device);
		void Shutdown();

		const Mesh* Add(GpuDevice& device, const std::string& name, const MeshData& data);

		/** Null if there is no mesh of that name. */
		const Mesh* Get(const std::string& name) const;

		/** The name a mesh was added under (for the inspector), or "?" */
		const char* GetName(const Mesh* mesh) const;

	private:
		std::map<std::string, std::unique_ptr<Mesh>> m_Meshes;
	};
}
