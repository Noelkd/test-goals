#pragma once
// The phone build puts this in front of every file of src/game (-include, see CMakeLists.txt). It sends the calls to
// raylib that work differently on a phone to namespace mobile, so that the game itself is written once, for the desktop:
// fingers stand in for keys and mouse, the interface is laid out on a smaller screen than there are pixels, the scene is
// drawn with fewer pixels than the interface, and shaders and textures are translated for OpenGL ES 3.
#include "raylib.h"
#include "rlgl.h"

#undef GetMouseRay  // an alias in raylib.h

namespace mobile {

// ---- fingers (touch.cpp)
bool IsKeyPressed(int key);
bool IsKeyDown(int key);
bool IsMouseButtonPressed(int button);
bool IsMouseButtonReleased(int button);
bool IsMouseButtonDown(int button);
Vector2 GetMousePosition();
int GetMouseX();
Vector2 GetMouseDelta();
float GetMouseWheelMove();
void SetMousePosition(int x, int y);
void EnableCursor();
void DisableCursor();

// ---- screen (screen.cpp)
int GetScreenWidth();   // of the interface, in its own units
int GetScreenHeight();
int GetRenderWidth();   // of what is being drawn into: the scene, or else the window
int GetRenderHeight();
Vector2 GetWorldToScreen(Vector3 at, Camera cam);
Ray GetMouseRay(Vector2 mouse, Camera cam);
void BeginScissorMode(int x, int y, int w, int h);
void BeginDrawing();
void EndMode3D();
Shader LoadShaderFromMemory(const char* vs, const char* fs);
unsigned int rlLoadTexture(const void* data, int w, int h, int format, int mipmaps);
void rlUpdateTexture(unsigned int id, int x, int y, int w, int h, int format, const void* data);
void rlSetUniformMatrices(int loc, const Matrix* m, int count);
void SetTextureFilter(Texture2D t, int filter);
void rlDrawVertexArrayElementsInstanced(int offset, int count, const void* buffer, int instances);
void rlDrawVertexArrayInstanced(int offset, int count, int instances);
void DrawMesh(Mesh mesh, Material mat, Matrix m);

}  // namespace mobile

#ifndef MOBILE_REAL_RAYLIB
#define IsKeyPressed mobile::IsKeyPressed
#define IsKeyDown mobile::IsKeyDown
#define IsMouseButtonPressed mobile::IsMouseButtonPressed
#define IsMouseButtonReleased mobile::IsMouseButtonReleased
#define IsMouseButtonDown mobile::IsMouseButtonDown
#define GetMousePosition mobile::GetMousePosition
#define GetMouseX mobile::GetMouseX
#define GetMouseDelta mobile::GetMouseDelta
#define GetMouseWheelMove mobile::GetMouseWheelMove
#define SetMousePosition mobile::SetMousePosition
#define EnableCursor mobile::EnableCursor
#define DisableCursor mobile::DisableCursor
#define GetScreenWidth mobile::GetScreenWidth
#define GetScreenHeight mobile::GetScreenHeight
#define GetRenderWidth mobile::GetRenderWidth
#define GetRenderHeight mobile::GetRenderHeight
#define GetWorldToScreen mobile::GetWorldToScreen
#define GetMouseRay mobile::GetMouseRay
#define BeginScissorMode mobile::BeginScissorMode
#define BeginDrawing mobile::BeginDrawing
#define EndMode3D mobile::EndMode3D
#define LoadShaderFromMemory mobile::LoadShaderFromMemory
#define rlLoadTexture mobile::rlLoadTexture
#define rlUpdateTexture mobile::rlUpdateTexture
#define rlSetUniformMatrices mobile::rlSetUniformMatrices
#define SetTextureFilter mobile::SetTextureFilter
#define rlDrawVertexArrayElementsInstanced mobile::rlDrawVertexArrayElementsInstanced
#define rlDrawVertexArrayInstanced mobile::rlDrawVertexArrayInstanced
#define DrawMesh mobile::DrawMesh
#endif
