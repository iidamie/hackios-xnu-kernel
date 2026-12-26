/* SPDX-License-Identifier: MIT */
#ifndef ACE6_ADSP_PMIC_H
#define ACE6_ADSP_PMIC_H

#include "../power/Ace6BatteryRead.h"

bool ace6_adsp_pmic_start(bool subscribe_usb);
void ace6_adsp_pmic_stop(void);
int ace6_adsp_pmic_send(unsigned query);
int ace6_adsp_pmic_result(int32_t *value);
bool ace6_adsp_pmic_take_usb_notice(bool *connected);
void ace6_adsp_pmic_reconnect(void);

#endif
