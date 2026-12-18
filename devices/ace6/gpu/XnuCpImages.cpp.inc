/* SPDX-License-Identifier: MIT */
extern "C" int hakios_ace6_gpu_cp_images(const uint8_t **sqe,size_t *sn,const uint8_t **aqe,size_t *an);
extern "C" int hakios_ace6_gpu_cp_images(const uint8_t **sqe,size_t *sn,const uint8_t **aqe,size_t *an)
{if(!sqe||!sn||!aqe||!an)return -1;*sqe=ace6_fw_sqe;*sn=sizeof ace6_fw_sqe;*aqe=ace6_fw_aqe;*an=sizeof ace6_fw_aqe;return 0;}
