#include "render/MeshLibrary.h"

#include "core/Log.h"

namespace ge
{
	void MeshLibrary::Initialize(GpuDevice& device)
	{
		// The ball is the sphere seen closest, at 11 cm: 48 x 24 segments keep its outline round.
		Add(device, kSphere, MeshBuilder::Sphere(1.f, 48, 24));
		Add(device, kBox, MeshBuilder::Box({ 1.f, 1.f, 1.f }));
	}

	void MeshLibrary::Shutdown()
	{
		m_Meshes.clear();
	}

	const Mesh* MeshLibrary::Add(GpuDevice& device, const std::string& name, const MeshData& data)
	{
		std::unique_ptr<Mesh> mesh = std::make_unique<Mesh>();
		mesh->Create(device, data, std::wstring(name.begin(), name.end()));
		const Mesh* result = mesh.get();
		if (m_Meshes.contains(name))
		{
			GE_LOG("MeshLibrary: replacing mesh '%s'", name.c_str());
		}
		m_Meshes[name] = std::move(mesh);
		return result;
	}

	const Mesh* MeshLibrary::Get(const std::string& name) const
	{
		const auto found = m_Meshes.find(name);
		return found != m_Meshes.end() ? found->second.get() : nullptr;
	}

	const char* MeshLibrary::GetName(const Mesh* mesh) const
	{
		for (const auto& [name, owned] : m_Meshes)
		{
			if (owned.get() == mesh)
			{
				return name.c_str();
			}
		}
		return "?";
	}
}
