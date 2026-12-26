/* SPDX-License-Identifier: MIT */
#ifndef ACE6_ADSP_PMIC_H
#define ACE6_ADSP_PMIC_H

#include "../power/Ace6BatteryRead.h"

bool ace6_adsp_pmic_start(void);
void ace6_adsp_pmic_stop(void);
int ace6_adsp_pmic_send(unsigned query);
int ace6_adsp_pmic_result(int32_t *value);
void ace6_adsp_pmic_reconnect(void);

#endif
