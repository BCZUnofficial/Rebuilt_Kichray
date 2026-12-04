#pragma once
#include <d3dcompiler.h>
#include <string>

// The caller owns the generated variant preamble and the exact compiler flags.
// Includes are loaded through the engine VFS from the selected R4 family.
HRESULT NativeCompileShaderDX11(const std::string& source,const char* family,
    const char* source_name,const D3D_SHADER_MACRO* macros,const char* entry,
    const char* target,UINT flags,ID3DBlob** code,std::string& error);
