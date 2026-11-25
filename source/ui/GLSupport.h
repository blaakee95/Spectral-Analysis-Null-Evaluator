#pragma once

// Checks whether this machine can run SANE's OpenGL editor before iPlug2 tries to.
//
// iPlug2's NanoVG/GL renderer assumes OpenGL 2.0+. If the only driver is Windows'
// built-in "GDI Generic" OpenGL 1.1 (VMs without GPU acceleration, some RDP sessions,
// missing GPU drivers), the GL 2.0 entry points are null and opening the editor calls
// through a null pointer, crashing the host. Probing first lets SANE run without its
// editor instead.

#if defined(_WIN32) && (defined(IGRAPHICS_GL2) || defined(IGRAPHICS_GL3))

#include <windows.h>

#include <cstdlib>

namespace sane::ui
{

namespace detail
{

// iPlug2's glad loader #defines the gl* names to its own function pointers, which are
// null until glad is initialised, so take glGetString straight from opengl32.dll.
inline const char* getGLVersion()
{
  using GetStringFn = const unsigned char*(WINAPI*)(unsigned int);
  constexpr unsigned int kGLVersion = 0x1F02; // GL_VERSION
  HMODULE lib = GetModuleHandleW(L"opengl32.dll");
  auto fn = lib ? reinterpret_cast<GetStringFn>(GetProcAddress(lib, "glGetString")) : nullptr;
  return fn ? reinterpret_cast<const char*>(fn(kGLVersion)) : nullptr;
}

inline bool probeOpenGL2()
{
  HWND wnd = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, nullptr, nullptr);
  if (!wnd)
    return false;

  bool supported = false;
  HDC dc = GetDC(wnd);

  PIXELFORMATDESCRIPTOR pfd = {};
  pfd.nSize = sizeof(pfd);
  pfd.nVersion = 1;
  pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
  pfd.iPixelType = PFD_TYPE_RGBA;
  pfd.cColorBits = 32;
  pfd.cDepthBits = 24;
  pfd.cStencilBits = 8;
  pfd.iLayerType = PFD_MAIN_PLANE;

  const int fmt = ChoosePixelFormat(dc, &pfd);
  if (fmt != 0 && SetPixelFormat(dc, fmt, &pfd))
  {
    // Leave whatever context the host had current on this thread as we found it.
    HGLRC prevRC = wglGetCurrentContext();
    HDC prevDC = wglGetCurrentDC();

    if (HGLRC rc = wglCreateContext(dc))
    {
      if (wglMakeCurrent(dc, rc))
      {
        const char* version = getGLVersion();
        const int major = version ? std::atoi(version) : 0;
        supported = major >= 2 && wglGetProcAddress("glCreateShader") != nullptr;
      }
      wglMakeCurrent(prevDC, prevRC);
      wglDeleteContext(rc);
    }
  }

  ReleaseDC(wnd, dc);
  DestroyWindow(wnd);
  return supported;
}

} // namespace detail

/** True if an OpenGL 2.0+ driver is available. Probed once per process. */
inline bool hasOpenGL2()
{
  static const bool supported = detail::probeOpenGL2();
  return supported;
}

} // namespace sane::ui

#else

namespace sane::ui
{
inline bool hasOpenGL2() { return true; }
} // namespace sane::ui

#endif
