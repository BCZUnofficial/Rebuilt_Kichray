#pragma once

#include <math.h>

/*
This source is published under the following 3-clause BSD license.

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
SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
*/

// Fixed clear-sky profile derived from ArHosekSkyModelData_RGB.h v1.4a.
// https://cgg.mff.cuni.cz/projects/SkylightModelling/
// Turbidity 3, ground albedo 0.2. Each control is the linear interpolation
// between the albedo 0 and 1 datasets before evaluating solar elevation.
// Rows 0..8 follow the reference distribution, row 9 is the radiance scale.
inline void NativeHosekSkyCoefficients(float elevationRadians, float (&output)[10][4])
{
    static const float controlPoints[6][10][3] = {
        {
            { -1.135235200e+00f, -1.172096800e+00f, -1.423825000e+00f },
            { -1.709021600e-01f, -2.354278600e-01f, -5.456311000e-01f },
            { -1.864526400e+00f, -4.186756000e+00f, -3.480206600e+01f },
            { 2.790512000e+00f, 4.611997400e+00f, 3.504056800e+01f },
            { -1.550231000e-01f, -7.208835000e-02f, -7.872330800e-03f },
            { 9.862123200e-01f, 6.813317200e-01f, 4.663466800e-01f },
            { 1.046653280e-01f, 6.957387600e-02f, -2.987426800e-06f },
            { 4.544768800e+00f, 4.565294200e+00f, 3.187084600e+00f },
            { 6.634522000e-01f, 5.705839600e-01f, 6.027961800e-01f },
            { 1.896997400e+00f, 1.493666000e+00f, 9.786667600e-01f },
        },
        {
            { -1.134827400e+00f, -1.213490000e+00f, -1.797101200e+00f },
            { -1.478156400e-01f, -2.580830800e-01f, -9.298487200e-01f },
            { -1.329043860e+00f, 1.054329280e+00f, 7.065748800e+00f },
            { 1.370010660e+00f, -7.939669600e-01f, -6.192765600e+00f },
            { -9.407609000e-02f, -1.805059600e-01f, -1.933566000e-02f },
            { 2.537860400e-01f, 2.929529740e-01f, 3.939234200e-01f },
            { 2.525797000e-01f, 5.844070000e-02f, 1.892636200e-02f },
            { 6.919627400e+00f, 5.775999600e+00f, 9.633106200e-01f },
            { 4.953171600e-01f, 5.589384000e-01f, 9.857897200e-02f },
            { 1.398435400e+00f, 1.938375600e+00f, 2.130225800e+00f },
        },
        {
            { -1.161101000e+00f, -1.101122400e+00f, -7.801919400e-01f },
            { -2.923280400e-01f, -2.240564200e-01f, 1.416199600e-01f },
            { 5.318618200e+00f, 1.401317560e+00f, -9.283584800e-01f },
            { -2.592619240e+00f, -1.434369800e-01f, -8.289406000e-01f },
            { -6.885795000e-01f, -5.652580400e-01f, -3.348798160e-03f },
            { 3.058409200e+00f, 1.749495800e+00f, 3.792120400e-01f },
            { -1.470690000e-01f, -3.262756800e-02f, -7.983030800e-02f },
            { -6.535406600e+00f, 5.031136600e-01f, 8.627735000e+00f },
            { 1.022627000e+00f, 9.038716000e-01f, 1.520799800e+00f },
            { 2.526855200e+00f, -1.896237800e+00f, -4.457529400e+00f },
        },
        {
            { -1.046753600e+00f, -1.069692600e+00f, -1.311337400e+00f },
            { 4.850279800e-02f, -1.680076400e-02f, -5.495414200e-01f },
            { -3.597238800e+00f, -5.964199280e-01f, 1.266602440e+00f },
            { 3.562852760e+00f, 1.582996600e+00f, 1.826525600e+00f },
            { 1.292887200e+00f, -7.551948000e-01f, -3.499920000e-01f },
            { -1.683949200e+00f, 6.419424000e-02f, 1.319912180e+00f },
            { 8.283961400e-01f, 3.951647200e-01f, 1.669785400e-01f },
            { 1.083965200e+01f, 5.863843600e+00f, -4.520533000e+00f },
            { 2.862335600e-01f, 4.871768400e-01f, 1.450925600e-02f },
            { 1.372742200e+01f, 2.018811600e+01f, 1.784159400e+01f },
        },
        {
            { -1.061481400e+00f, -1.077909800e+00f, -9.739555200e-01f },
            { -2.248877200e-01f, -2.803635400e-01f, -6.866417400e-02f },
            { 3.887247000e+00f, 2.208308400e+00f, 4.293155800e-01f },
            { -6.839682800e+00f, -4.736285200e+00f, -1.550285000e+00f },
            { -4.573106000e+00f, -9.146525800e+00f, 8.995419200e-01f },
            { 3.847280400e+00f, 1.948343000e+00f, -3.168757600e-02f },
            { -2.445227800e-01f, -6.914236000e-02f, 1.269900800e-03f },
            { -3.618944400e+00f, -1.003314320e+00f, 5.930242000e+00f },
            { 9.993966000e-01f, 7.770382800e-01f, 9.411439600e-01f },
            { 4.292283600e+00f, 7.358536800e+00f, 1.877297800e+01f },
        },
        {
            { -1.080108400e+00f, -1.083615400e+00f, -1.089870400e+00f },
            { -2.001795800e-01f, -1.453634800e-01f, -2.064873000e-01f },
            { 1.611080800e+00f, 1.189587200e+00f, 8.231762800e-01f },
            { 1.465836180e+01f, 9.604698400e+00f, 1.133694280e+00f },
            { -4.610726400e+00f, -2.939889600e+00f, -5.006948600e+00f },
            { -6.891463200e-01f, 3.338417400e-01f, 1.323368460e+00f },
            { 2.814797400e-01f, 2.084011400e-01f, 1.141261240e-01f },
            { 6.667339800e-01f, 2.857536600e+00f, 2.604352400e+00f },
            { 5.575786800e-01f, 6.530330000e-01f, 6.096600000e-01f },
            { 7.386815600e+00f, 1.137797720e+01f, 1.709143200e+01f },
        },
    };

    // The fit uses cube-root elevation and a degree-five Bernstein basis.
    const double halfPi = 1.57079632679489661923;
    const double elevation = double(elevationRadians) / halfPi;
    const double t = pow(elevation < 0.0 ? 0.0 : elevation > 1.0 ? 1.0 : elevation, 1.0 / 3.0);
    const double s = 1.0 - t;
    const double ss = s * s, tt = t * t;
    const double weights[6] = {
        ss * ss * s, 5.0 * ss * ss * t, 10.0 * ss * s * tt,
        10.0 * ss * tt * t, 5.0 * s * tt * tt, tt * tt * t
    };
    for (unsigned row = 0; row < 10; ++row) {
        for (unsigned channel = 0; channel < 3; ++channel) {
            double sum = 0.0;
            for (unsigned point = 0; point < 6; ++point)
                sum += weights[point] * controlPoints[point][row][channel];
            output[row][channel] = float(sum);
        }
        output[row][3] = 0.0f;
    }
}
