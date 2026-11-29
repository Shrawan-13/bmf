#include "renderer_sdl.hpp"

#include <SDL3/SDL_log.h>
#include <SDL3/SDL_render.h>

namespace bmf {

Rml::CompiledGeometryHandle SdlRenderer::CompileGeometry(
    Rml::Span<const Rml::Vertex> vertices, Rml::Span<const int> indices) {
  Mesh mesh;
  mesh.vertices.reserve(vertices.size());
  for (const Rml::Vertex& v : vertices) {
    SDL_Vertex sdl_vertex;
    sdl_vertex.position = {v.position.x, v.position.y};
    sdl_vertex.color = {v.colour.red / 255.0f, v.colour.green / 255.0f,
                        v.colour.blue / 255.0f, v.colour.alpha / 255.0f};
    // RmlUi generated textures use a bottom-left origin; SDL textures use
    // top-left, so flip V.
    sdl_vertex.tex_coord = {v.tex_coord.x, 1.0f - v.tex_coord.y};
    mesh.vertices.push_back(sdl_vertex);
  }
  mesh.indices.assign(indices.begin(), indices.end());

  static bool logged = false;
  if (!logged) {
    logged = true;
    const auto& v = vertices.empty() ? Rml::Vertex{} : vertices[0];
    SDL_Log("[bmf] first geometry: %zu verts, %zu idx, color=%d,%d,%d,%d",
            vertices.size(), indices.size(), int(v.colour.red),
            int(v.colour.green), int(v.colour.blue), int(v.colour.alpha));
  }

  const Rml::CompiledGeometryHandle handle = next_geometry_++;
  meshes_[handle] = std::move(mesh);
  return handle;
}

void SdlRenderer::RenderGeometry(Rml::CompiledGeometryHandle geometry,
                                 Rml::Vector2f translation,
                                 Rml::TextureHandle texture) {
  const auto it = meshes_.find(geometry);
  if (it == meshes_.end()) return;

  static int render_calls = 0;
  if (render_calls++ < 3) {
    SDL_Log("[bmf] RenderGeometry #%d: idx=%zu texture=%llu trans=%f,%f",
            render_calls, it->second.indices.size(),
            static_cast<unsigned long long>(texture), double(translation.x),
            double(translation.y));
  }

  SDL_Texture* sdl_texture = nullptr;
  if (texture != 0) {
    const auto tex_it = textures_.find(texture);
    if (tex_it != textures_.end()) sdl_texture = tex_it->second;
  }

  const SDL_FPoint offset = {translation.x, translation.y};
  SDL_RenderGeometry(renderer_, sdl_texture, it->second.vertices.data(),
                     static_cast<int>(it->second.vertices.size()),
                     it->second.indices.data(),
                     static_cast<int>(it->second.indices.size()));
  (void)offset;  // SDL_RenderGeometry has no translation parameter; RmlUi
                 // bakes most translations into geometry already.
}

void SdlRenderer::ReleaseGeometry(Rml::CompiledGeometryHandle geometry) {
  meshes_.erase(geometry);
}

Rml::TextureHandle SdlRenderer::LoadTexture(Rml::Vector2i& texture_dimensions,
                                            const Rml::String& source) {
  (void)texture_dimensions;
  (void)source;
  return 0;
}

Rml::TextureHandle SdlRenderer::GenerateTexture(
    Rml::Span<const Rml::byte> source, Rml::Vector2i source_dimensions) {
  SDL_Texture* texture =
      SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA8888,
                        SDL_TEXTUREACCESS_STATIC, source_dimensions.x,
                        source_dimensions.y);
  if (!texture) return 0;
  SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
  SDL_UpdateTexture(texture, nullptr, source.data(),
                    static_cast<int>(sizeof(Rml::byte)) * 4 *
                        source_dimensions.x);

  const Rml::TextureHandle handle = next_texture_++;
  textures_[handle] = texture;
  return handle;
}

void SdlRenderer::ReleaseTexture(Rml::TextureHandle texture) {
  const auto it = textures_.find(texture);
  if (it == textures_.end()) return;
  SDL_DestroyTexture(it->second);
  textures_.erase(it);
}

void SdlRenderer::EnableScissorRegion(bool enable) {
  scissor_enabled_ = enable;
  if (!enable) SDL_SetRenderClipRect(renderer_, nullptr);
}

void SdlRenderer::SetScissorRegion(Rml::Rectanglei region) {
  if (!scissor_enabled_) return;
  const SDL_Rect clip = {region.Left(), region.Top(), region.Width(),
                         region.Height()};
  SDL_SetRenderClipRect(renderer_, &clip);
}

void SdlRenderer::SetTransform(const Rml::Matrix4f* transform) {
  (void)transform;
}

}  // namespace bmf
