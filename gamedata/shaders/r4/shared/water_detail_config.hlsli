#ifndef R4_WATER_DETAIL_CONFIG
#define R4_WATER_DETAIL_CONFIG
#define W20_TILE_FINE         3.1f
#define W20_UV_AMP_FINE      -0.070f
#define W20_UV_SPEED_FINE     0.72f
#define W20_FLOW_DIRECTION    float2(0.92f, 0.39f)
#define W20_FLOW_FINE        -0.007f
#define WATER_FINE_SCALE         1.45f

// Real environment precipitation. Set to zero to disable water impact rings.
#define WATER_RAIN_MODE          1
#define WATER_RAIN_AMOUNT        1.0f
#define WATER_RAIN_STRENGTH      0.28f
#define WATER_RAIN_GAIN          0.65f
#define WATER_RAIN_NEAR         10.0f
#define WATER_RAIN_FAR          26.0f
#define WATER_RAIN_THIRD_LAYER   1
#endif
