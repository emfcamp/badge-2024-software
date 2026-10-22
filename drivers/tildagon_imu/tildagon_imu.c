
#include "esp_err.h"
#include "py/mperrno.h"
#include "tildagon_bmi270.h"
#include "lsm6ds3.h"
#include "tildagon_imu.h"
#include "tildagon_i2c_manager.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"
#include <assert.h>
#include <limits.h>

_Static_assert( TILDAGON_IMU_PERIOD_OFF == TILDAGON_I2C_MGR_PERIOD_OFF,
                "IMU and I2C manager off-period definitions must match" );

static const char *TAG = "tildagon_imu";

#define IMU_FIRST_SAMPLE_TIMEOUT_MS (250U)
// Macros to convert IMU group to corresponding event bits for sample validity, off state, and timeout logging (to suppress duplicate logs).
#define IMU_SAMPLE_VALID_BIT(group) ((EventBits_t)(1UL << (unsigned)(group)))
#define IMU_SAMPLE_OFF_BIT(group) ((EventBits_t)(1UL << ((unsigned)(group) + IMU_NUM_GROUPS)))
#define IMU_SAMPLE_TIMEOUT_LOGGED_BIT(group) \
    ((EventBits_t)(1UL << ((unsigned)(group) + (2U * IMU_NUM_GROUPS))))

// Check that the number of event bits required for IMU sample state fits within the available bits of EventBits_t
// allowing for reserved bits in EventBits_t.
_Static_assert( (3U * IMU_NUM_GROUPS) <= (sizeof(EventBits_t) * CHAR_BIT - 8U),
                "IMU sample state requires more event bits than FreeRTOS provides" );

typedef enum
{
    BMI270,
    LSM6DS3,
    /* add new imu type here */
    MAX_DEVICES,
} which_imu_t;

typedef void (*stepfuncptr_t) ( uint32_t* steps );
typedef void (*stepresetfuncptr_t) ( void );
typedef void (*tempfuncptr_t) ( float* temperature );
typedef int  (*i2cfuncptr_t) ( uint8_t reg_addr, uint8_t *reg_data, uint8_t len );
typedef int  (*periodfuncptr_t) ( uint16_t period_ms );
typedef bool (*sampleupdatefuncptr_t) ( void );

static const i2cfuncptr_t i2c_write[MAX_DEVICES] =
{
    /* BMI270 */   bmi270_write,
    /* LSM6DS3 */  lsm6ds3_write,
};

static const i2cfuncptr_t i2c_read[MAX_DEVICES] =
{
    /* BMI270 */   bmi270_read,
    /* LSM6DS3 */  lsm6ds3_read,
};

static const periodfuncptr_t set_accel_gyro_period[MAX_DEVICES] =
{
    /* BMI270 */   bmi270_set_period,
    /* LSM6DS3 */  lsm6ds3_set_period,
};

static const sampleupdatefuncptr_t update_acc_gyro[MAX_DEVICES] =
{
    /* BMI270 */   bmi270_task_acc_gyro,
    /* LSM6DS3 */  lsm6ds3_task_acc_gyro,
};

static const sampleupdatefuncptr_t update_temperature[MAX_DEVICES] =
{
    /* BMI270 */   bmi270_task_temperature,
    /* LSM6DS3 */  lsm6ds3_task_temperature,
};

static const sampleupdatefuncptr_t update_steps[MAX_DEVICES] =
{
    /* BMI270 */   bmi270_task_steps,
    /* LSM6DS3 */  lsm6ds3_task_steps,
};

static const sensorfuncptr_t accel_read[MAX_DEVICES] =
{
    /* BMI270 */   bmi270_read_acc_mps,
    /* LSM6DS3 */  lsm6ds3_read_acc_mps,
};

static const sensorfuncptr_t gyro_read[MAX_DEVICES] =
{
    /* BMI270 */   bmi270_read_gyro_dps,
    /* LSM6DS3 */  lsm6ds3_read_gyro_dps,
};

static const stepfuncptr_t step_read[MAX_DEVICES] =
{
    /* BMI270 */   bmi270_read_steps,
    /* LSM6DS3 */  lsm6ds3_read_steps,
};

static const stepresetfuncptr_t step_reset[MAX_DEVICES] =
{
    /* BMI270 */   bmi270_reset_steps,
    /* LSM6DS3 */  NULL,  /* resets its count on each read, no explicit reset */
};

static const tempfuncptr_t temp_read[MAX_DEVICES] =
{
    /* BMI270 */   bmi270_read_temperature,
    /* LSM6DS3 */  lsm6ds3_read_temperature,
};

static sensorfuncptr_t compass_readptr = NULL;

static const char bmi270_id[] = "bmi270";
static const char lsm6ds3_id[] = "lsm6ds3";
static const char *const id_list[MAX_DEVICES] =
{
    /* BMI270 */  bmi270_id,
    /* LSM6DS3 */ lsm6ds3_id,
};

static const char *const imu_group_names[IMU_NUM_GROUPS] =
{
    [IMU_GROUP_ACCEL_GYRO] = "accel/gyro",
    [IMU_GROUP_TEMPERATURE] = "temperature",
    [IMU_GROUP_STEPS] = "steps",
    [IMU_GROUP_COMPASS] = "compass",
};

static uint8_t imu = MAX_DEVICES;
static tildagon_imu_state_t imu_state = { 0 };
static EventGroupHandle_t imu_sample_events = NULL;
static SemaphoreHandle_t imu_sample_state_mutex = NULL;

/* Handles into the i2c manager's job table, one per sensor group; -1 means
 * "not registered yet" (e.g. compass, before the frontboard registers it). */
static int8_t job_handle[IMU_NUM_GROUPS] = { -1, -1, -1, -1 };

static void tildagon_imu_note_sample( imu_group_t group )
{
    xSemaphoreTake( imu_sample_state_mutex, portMAX_DELAY );
    if ( job_handle[group] >= 0 &&
         tildagon_i2c_mgr_get_period( job_handle[group] ) != TILDAGON_I2C_MGR_PERIOD_OFF )
    {
        xEventGroupSetBits( imu_sample_events, IMU_SAMPLE_VALID_BIT(group) );
        xEventGroupClearBits( imu_sample_events, IMU_SAMPLE_TIMEOUT_LOGGED_BIT(group) );
    }
    xSemaphoreGive( imu_sample_state_mutex );
}

static bool tildagon_imu_wait_for_sample( imu_group_t group )
{
    if ( (unsigned)group >= IMU_NUM_GROUPS )
    {
        return false;
    }
    const EventBits_t sample_bit = IMU_SAMPLE_VALID_BIT(group);
    const EventBits_t off_bit = IMU_SAMPLE_OFF_BIT(group);
    const EventBits_t logged_bit = IMU_SAMPLE_TIMEOUT_LOGGED_BIT(group);
    const TickType_t timeout_ticks = pdMS_TO_TICKS(IMU_FIRST_SAMPLE_TIMEOUT_MS);
    EventBits_t wait_bits = xEventGroupWaitBits( imu_sample_events, sample_bit | off_bit,
                                                 pdFALSE, pdFALSE, timeout_ticks );
    bool timed_out = ( wait_bits & ( sample_bit | off_bit ) ) == 0U;

    xSemaphoreTake( imu_sample_state_mutex, portMAX_DELAY );
    wait_bits = xEventGroupGetBits( imu_sample_events );
    bool ready = ( wait_bits & sample_bit ) != 0U;
    bool off = ( wait_bits & off_bit ) != 0U;
    bool log_timeout = !ready && !off && timed_out && ( wait_bits & logged_bit ) == 0U;
    if ( log_timeout )
    {
        xEventGroupSetBits( imu_sample_events, logged_bit );
    }
    xSemaphoreGive( imu_sample_state_mutex );

    if ( log_timeout )
    {
        ESP_LOGW( TAG, "timed out waiting for %s sample (%u ms)",
                  imu_group_names[group], (unsigned)IMU_FIRST_SAMPLE_TIMEOUT_MS );
    }
    return ready;
}

static void tildagon_imu_update_group( imu_group_t group, const sampleupdatefuncptr_t *updates )
{
    if ( imu < MAX_DEVICES && updates[imu]() )
    {
        tildagon_imu_note_sample( group );
    }
}

static void tildagon_imu_update_acc_gyro( void )
{
    tildagon_imu_update_group( IMU_GROUP_ACCEL_GYRO, update_acc_gyro );
}

static void tildagon_imu_update_temperature( void )
{
    tildagon_imu_update_group( IMU_GROUP_TEMPERATURE, update_temperature );
}

static void tildagon_imu_update_steps( void )
{
    tildagon_imu_update_group( IMU_GROUP_STEPS, update_steps );
}

static void tildagon_imu_compass_notify( int handle )
{
    if ( handle == job_handle[IMU_GROUP_COMPASS] )
    {
        tildagon_imu_note_sample( IMU_GROUP_COMPASS );
    }
}

/* Auto-starts a group at a legacy default rate the first time it is read, if
 * nothing has explicitly configured a period for it yet. This preserves
 * behaviour for existing apps that just call e.g. acc_read() and expect
 * regularly-updated data, without needing any per-app bookkeeping. */
static void tildagon_imu_ensure_active( imu_group_t group, uint16_t legacy_period_ms )
{
    if ( job_handle[group] >= 0 &&
         tildagon_i2c_mgr_get_period( job_handle[group] ) == TILDAGON_I2C_MGR_PERIOD_OFF )
    {
        tildagon_imu_set_period( group, legacy_period_ms, false );
    }
}

void tildagon_imu_init( void )
{
    /* One callback job per group here except the compass (registered
     * separately as a step-based job, see qmc6309.c) which is offset by one job
     * being taken up by the AW9523B driver - if this ever grows,
     * TILDAGON_I2C_MGR_MAX_CALLBACK_JOBS must grow with it. */
    _Static_assert( IMU_NUM_GROUPS <= TILDAGON_I2C_MGR_MAX_CALLBACK_JOBS,
                    "not enough i2c manager callback-job slots for all callback-based IMU groups" );

    imu_sample_events = xEventGroupCreate();
    assert( imu_sample_events != NULL );
    imu_sample_state_mutex = xSemaphoreCreateMutex();
    assert( imu_sample_state_mutex != NULL );

    EventBits_t off_bits = 0U;
    for ( unsigned group = 0U; group < IMU_NUM_GROUPS; group++ )
    {
        off_bits |= IMU_SAMPLE_OFF_BIT(group);
    }
    xEventGroupSetBits( imu_sample_events, off_bits );

    if ( bmi270_init(&imu_state) == ESP_OK )
    {
        imu = BMI270;
    }
    else if ( lsm6ds3_init(&imu_state) == ESP_OK )
    {
        imu = LSM6DS3;
    }

    if ( imu < MAX_DEVICES )
    {
        /* Register with the background i2c manager; every group starts 'off'
         * and only starts polling once something asks for a period (either
         * explicitly via set_period(), or implicitly on first read - see
         * tildagon_imu_ensure_active()). */
        job_handle[IMU_GROUP_ACCEL_GYRO] = tildagon_i2c_mgr_register( tildagon_imu_update_acc_gyro, TILDAGON_I2C_MGR_PERIOD_OFF, true );
        job_handle[IMU_GROUP_TEMPERATURE] = tildagon_i2c_mgr_register( tildagon_imu_update_temperature, TILDAGON_I2C_MGR_PERIOD_OFF, false );
        job_handle[IMU_GROUP_STEPS] = tildagon_i2c_mgr_register( tildagon_imu_update_steps, TILDAGON_I2C_MGR_PERIOD_OFF, false );
    }
}

void tildagon_imu_acc_read( float* x, float*y, float*z )
{
    tildagon_imu_ensure_active( IMU_GROUP_ACCEL_GYRO, IMU_UPDATE_FAST_PERIOD_MS );
    if ( imu < MAX_DEVICES && tildagon_imu_wait_for_sample( IMU_GROUP_ACCEL_GYRO ) )
    {
        ( *accel_read[imu] )( x, y, z );
    }
    else
    {
        *x = 1.0F;
        *y = 1.0F;
        *z = 1.0F;
    }
}

void tildagon_imu_gyro_read( float* x, float*y, float*z )
{
    tildagon_imu_ensure_active( IMU_GROUP_ACCEL_GYRO, IMU_UPDATE_FAST_PERIOD_MS );
    if ( imu < MAX_DEVICES && tildagon_imu_wait_for_sample( IMU_GROUP_ACCEL_GYRO ) )
    {
        ( *gyro_read[imu] )( x, y, z );
    }
    else
    {
        *x = 1.0F;
        *y = 1.0F;
        *z = 1.0F;
    }
}

void tildagon_imu_step_counter_read( uint32_t* steps )
{
    tildagon_imu_ensure_active( IMU_GROUP_STEPS, IMU_UPDATE_SLOW_PERIOD_MS );
    if ( imu < MAX_DEVICES && tildagon_imu_wait_for_sample( IMU_GROUP_STEPS ) )
    {
        ( *step_read[imu] )( steps );
    }
    else
    {
        *steps = 0xFFFFFFFF;
    }
}

void tildagon_imu_step_counter_reset( void )
{
    if ( imu < MAX_DEVICES && step_reset[imu] != NULL )
    {
        ( *step_reset[imu] )();
    }
}

void tildagon_imu_temperature_read( float* temperature )
{
    tildagon_imu_ensure_active( IMU_GROUP_TEMPERATURE, IMU_UPDATE_SLOW_PERIOD_MS );
    if ( imu < MAX_DEVICES && tildagon_imu_wait_for_sample( IMU_GROUP_TEMPERATURE ) )
    {
        ( *temp_read[imu] )( temperature );
    }
    else
    {
        *temperature = -274.0F;
    }
}

const char* tildagon_imu_get_id( void )
{
    if ( imu < MAX_DEVICES )
    {
        return id_list[imu];
    }
    else
    {
        static const char no_device[] = "no device present";
        return no_device;
    }
}

int tildagon_imu_write( uint8_t address, uint8_t length, uint8_t* buffer )
{
    if ( length == 0U )
    {
        return 0;
    }
    if ( imu < MAX_DEVICES )
    {
        return ( *i2c_write[imu] )(address, buffer, length );
    }
    else
    {
        return -MP_ENODEV;
    }
}

int tildagon_imu_read( uint8_t address, uint8_t length, uint8_t* buffer )
{
    if ( imu < MAX_DEVICES )
    {
        return ( *i2c_read[imu] )(address, buffer, length );
    }
    else
    {
        return -MP_ENODEV;
    }
}

static inline bool tildagon_imu_compass_available( void )
{
    return ( compass_readptr != NULL && job_handle[IMU_GROUP_COMPASS] >= 0 );
}

void tildagon_imu_register_compass( int compass_job_handle, sensorfuncptr_t compass_read )
{
    compass_readptr = compass_read;
    job_handle[IMU_GROUP_COMPASS] = compass_job_handle;

    xSemaphoreTake( imu_sample_state_mutex, portMAX_DELAY );
    xEventGroupClearBits( imu_sample_events,
                          IMU_SAMPLE_VALID_BIT(IMU_GROUP_COMPASS) |
                          IMU_SAMPLE_TIMEOUT_LOGGED_BIT(IMU_GROUP_COMPASS) );
    xEventGroupSetBits( imu_sample_events, IMU_SAMPLE_OFF_BIT(IMU_GROUP_COMPASS) );
    xSemaphoreGive( imu_sample_state_mutex );

    if ( compass_job_handle >= 0 &&
         !tildagon_i2c_mgr_set_notify( compass_job_handle, tildagon_imu_compass_notify ) )
    {
        ESP_LOGW( TAG, "failed to register compass sample notification" );
    }
}

void tildagon_imu_compass_read( float* x, float*y, float*z )
{
    *x = 0.0F;
    *y = 0.0F;
    *z = 0.0F;

    if (tildagon_imu_compass_available() )
    {
        tildagon_imu_ensure_active( IMU_GROUP_COMPASS, IMU_UPDATE_FAST_PERIOD_MS );
        if ( tildagon_imu_wait_for_sample( IMU_GROUP_COMPASS ) )
        {
            compass_readptr( x, y, z );
        }
    }
}

bool tildagon_imu_set_period( imu_group_t group, uint16_t period_ms, bool force )
{
    if ( (unsigned)group >= IMU_NUM_GROUPS || job_handle[group] < 0 )
    {
        return false;
    }
    xSemaphoreTake( imu_sample_state_mutex, portMAX_DELAY );

    uint16_t old_period = tildagon_i2c_mgr_get_period( job_handle[group] );
    if ( !tildagon_i2c_mgr_set_period( job_handle[group], period_ms, force ) )
    {
        xSemaphoreGive( imu_sample_state_mutex );
        return false;
    }

    uint16_t effective_period = tildagon_i2c_mgr_get_period( job_handle[group] );
    const EventBits_t sample_bit = IMU_SAMPLE_VALID_BIT(group);
    const EventBits_t off_bit = IMU_SAMPLE_OFF_BIT(group);
    const EventBits_t logged_bit = IMU_SAMPLE_TIMEOUT_LOGGED_BIT(group);
    if ( effective_period == TILDAGON_I2C_MGR_PERIOD_OFF ||
         old_period == TILDAGON_I2C_MGR_PERIOD_OFF )
    {
        xEventGroupClearBits( imu_sample_events, sample_bit | logged_bit );
    }
    if ( effective_period == TILDAGON_I2C_MGR_PERIOD_OFF )
    {
        xEventGroupSetBits( imu_sample_events, off_bit );
    }
    else
    {
        xEventGroupClearBits( imu_sample_events, off_bit );
    }
    xSemaphoreGive( imu_sample_state_mutex );

    if ( group == IMU_GROUP_ACCEL_GYRO && imu < MAX_DEVICES )
    {
        if ( effective_period != TILDAGON_I2C_MGR_PERIOD_OFF &&
             set_accel_gyro_period[imu]( effective_period ) != ESP_OK )
        {
            return false;
        }
    }
    return true;
}

uint16_t tildagon_imu_get_period( imu_group_t group )
{
    if ( (unsigned)group >= IMU_NUM_GROUPS || job_handle[group] < 0 )
    {
        return TILDAGON_IMU_PERIOD_OFF;
    }
    return tildagon_i2c_mgr_get_period( job_handle[group] );
}
