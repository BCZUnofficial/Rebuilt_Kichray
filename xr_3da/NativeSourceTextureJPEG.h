#pragma once

#include <windows.h>
#include <cstddef>
#include <string>

namespace native_resource_data { struct Image; }

// CPU JPEG decode only. The caller retains encoded bytes until this call returns.
// On failure result is unchanged; no device, color profile, or EXIF transform is used.
HRESULT NativeDecodeSourceTextureJPEG(const void* encoded, std::size_t size,
    native_resource_data::Image& result, std::string& error);
