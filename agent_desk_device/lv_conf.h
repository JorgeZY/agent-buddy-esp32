#define LV_COLOR_DEPTH 16
/* Keep the simulator's AGENT_SIM_DEVICE_LIMITS build in sync with this pool. */
#define LV_MEM_SIZE (320U * 1024U)
#define LV_MEM_POOL_INCLUDE "esp_heap_caps.h"
#define LV_MEM_POOL_ALLOC(size) heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#include "agent_lv_conf_common.h"
