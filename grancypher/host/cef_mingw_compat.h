// Compatibility declarations missing from MinGW 13.1's Windows headers.
// Keep CEF's actual certificate verification implementation.
#ifndef GRANCYPHER_HOST_CEF_MINGW_COMPAT_H_
#define GRANCYPHER_HOST_CEF_MINGW_COMPAT_H_
#include <cstdint>
#include <cstdio>
#include <windows.h>
#include <wintrust.h>

#ifndef WSS_VERIFY_SPECIFIC
// Windows 8+ ABI, documented in Microsoft's wintrust.h API reference:
// https://learn.microsoft.com/windows/win32/api/wintrust/ns-wintrust-wintrust_signature_settings
struct WINTRUST_SIGNATURE_SETTINGS {
  DWORD cbStruct;
  DWORD dwIndex;
  DWORD dwFlags;
  DWORD cSecondarySigs;
  DWORD dwVerifiedSigIndex;
  void* pCryptoPolicy;
};
struct GrancypherWinTrustData : WINTRUST_DATA {
  WINTRUST_SIGNATURE_SETTINGS* pSignatureSettings;
};
static_assert(sizeof(void*) != 8 || sizeof(GrancypherWinTrustData) == 88);
#define WINTRUST_DATA GrancypherWinTrustData
#define WSS_VERIFY_SPECIFIC 0x00000001
#define WSS_GET_SECONDARY_SIG_COUNT 0x00000002
#endif

#define sprintf_s snprintf
#endif
