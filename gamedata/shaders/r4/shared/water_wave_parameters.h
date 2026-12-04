#ifndef R4_WATER_WAVE_PARAMETERS
#define R4_WATER_WAVE_PARAMETERS
// World XZ unit vectors and angular spatial frequencies (radians/metre).
// Both the R4 phase integrator and the two shader families use this table.
#define WATER_WAVE_DIR0_XZ   0.939735f,  0.341914f
#define WATER_WAVE_DIR1_XZ   0.341914f, -0.939735f
#define WATER_WAVE_DIR2_XZ  -0.800000f,  0.600000f
#define WATER_WAVE_K_XYZ     0.420f, 0.655f, 1.015f
#endif
