// M1 census (read-only, DESIGN.md §9): what the game's vertex shaders leave for the ellipsoid
// patch, and whether skinned draws can be traced back to their geometry and actor.
#pragma once
#include <cstdint>
#include <string>

struct IDirect3DVertexShader9;

namespace phys::census {

// d3d9hook listener callbacks
void OnShaderCreated(IDirect3DVertexShader9* shader, const uint32_t* tokens, int ellipsoids);
void OnShaderSet(IDirect3DVertexShader9* shader);
void OnDraw(uint32_t primitives);

// Draw identity is collected over the next `frames` presented frames.
void StartDraws(uint32_t frames);
bool DrawsDone();
void OnPresent();  // kMessage_OnFramePresent

bool WriteShaders(const std::string& path);
bool WriteDraws(const std::string& path);

}  // namespace phys::census
