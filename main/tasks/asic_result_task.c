#include <lwip/tcpip.h>

#include "system.h"
#include "work_queue.h"
#include "serial.h"
#include <string.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs_config.h"
#include "utils.h"
#include "stratum_task.h"
#include "hashrate_monitor_task.h"
#include "asic.h"
#include "asic_work.h"
#include <inttypes.h>
#if CONFIG_BM1370_FIXED_JOBS
#include "bm1370_jobs.h"
#endif

static const char *TAG = "asic_result";
// Only this task reads results, so the filter needs no lock.
static asic_share_filter share_filter;

void ASIC_result_task(void *pvParameters)
{
    GlobalState *GLOBAL_STATE = (GlobalState *)pvParameters;

    while (1)
    {
        // Check if ASIC is initialized before trying to process work
        if (!GLOBAL_STATE->ASIC_initalized) {
            vTaskDelay(100 / portTICK_PERIOD_MS);
            continue;
        }
        
        //task_result *asic_result = (*GLOBAL_STATE->ASIC_functions.receive_result_fn)(GLOBAL_STATE);
        task_result *asic_result = ASIC_process_work(GLOBAL_STATE);

        if (asic_result == NULL)
        {
            continue;
        }

        if (asic_result->register_type != REGISTER_INVALID) {
            hashrate_monitor_register_read(GLOBAL_STATE, asic_result->register_type, asic_result->asic_nr, asic_result->value);
            continue;
        }

        uint8_t job_id = asic_result->job_id;

        bm_job *active_job;
#if CONFIG_BM1370_FIXED_JOBS
        bm1370_job_snapshot saved;
        if (ASIC_uses_fixed_jobs(GLOBAL_STATE)) {
            if (!bm1370_jobs_read(job_id, &saved)) {
                ESP_LOGW(TAG, "Invalid job nonce found, 0x%02X", job_id);
                continue;
            }
            active_job = &saved.job;
            asic_result->rolled_version = mining_rolled_version(active_job, asic_result->rolled_version);
        } else
#endif
        {
            if (GLOBAL_STATE->valid_jobs[job_id] == 0)
            {
                ESP_LOGW(TAG, "Invalid job nonce found, 0x%02X", job_id);
                continue;
            }

            active_job = GLOBAL_STATE->ASIC_TASK_MODULE.active_jobs[job_id];
        }
        // check the nonce difficulty
        double nonce_diff = test_nonce_value(active_job, asic_result->nonce, asic_result->rolled_version);
        // On a young chain the network difficulty can be below the pool's: a nonce that
        // solves the block is always sent, or the block would be lost.
        const bool submit = nonce_diff >= active_job->pool_diff || nonce_diff >= networkDifficulty(active_job->target);
        if (submit &&
            !asic_share_filter_first(&share_filter, asic_result->nonce, asic_result->rolled_version)) {
            // A narrow version mask (0000e000 on some LCC pools) makes the BM1370 report
            // the same nonce again, and a resent job repeats the same work: the pool
            // would reject the copy as a duplicate.
            ESP_LOGI(TAG, "Duplicate result skipped: job %02X nonce %08" PRIX32, job_id, asic_result->nonce);
            continue;
        }

#if CONFIG_BM1370_FIXED_JOBS
        if (ASIC_uses_fixed_jobs(GLOBAL_STATE) && submit) {
            bm1370_jobs_lock();
            int queued = GLOBAL_STATE->transport ? bm1370_jobs_queue_share_locked(
                &saved, asic_result->nonce, mining_submit_version_bits(active_job, asic_result->rolled_version)) : 0;
            bm1370_jobs_unlock();
            if (queued <= 0) {
                if (queued == 0) ESP_LOGI("job_store", "Discarded stale result before submission (diff %.1f)", nonce_diff);
                else ESP_LOGW("job_store", "Pending share queue full, result dropped (diff %.1f)", nonce_diff);
                // The hash is real work: it still counts for the best difficulty,
                // but an unsubmitted nonce can never be a found block.
                SYSTEM_notify_unsubmitted_nonce(GLOBAL_STATE, nonce_diff);
                continue;
            }
        }
#endif
        ESP_LOGI(TAG, "ID: %s, ASIC nr: %d, ver: %08" PRIX32 " Nonce %08" PRIX32 " diff %.1f of %ld.",
                 active_job->jobid, asic_result->asic_nr, asic_result->rolled_version,
                 asic_result->nonce, nonce_diff, active_job->pool_diff);

        if (!ASIC_uses_fixed_jobs(GLOBAL_STATE) && submit)
        {
            char * user = GLOBAL_STATE->SYSTEM_MODULE.is_using_fallback ? GLOBAL_STATE->SYSTEM_MODULE.fallback_pool_user : GLOBAL_STATE->SYSTEM_MODULE.pool_user;
            char logged_job_id[33];
            snprintf(logged_job_id, sizeof(logged_job_id), "%s", active_job->jobid);
            const int submit_id = GLOBAL_STATE->send_uid++;
            const int64_t submit_time_us = esp_timer_get_time();
            int ret = STRATUM_V1_submit_share(
                GLOBAL_STATE->transport,
                submit_id,
                user,
                active_job->jobid,
                active_job->extranonce2,
                active_job->ntime,
                asic_result->nonce,
                mining_submit_version_bits(active_job, asic_result->rolled_version));

            if (ret > 0) {
                ESP_LOGI(TAG, "Share id=%d job=%.32s sent_ms=%lld",
                         submit_id, logged_job_id, (long long)(submit_time_us / 1000));
            }
            if (ret < 0) {
                ESP_LOGI(TAG, "Unable to write share to socket. Closing connection. Ret: %d (errno %d: %s)", ret, errno, strerror(errno));
                stratum_close_connection(GLOBAL_STATE);
            }
        }

        SYSTEM_notify_found_nonce(GLOBAL_STATE, nonce_diff, active_job->target);
    }
}
