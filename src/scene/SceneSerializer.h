#pragma once

#include "core/Json.h"
#include "scene/Component.h"

#include <string>

namespace ge
{
	class Scene;

	/**
	 * Scene files (JSON):
	 *
	 *   {
	 *     "version": 1,
	 *     "objects": [
	 *       { "id": 1, "name": "Football", "active": true,
	 *         "transform": { "position": [0, 0, 11], "yaw": 0, "pitch": 0, "roll": 0, "scale": [1, 1, 1] },
	 *         "components": [ { "type": "Ball", "radius": 11, ... }, { "type": "Mesh Renderer", ... } ] },
	 *       ...
	 *     ]
	 *   }
	 *
	 * Object ids are kept, because components refer to other objects by id (the Game Manager's slots).
	 */
	namespace SceneSerializer
	{
		constexpr int kVersion = 1;

		JsonValue Save(const Scene& scene, const SerializationContext& context);

		/**
		 * Replaces the scene's contents with the file's. Unknown component types are skipped with a log
		 * line. Returns false (scene unchanged) if the JSON is not a scene.
		 */
		bool Load(const JsonValue& json, Scene& scene, const SerializationContext& context, std::string& error);
	}
}
