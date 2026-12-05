#pragma once
#include <objbase.h>

class xrThreadCOM
{
    HRESULT result;
public:
    xrThreadCOM() : result(CoInitializeEx(nullptr, COINIT_MULTITHREADED)) {}
    ~xrThreadCOM() { if (SUCCEEDED(result)) CoUninitialize(); }
    xrThreadCOM(const xrThreadCOM&) = delete;
    xrThreadCOM& operator=(const xrThreadCOM&) = delete;
};
