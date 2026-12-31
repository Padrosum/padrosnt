#pragma once
#ifndef UNICODE
#define UNICODE
#define _UNICODE
#endif
#include <windows.h>

namespace wallpaper {
void paint();
// Pixels (BGR, 4 bytes each) of a picture's file, cropped to these proportions; null if it is no picture. From HeapAlloc.
BYTE *load(const wchar_t *path, UINT width, UINT height);  // reads the user's setting again; needs COM
}
