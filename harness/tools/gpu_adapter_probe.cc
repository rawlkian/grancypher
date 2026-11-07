#include "grancypher/host/gpu_adapters.h"
#include <iostream>
int main() {
  for (const auto& adapter : grancypher::EnumerateGpuAdapters()) {
    char name[1024] = {};
    WideCharToMultiByte(CP_UTF8, 0, adapter.name.c_str(), -1,
                        name, sizeof(name), nullptr, nullptr);
    std::cout << adapter.id << "|" << name << "|" << adapter.luid << '\n';
  }
}
