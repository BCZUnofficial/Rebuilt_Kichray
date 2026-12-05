#pragma once

#ifdef _M_X64
#include "../../xrCore/xrCore.h"
#include "../EngineLinkage.h"
#include "../xrCPU_Pipe.h"
#else
#include "..\\stdafx.h"
#endif

#pragma warning(disable:4995)
#include <xmmintrin.h>
#pragma warning(default:4995)
