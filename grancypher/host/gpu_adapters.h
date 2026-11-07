// Hardware identities survive a reboot; DXGI LUIDs are resolved each launch.
#ifndef GRANCYPHER_HOST_GPU_ADAPTERS_H_
#define GRANCYPHER_HOST_GPU_ADAPTERS_H_
#include <windows.h>
#include <dxgi1_2.h>
#include <cstdio>
#include <string>
#include <vector>
namespace grancypher {
struct GpuAdapter {
  std::string id;
  std::wstring name;
  std::string luid;
};
inline std::vector<GpuAdapter> EnumerateGpuAdapters() {
  std::vector<GpuAdapter> result;
  IDXGIFactory1* factory = nullptr;
  if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1),
      reinterpret_cast<void**>(&factory)))) return result;
  for (UINT index = 0;; ++index) {
    IDXGIAdapter1* adapter = nullptr;
    if (FAILED(factory->EnumAdapters1(index, &adapter))) break;
    DXGI_ADAPTER_DESC1 desc{};
    const HRESULT hr = adapter->GetDesc1(&desc);
    adapter->Release();
    if (FAILED(hr) || (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) continue;
    char identity[100], luid[80];
    std::snprintf(identity, sizeof(identity), "%08x:%08x:%08x:%08x",
        desc.VendorId, desc.DeviceId, desc.SubSysId, desc.Revision);
    // Chromium expects the decimal high and low LUID components.
    std::snprintf(luid, sizeof(luid), "%ld,%lu", desc.AdapterLuid.HighPart,
        desc.AdapterLuid.LowPart);
    std::string id = identity;
    unsigned duplicate = 0;
    for (const auto& existing : result)
      if (existing.id == id || existing.id.find(id + ":") == 0) ++duplicate;
    std::wstring name = desc.Description;
    if (duplicate) {
      id += ":" + std::to_string(duplicate);
      name += L" #" + std::to_wstring(duplicate + 1);
    }
    result.push_back({id, name, luid});
  }
  factory->Release();
  return result;
}
}  // namespace grancypher
#endif
