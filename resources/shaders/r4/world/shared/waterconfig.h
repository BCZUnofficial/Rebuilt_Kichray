#ifndef _WATERCONFIG_H
#define _WATERCONFIG_H

// Спокойная, медленная и мелкая рябь (скорость снижена ещё в 2 раза)
#define W_POSITION_SHIFT_HEIGHT (1.f/160.f) // Мягкое, едва заметное покачивание поверхности
#define W_POSITION_SHIFT_SPEED  (4.5f)      // Замедлено в 2 раза (было 9.f)
#define W_DISTORT_BASE_TILE_0   (2.4f)      // Мелкий основной слой волн
#define W_DISTORT_BASE_TILE_1   (3.1f)      // Мелкий второй слой ряби
#define W_DISTORT_AMP_0         (+0.025f)   // Амплитуда сдвига UV снижена в 2 раза (было +0.05f)
#define W_DISTORT_AMP_1         (-0.07f)    // Амплитуда встречного течения снижена в 2 раза (было -0.14f)
#define W_DISTORT_POWER         (1.0f)

#endif
