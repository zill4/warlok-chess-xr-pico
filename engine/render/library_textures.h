#pragma once

// The texture files a library material binds, for asking for them ahead of the material's first draw
// (docs/XR_PORT_AUDIT.md E8). Defined beside Renderer::get_library_set in renderer.cpp, from the same choice it makes,
// so the two can't drift: what this lists is what that function loads.

#include "render/material_library.h"

#include <string>
#include <vector>

namespace warlok::render {

struct LibTextureRef {
    std::string path;   // cooked path, as TextureManager::load takes it
    bool srgb = true;
};

void library_material_textures(const MaterialDef& m, std::vector<LibTextureRef>& out);

} // namespace warlok::render
