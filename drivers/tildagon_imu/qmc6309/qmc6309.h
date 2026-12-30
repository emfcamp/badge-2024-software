#ifndef QMC6309_H
#define QMC6309_H

#include "esp_err.h"
#include <stdbool.h>

/* Initializes the QMC6309 for continuous sampling. */
extern esp_err_t qmc6309_init( void );

/* Reads and caches one sample. Returns true when the sample is available. */
extern bool qmc6309_update( void );

/* Returns the most recently cached sample. */
extern void qmc6309_read( float* x, float*y, float*z );

#endif
