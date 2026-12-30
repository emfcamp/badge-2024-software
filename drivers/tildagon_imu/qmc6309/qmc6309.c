#include "tildagon_i2c_mpless.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <assert.h>
#include <string.h>

#include "qmc6309.h"

#define ADDRESS 0x7CU
#define DATA_OUTPUT_REG 0x01U
#define CTRL_REG1 0x0AU

static SemaphoreHandle_t qmc_mutex = NULL;
static uint8_t qmc_data[6] = { 0U };

esp_err_t qmc6309_init( void )
{
    if ( qmc_mutex == NULL )
    {
        qmc_mutex = xSemaphoreCreateMutex();
        assert( qmc_mutex != NULL );
    }

    /* continuous sampling, oversample 8, level 1 filter and 100 Hz, 8 gauss range */
    uint8_t config[2] = { 0x03U, 0x38U };
    return tildagon_i2c_reg_write( TILDAGON_TOP_I2C_PORT, ADDRESS, CTRL_REG1,
                                   config, sizeof(config) );
}

bool qmc6309_update( void )
{
    uint8_t buffer[6] = { 0U };
    if ( tildagon_i2c_reg_read( TILDAGON_TOP_I2C_PORT, ADDRESS, DATA_OUTPUT_REG,
                                buffer, sizeof(buffer) ) != ESP_OK )
    {
        return false;
    }

    xSemaphoreTake( qmc_mutex, portMAX_DELAY );
    // it uses less memory to remember the raw data bytes rather than the converted float values
    memcpy( qmc_data, buffer, sizeof(qmc_data) );
    xSemaphoreGive( qmc_mutex );
    return true;
}

void qmc6309_read( float* x, float*y, float*z )
{
    uint8_t buffer[sizeof(qmc_data)];

    xSemaphoreTake( qmc_mutex, portMAX_DELAY );
    memcpy( buffer, qmc_data, sizeof(buffer) );
    xSemaphoreGive( qmc_mutex );

    *x = ((float)((int16_t)(buffer[2] + ((uint16_t)buffer[3] << 8)))) / 4095.0F;
    *y = -((float)((int16_t)(buffer[0] + ((uint16_t)buffer[1] << 8)))) / 4095.0F;
    *z = ((float)((int16_t)(buffer[4] + ((uint16_t)buffer[5] << 8)))) / 4095.0F;
}
