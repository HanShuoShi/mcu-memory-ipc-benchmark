/* ESP32-S31 实机测试入口：与 ESP32-S3 版使用同一组实现、用例、种子和缩放。
 * 按实现 × 内存域逐个跑完整用例，输出 JSONL。 */
#include "bench.h"
#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_psram.h"
#include "esp_system.h"

typedef struct { const char* name; size_t pool; int external; } Job;

static const char* k_impls[] = {
    "tlsf_v2", "tlsf_of", "multiheap", "memsuite", "seg", "chain", "bitmap",
    "halfit", "rtthread", "rtthread_of", "libc", "fr4_64", "fr5"
};
/* PSRAM 段只跑代表实现，控制整轮时长 */
static const char* k_impls_ext[] = { "tlsf_v2", "multiheap", "seg", "fr5" };

static void run_job(const Job* j)
{
    const Bench_Ops* ops = bench_find(j->name);
    if (!ops) {
        printf("{\"case\":\"skip\",\"impl\":\"%s\",\"reason\":\"not_built\"}\n", j->name);
        return;
    }
    printf("{\"case\":\"begin\",\"impl\":\"%s\",\"pool\":%u,\"external\":%d,"
           "\"free_int\":%u,\"free_ext\":%u}\n",
           j->name, (unsigned)j->pool, j->external,
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    fflush(stdout);
    (void)bench_run_suite(ops, j->pool, "all", j->external);
    fflush(stdout);
}

void app_main(void)
{
    int has_psram = esp_psram_is_initialized();
    size_t pool_int = 64 * 1024;

    /* sdkconfig 已关闭任务看门狗与中断看门狗，长用例不会被复位。 */
    vTaskDelay(pdMS_TO_TICKS(200));

    printf("{\"meta\":1,\"platform\":\"%s\",\"compiler\":\"%s\",\"psram\":%d,"
           "\"free_int\":%u,\"free_ext\":%u,\"cycles_per_ns_x1000\":%d,\"iters\":1}\n",
           port_platform_name(), port_compiler(), has_psram,
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
           (int)(port_cycles_per_ns() * 1000.0));
    fflush(stdout);

    for (unsigned i = 0; i < sizeof(k_impls) / sizeof(k_impls[0]); i++) {
        Job j;
        j.name = k_impls[i];
        j.pool = pool_int;
        j.external = 0;
        run_job(&j);
        vTaskDelay(pdMS_TO_TICKS(50));
    }

    if (has_psram) {
        for (unsigned i = 0; i < sizeof(k_impls_ext) / sizeof(k_impls_ext[0]); i++) {
            Job j;
            j.name = k_impls_ext[i];
            j.pool = 1024 * 1024;
            j.external = 1;
            run_job(&j);
            vTaskDelay(pdMS_TO_TICKS(50));
        }
    }

    printf("{\"case\":\"done\"}\n");
    fflush(stdout);
}
