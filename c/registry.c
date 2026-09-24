#include "internal.h"

#include <stdatomic.h>

static atomic_flag registry_lock = ATOMIC_FLAG_INIT;

void tlps_registry_lock(void)
{
    while (atomic_flag_test_and_set_explicit(&registry_lock,
                                             memory_order_acquire))
    {
    }
}

void tlps_registry_unlock(void)
{
    atomic_flag_clear_explicit(&registry_lock, memory_order_release);
}
