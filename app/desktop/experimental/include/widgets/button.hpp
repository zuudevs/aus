#pragma once

#include <SDL3/SDL_render.h>

namespace widgets {

class Button {
public:
	Button(SDL_FRect dest) noexcept
	 : dest_(dest) {}

private:
	SDL_Texture* texture_{nullptr};
	SDL_FRect dest_{};
};

} // namespace widgets