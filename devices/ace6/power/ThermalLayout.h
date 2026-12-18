// SPDX-License-Identifier: MIT
// Generated from the Ace6 runtime FDT by audit-thermal-v54.py.
#ifndef ACE6_THERMAL_LAYOUT_H
#define ACE6_THERMAL_LAYOUT_H
#include <stdint.h>
struct at_block_layout {uint64_t tm,srot;unsigned count;};
static const struct at_block_layout at_layout[]={
 {0xc228000,0xc222000,15},
 {0xc229000,0xc223000,7},
 {0xc22a000,0xc224000,16},
 {0xc22b000,0xc225000,9},
};
struct at_sensor_layout {unsigned block,sensor;const char *name;};
static const struct at_sensor_layout at_sensors[]={
 {0,0,"aoss-0"},
 {0,1,"cpu-0-0-0"},
 {0,2,"cpu-0-0-1"},
 {0,3,"cpu-0-1-0"},
 {0,4,"cpu-0-1-1"},
 {0,5,"cpu-0-2-0"},
 {0,6,"cpu-0-2-1"},
 {0,7,"cpu-0-3-0"},
 {0,8,"cpu-0-3-1"},
 {0,9,"cpu-0-4-0"},
 {0,10,"cpu-0-4-1"},
 {0,11,"cpu-0-5-0"},
 {0,12,"cpu-0-5-1"},
 {0,13,"cpuss-0-0"},
 {0,14,"cpuss-0-1"},
 {1,0,"aoss-1"},
 {1,1,"cpu-1-0-0"},
 {1,2,"cpu-1-0-1"},
 {1,3,"cpu-1-1-0"},
 {1,4,"cpu-1-1-1"},
 {1,5,"cpuss-1-0"},
 {1,6,"cpuss-1-1"},
 {2,0,"aoss-2"},
 {2,1,"gpuss-0"},
 {2,2,"gpuss-1"},
 {2,3,"gpuss-2"},
 {2,4,"gpuss-3"},
 {2,5,"gpuss-4"},
 {2,6,"gpuss-5"},
 {2,7,"gpuss-6"},
 {2,8,"gpuss-7"},
 {2,9,"mdmss-0"},
 {2,10,"mdmss-1"},
 {2,11,"mdmss-2"},
 {2,12,"mdmss-3"},
 {2,13,"camera-0"},
 {2,14,"camera-1"},
 {2,15,"video"},
 {3,0,"aoss-3"},
 {3,1,"nsphvx-0"},
 {3,2,"nsphvx-1"},
 {3,3,"nsphvx-2"},
 {3,4,"nsphmx-0"},
 {3,5,"nsphmx-1"},
 {3,6,"nsphmx-2"},
 {3,7,"nsphmx-3"},
 {3,8,"ddr"},
};
#define AT_SENSOR_COUNT 47
#endif
