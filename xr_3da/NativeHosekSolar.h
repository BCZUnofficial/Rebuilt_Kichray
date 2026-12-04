#pragma once

/* This source is published under the following 3-clause BSD license.

Copyright (c) 2012 - 2013, Lukas Hosek and Alexander Wilkie
All rights reserved.

Redistribution and use in source and binary forms, with or without 
modification, are permitted provided that the following conditions are met:

    * Redistributions of source code must retain the above copyright
      notice, this list of conditions and the following disclaimer.
    * Redistributions in binary form must reproduce the above copyright
      notice, this list of conditions and the following disclaimer in the
      documentation and/or other materials provided with the distribution.
    * None of the names of the contributors may be used to endorse or promote 
      products derived from this software without specific prior written 
      permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND
ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDERS BE LIABLE FOR ANY
DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
(INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE. */

// Direct, disk-center solar radiance from ArHosekSkyModel v1.4a.
// Terrestrial solar spectrum, turbidity 3, ground albedo 0.2. Subtract dome
// radiance at the same direction, integrate 360..720 nm over the CIE 1931
// 2-degree observer, then convert XYZ to linear sRGB and normalize by peak.
// CIE (2019), doi:10.25039/CIE.DS.xvudnb9b, CC BY-SA 4.0.
// Observer values are only used offline. See NOTICE-Solar-Colour.txt.
inline void NativeHosekSolarRGB(float elevationRadians, float (&rgb)[3])
{
    struct SolarKnot { float degrees, green, blue; };
    static const SolarKnot knots[] = {
        { 0.00f, 0.11948821f, 0.00000000f },
        { 0.60f, 0.17280821f, 0.00000000f },
        { 1.16f, 0.21888585f, 0.00000000f },
        { 1.90f, 0.27578738f, 0.00000000f },
        { 2.44f, 0.31377389f, 0.00000000f },
        { 3.32f, 0.36946724f, 0.02238217f },
        { 4.20f, 0.41842160f, 0.04880847f },
        { 5.18f, 0.46541140f, 0.08099639f },
        { 6.14f, 0.50503171f, 0.11376986f },
        { 7.16f, 0.54100625f, 0.14851321f },
        { 8.31f, 0.57559964f, 0.18627709f },
        { 9.50f, 0.60602037f, 0.22326964f },
        { 10.72f, 0.63244594f, 0.25873652f },
        { 12.12f, 0.65780802f, 0.29585246f },
        { 13.63f, 0.68113427f, 0.33222372f },
        { 15.34f, 0.70281958f, 0.36902959f },
        { 17.07f, 0.72133338f, 0.40192845f },
        { 18.93f, 0.73805775f, 0.43331870f },
        { 21.38f, 0.75595641f, 0.46895401f },
        { 24.09f, 0.77207120f, 0.50245583f },
        { 26.88f, 0.78551090f, 0.53168181f },
        { 30.04f, 0.79808358f, 0.55935048f },
        { 33.30f, 0.80828787f, 0.58350107f },
        { 36.93f, 0.81761421f, 0.60588196f },
        { 44.94f, 0.83281371f, 0.64343481f },
        { 54.42f, 0.84438701f, 0.67290045f },
        { 65.09f, 0.85238626f, 0.69391658f },
        { 77.16f, 0.85723242f, 0.70712168f },
        { 90.00f, 0.85884241f, 0.71142761f },
    };
    const unsigned count = sizeof(knots) / sizeof(knots[0]);
    const float degrees = elevationRadians * 57.29577951f;
    unsigned upper = 1;
    while (upper < count - 1 && knots[upper].degrees < degrees) ++upper;
    const SolarKnot& low = knots[upper-1];
    const SolarKnot& high = knots[upper];
    const float blend = (degrees - low.degrees) / (high.degrees - low.degrees);
    const float t = blend > 0.f ? (blend < 1.f ? blend : 1.f) : 0.f;
    rgb[0] = 1.f;
    rgb[1] = low.green + t*(high.green-low.green);
    rgb[2] = low.blue + t*(high.blue-low.blue);
}
