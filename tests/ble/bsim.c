// SPDX-License-Identifier: MIT
#include <zephyr/kernel.h>
#include <zephyr/settings/settings.h>
#include <drivers/behavior.h>

#if IS_ENABLED(CONFIG_SETTINGS_NONE)
// Without BT_SETTINGS, ZMK registers its advertising and split handlers
// before settings initialization. Initialize the empty registry first.
SYS_INIT(settings_subsys_init, APPLICATION, 40);
#endif

#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_LOCAL_IDS)
// ZMK 1e342d5 assigns IDs during settings_load(), but declares its entries
// const. The nrf52_bsim host linker then puts the whole table in read-only
// memory. A writable, zero-length contribution restores ITERABLE_SECTION_RAM
// semantics without registering a dummy behavior or changing table indices.
static STRUCT_SECTION_ITERABLE_ARRAY(zmk_behavior_local_id_map, hall_bsim_ram, 0);
#endif
