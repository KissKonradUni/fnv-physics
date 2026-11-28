// Origin: the owner's renderer project (plugin/control/screenshot.cpp, GPLv3).
#include <windows.h>

#include <d3d9.h>

#include <cstdio>
#include <vector>

#include "src/screenshot.h"
#include "src/engine.h"

namespace phys {
namespace {

template <typename T>
struct ComPtr {
  T* p = nullptr;
  ~ComPtr() {
    if (p) p->Release();
  }
  T** operator&() { return &p; }
  T* operator->() const { return p; }
  explicit operator bool() const { return p != nullptr; }
};

bool Fail(std::string& detail, const char* what, HRESULT hr) {
  char buf[96];
  std::snprintf(buf, sizeof(buf), "%s failed (hr=%08lx)", what, static_cast<unsigned long>(hr));
  detail = buf;
  return false;
}

}  // namespace

bool SaveBackBuffer(const std::string& path, std::string& detail) {
  IDirect3DDevice9* dev = engine::Device();
  if (!dev) {
    detail = "no D3D9 device";
    return false;
  }

  ComPtr<IDirect3DSurface9> back;
  HRESULT hr = dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back);
  if (FAILED(hr)) return Fail(detail, "GetBackBuffer", hr);

  D3DSURFACE_DESC desc;
  back->GetDesc(&desc);
  if (desc.Format != D3DFMT_X8R8G8B8 && desc.Format != D3DFMT_A8R8G8B8) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "unsupported back buffer format %d", int(desc.Format));
    detail = buf;
    return false;
  }

  // GetRenderTargetData cannot read a multisampled surface: resolve first.
  ComPtr<IDirect3DSurface9> resolved;
  IDirect3DSurface9* src = back.p;
  if (desc.MultiSampleType != D3DMULTISAMPLE_NONE) {
    hr = dev->CreateRenderTarget(desc.Width, desc.Height, desc.Format, D3DMULTISAMPLE_NONE, 0,
                                 FALSE, &resolved, nullptr);
    if (FAILED(hr)) return Fail(detail, "CreateRenderTarget", hr);
    hr = dev->StretchRect(back.p, nullptr, resolved.p, nullptr, D3DTEXF_NONE);
    if (FAILED(hr)) return Fail(detail, "StretchRect", hr);
    src = resolved.p;
  }

  ComPtr<IDirect3DSurface9> sys;
  hr = dev->CreateOffscreenPlainSurface(desc.Width, desc.Height, desc.Format, D3DPOOL_SYSTEMMEM,
                                        &sys, nullptr);
  if (FAILED(hr)) return Fail(detail, "CreateOffscreenPlainSurface", hr);
  hr = dev->GetRenderTargetData(src, sys.p);
  if (FAILED(hr)) return Fail(detail, "GetRenderTargetData", hr);

  D3DLOCKED_RECT lr;
  hr = sys->LockRect(&lr, nullptr, D3DLOCK_READONLY);
  if (FAILED(hr)) return Fail(detail, "LockRect", hr);

  // 32-bit top-down BMP; alpha forced opaque (the back buffer's X channel is undefined)
  const uint32_t w = desc.Width, h = desc.Height, bytes = w * h * 4;
  std::vector<uint8_t> pixels(bytes);
  for (uint32_t y = 0; y < h; ++y) {
    const uint32_t* in = reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(lr.pBits) +
                                                           size_t(y) * lr.Pitch);
    uint32_t* out = reinterpret_cast<uint32_t*>(pixels.data() + size_t(y) * w * 4);
    for (uint32_t x = 0; x < w; ++x) out[x] = in[x] | 0xFF000000u;
  }
  sys->UnlockRect();

  BITMAPFILEHEADER fh = {};
  BITMAPINFOHEADER ih = {};
  fh.bfType = 0x4D42;
  fh.bfOffBits = sizeof(fh) + sizeof(ih);
  fh.bfSize = fh.bfOffBits + bytes;
  ih.biSize = sizeof(ih);
  ih.biWidth = LONG(w);
  ih.biHeight = -LONG(h);
  ih.biPlanes = 1;
  ih.biBitCount = 32;
  ih.biCompression = BI_RGB;
  ih.biSizeImage = bytes;

  const std::string tmp = path + ".tmp";
  FILE* f = std::fopen(tmp.c_str(), "wb");
  if (!f) {
    detail = "cannot open " + tmp;
    return false;
  }
  const bool ok = std::fwrite(&fh, sizeof(fh), 1, f) == 1 &&
                  std::fwrite(&ih, sizeof(ih), 1, f) == 1 &&
                  std::fwrite(pixels.data(), 1, bytes, f) == bytes;
  std::fclose(f);
  if (!ok || !MoveFileExA(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
    detail = "cannot write " + path;
    return false;
  }
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%ux%u msaa=%d", w, h, int(desc.MultiSampleType));
  detail = buf;
  return true;
}

}  // namespace phys
