#include "renderer.hpp"

#include <SDL3/SDL_opengl.h>

#include <cstddef>

namespace bmf {
namespace {

// RmlUi vertices are interleaved as x, y, u, v, r, g, b, a (all floats).
constexpr int kStride = 8 * static_cast<int>(sizeof(float));

std::vector<float> Interleave(Rml::Span<const Rml::Vertex> vertices) {
  std::vector<float> out(static_cast<size_t>(vertices.size()) * 8);
  for (size_t i = 0; i < vertices.size(); ++i) {
    const Rml::Vertex& v = vertices[i];
    float* p = &out[i * 8];
    p[0] = v.position.x;
    p[1] = v.position.y;
    p[2] = v.tex_coord.x;
    p[3] = v.tex_coord.y;
    p[4] = v.colour.red / 255.0f;
    p[5] = v.colour.green / 255.0f;
    p[6] = v.colour.blue / 255.0f;
    p[7] = v.colour.alpha / 255.0f;
  }
  return out;
}

void BindArrays(const float* vertices) {
  glVertexPointer(2, GL_FLOAT, kStride, vertices);
  glClientActiveTexture(GL_TEXTURE0);
  glTexCoordPointer(2, GL_FLOAT, kStride, vertices + 2);
  glColorPointer(4, GL_FLOAT, kStride, vertices + 4);
  glEnableClientState(GL_VERTEX_ARRAY);
  glEnableClientState(GL_TEXTURE_COORD_ARRAY);
  glEnableClientState(GL_COLOR_ARRAY);
}

}  // namespace

bool GlRenderer::Initialise() {
  glDisable(GL_DEPTH_TEST);
  glEnable(GL_BLEND);
  // RmlUi emits premultiplied-alpha geometry.
  glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
  glEnable(GL_TEXTURE_2D);
  return glGetError() == GL_NO_ERROR;
}

void GlRenderer::Shutdown() {
  meshes_.clear();
  for (auto& entry : textures_) glDeleteTextures(1, &entry.second);
  textures_.clear();
}

Rml::CompiledGeometryHandle GlRenderer::CompileGeometry(
    Rml::Span<const Rml::Vertex> vertices, Rml::Span<const int> indices) {
  const Rml::CompiledGeometryHandle handle = next_geometry_++;
  meshes_[handle] = Mesh{Interleave(vertices),
                         std::vector<int>(indices.begin(), indices.end())};
  return handle;
}

void GlRenderer::DrawMesh(const Mesh& mesh, Rml::Vector2f translation,
                          Rml::TextureHandle texture) {
  if (texture != 0) {
    const auto it = textures_.find(texture);
    glBindTexture(GL_TEXTURE_2D, it == textures_.end() ? 0 : it->second);
  } else {
    glBindTexture(GL_TEXTURE_2D, 0);
  }

  glPushMatrix();
  glTranslatef(translation.x, translation.y, 0.0f);
  BindArrays(mesh.vertices.data());
  glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(mesh.indices.size()),
                 GL_UNSIGNED_INT, mesh.indices.data());
  glPopMatrix();
}

void GlRenderer::RenderGeometry(Rml::CompiledGeometryHandle geometry,
                                Rml::Vector2f translation,
                                Rml::TextureHandle texture) {
  const auto it = meshes_.find(geometry);
  if (it != meshes_.end()) DrawMesh(it->second, translation, texture);
}

void GlRenderer::ReleaseGeometry(Rml::CompiledGeometryHandle geometry) {
  meshes_.erase(geometry);
}

Rml::TextureHandle GlRenderer::LoadTexture(Rml::Vector2i& texture_dimensions,
                                           const Rml::String& source) {
  // Image decoding is a roadmap item; the spike only uses generated textures
  // (font atlas + decorators). Returning zero tells RmlUi to skip the image.
  (void)texture_dimensions;
  (void)source;
  return 0;
}

Rml::TextureHandle GlRenderer::GenerateTexture(
    Rml::Span<const Rml::byte> source, Rml::Vector2i source_dimensions) {
  unsigned texture = 0;
  glGenTextures(1, &texture);
  glBindTexture(GL_TEXTURE_2D, texture);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, source_dimensions.x,
               source_dimensions.y, 0, GL_RGBA, GL_UNSIGNED_BYTE,
               source.data());
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

  const Rml::TextureHandle handle = next_texture_++;
  textures_[handle] = texture;
  return handle;
}

void GlRenderer::ReleaseTexture(Rml::TextureHandle texture) {
  const auto it = textures_.find(texture);
  if (it == textures_.end()) return;
  glDeleteTextures(1, &it->second);
  textures_.erase(it);
}

void GlRenderer::EnableScissorRegion(bool enable) {
  if (enable)
    glEnable(GL_SCISSOR_TEST);
  else
    glDisable(GL_SCISSOR_TEST);
}

void GlRenderer::SetScissorRegion(Rml::Rectanglei region) {
  glScissor(region.Left(), region.Top(), region.Width(), region.Height());
}

void GlRenderer::SetTransform(const Rml::Matrix4f* transform) {
  (void)transform;  // CSS transforms are a roadmap item.
}

}  // namespace bmf
