#pragma once

#include <RmlUi/Core/RenderInterface.h>
#include <SDL3/SDL_render.h>

#include <unordered_map>
#include <vector>

namespace bmf {

// RmlUi render interface backed by SDL3's GPU-accelerated 2D renderer.
// Used on Android, where fixed-function OpenGL is unavailable.
class SdlRenderer final : public Rml::RenderInterface {
public:
  explicit SdlRenderer(SDL_Renderer* renderer) : renderer_(renderer) {}

  Rml::CompiledGeometryHandle CompileGeometry(
      Rml::Span<const Rml::Vertex> vertices,
      Rml::Span<const int> indices) override;
  void RenderGeometry(Rml::CompiledGeometryHandle geometry,
                      Rml::Vector2f translation,
                      Rml::TextureHandle texture) override;
  void ReleaseGeometry(Rml::CompiledGeometryHandle geometry) override;

  Rml::TextureHandle LoadTexture(Rml::Vector2i& texture_dimensions,
                                 const Rml::String& source) override;
  Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte> source,
                                     Rml::Vector2i source_dimensions) override;
  void ReleaseTexture(Rml::TextureHandle texture) override;

  void EnableScissorRegion(bool enable) override;
  void SetScissorRegion(Rml::Rectanglei region) override;
  void SetTransform(const Rml::Matrix4f* transform) override;

private:
  struct Mesh {
    std::vector<SDL_Vertex> vertices;
    std::vector<int> indices;
  };

  SDL_Renderer* renderer_ = nullptr;
  Rml::CompiledGeometryHandle next_geometry_ = 1;
  Rml::TextureHandle next_texture_ = 1;
  std::unordered_map<Rml::CompiledGeometryHandle, Mesh> meshes_;
  std::unordered_map<Rml::TextureHandle, SDL_Texture*> textures_;
  bool scissor_enabled_ = false;
};

}  // namespace bmf
