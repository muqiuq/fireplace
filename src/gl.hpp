#pragma once

// OpenGL and the helpers shared by the drawing code.
#ifdef __APPLE__
#define GL_SILENCE_DEPRECATION
#include <OpenGL/gl3.h>
#else
#include <GLES3/gl3.h>
#endif
#include <string>

namespace gl {
unsigned program(const char* vertex,const char* fragment);
// Loads a PNG of known size with premultiplied alpha into the active unit.
void picture(unsigned texture,const std::string& path,int width,int height);
}
