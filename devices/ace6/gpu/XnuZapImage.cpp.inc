/* SPDX-License-Identifier: MIT */
extern "C" int hakios_ace6_gpu_zap_image(const uint8_t **bytes,size_t *length);
extern "C" int hakios_ace6_gpu_zap_image(const uint8_t **bytes,size_t *length)
{
 if(!bytes||!length)return -1;
 *bytes=ace6_fw_zap;*length=sizeof ace6_fw_zap;return 0;
}
