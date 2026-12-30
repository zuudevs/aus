#pragma once

#include <SDL3/SDL_render.h>
#include <memory>
#include <vector>

namespace pools {

class TexturePool {
private:
	struct TextureDeleter {
		void operator()(SDL_Texture* tex) const noexcept {
			SDL_DestroyTexture(tex);
		}
	};

	using Texture = std::unique_ptr<SDL_Texture, TextureDeleter>;

	TexturePool() noexcept = default;
	~TexturePool() = default;

public:
	std::vector<Texture> textures_{};

	TexturePool(const TexturePool&) = delete;
	TexturePool& operator=(const TexturePool&) = delete;
	TexturePool(TexturePool&&) = delete;
	TexturePool& operator=(TexturePool&&) = delete;

	static TexturePool& instance() noexcept {
		static auto pool = TexturePool();
		return pool;
	}
};

} // namespace pools