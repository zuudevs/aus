#pragma once

namespace core {

class Renderable {
public:
	virtual void render() noexcept = 0;
};

} // namespace core