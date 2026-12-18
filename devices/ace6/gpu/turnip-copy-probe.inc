/* SPDX-License-Identifier: MIT */
static uint32_t copy_pattern(unsigned word){return 0xa6c00000u^(word*0x9e3779b9u);}
static int copy_probe(PFN_vkGetDeviceProcAddr gdpa,VkDevice d,VkQueue queue,uint32_t family,
 const VkPhysicalDeviceMemoryProperties &mem,bool execute){
#define COPY_PROC(name) auto name=reinterpret_cast<PFN_##name>(gdpa(d,#name));if(!name)return fail(#name,-1)
 COPY_PROC(vkCreateBuffer);COPY_PROC(vkDestroyBuffer);COPY_PROC(vkGetBufferMemoryRequirements);
 COPY_PROC(vkAllocateMemory);COPY_PROC(vkFreeMemory);COPY_PROC(vkBindBufferMemory);
 COPY_PROC(vkMapMemory);COPY_PROC(vkUnmapMemory);COPY_PROC(vkFlushMappedMemoryRanges);COPY_PROC(vkInvalidateMappedMemoryRanges);
 COPY_PROC(vkCreateCommandPool);COPY_PROC(vkDestroyCommandPool);COPY_PROC(vkAllocateCommandBuffers);
 COPY_PROC(vkBeginCommandBuffer);COPY_PROC(vkCmdCopyBuffer);COPY_PROC(vkEndCommandBuffer);
 COPY_PROC(vkCreateFence);COPY_PROC(vkDestroyFence);COPY_PROC(vkQueueSubmit);COPY_PROC(vkWaitForFences);COPY_PROC(vkGetFenceStatus);
#undef COPY_PROC
 VkBuffer buffers[2]{};VkDeviceMemory memories[2]{};
 for(unsigned n=0;n<2;++n){
  VkBufferCreateInfo bi{};bi.sType=VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;bi.size=65536;bi.usage=VK_BUFFER_USAGE_TRANSFER_SRC_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT;bi.sharingMode=VK_SHARING_MODE_EXCLUSIVE;
  VkResult s=vkCreateBuffer(d,&bi,nullptr,&buffers[n]);if(s)return fail("copy-buffer",s);
  VkMemoryRequirements req{};vkGetBufferMemoryRequirements(d,buffers[n],&req);uint32_t type=0;
  while(type<mem.memoryTypeCount&&(!(req.memoryTypeBits&(1u<<type))||!(mem.memoryTypes[type].propertyFlags&VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)))++type;
  if(type==mem.memoryTypeCount)return fail("copy-memory-type",-1);
  VkMemoryAllocateInfo ai{};ai.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;ai.allocationSize=req.size;ai.memoryTypeIndex=type;
  s=vkAllocateMemory(d,&ai,nullptr,&memories[n]);if(s)return fail("copy-memory",s);
  s=vkBindBufferMemory(d,buffers[n],memories[n],0);if(s)return fail("copy-bind",s);
 }
 void *source=nullptr;VkResult s=vkMapMemory(d,memories[0],0,65536,0,&source);if(s||!source)return fail("copy-source-map",s?s:-1);
 auto *input=static_cast<volatile uint32_t *>(source);for(unsigned n=0;n<65536/4;++n)input[n]=n>=1024&&n<5120?copy_pattern(n-1024):0;
 VkMappedMemoryRange range{};range.sType=VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;range.memory=memories[0];range.size=VK_WHOLE_SIZE;
 s=vkFlushMappedMemoryRanges(d,1,&range);if(s)return fail("copy-source-flush",s);vkUnmapMemory(d,memories[0]);
 VkCommandPoolCreateInfo pi{};pi.sType=VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;pi.queueFamilyIndex=family;
 VkCommandPool pool=VK_NULL_HANDLE;s=vkCreateCommandPool(d,&pi,nullptr,&pool);if(s)return fail("copy-pool",s);
 VkCommandBufferAllocateInfo ca{};ca.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;ca.commandPool=pool;ca.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;ca.commandBufferCount=1;
 VkCommandBuffer command=VK_NULL_HANDLE;s=vkAllocateCommandBuffers(d,&ca,&command);if(s)return fail("copy-command",s);
 VkCommandBufferBeginInfo begin{};begin.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
 s=vkBeginCommandBuffer(command,&begin);if(s)return fail("copy-begin",s);
 VkBufferCopy region{4096,8192,16384};vkCmdCopyBuffer(command,buffers[0],buffers[1],1,&region);
 s=vkEndCommandBuffer(command);if(s)return fail("copy-end",s);
 VkFenceCreateInfo fi{};fi.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;VkFence fence=VK_NULL_HANDLE;s=vkCreateFence(d,&fi,nullptr,&fence);if(s)return fail("copy-fence",s);
 VkSubmitInfo submit{};submit.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO;submit.commandBufferCount=1;submit.pCommandBuffers=&command;s=vkQueueSubmit(queue,1,&submit,fence);
 std::printf("ACE6 TURNIP COPY SUBMIT status=%d src=4096 dst=8192 bytes=16384 execute=%u\n",s,execute?1u:0u);
 if(execute){
  if(s)return fail("copy-submit",s);s=vkWaitForFences(d,1,&fence,VK_TRUE,5000000000ULL);if(s)return fail("copy-wait",s);s=vkGetFenceStatus(d,fence);if(s)return fail("copy-fence-status",s);
  for(unsigned b=0;b<2;++b){void *mapped=nullptr;s=vkMapMemory(d,memories[b],0,65536,0,&mapped);if(s||!mapped)return fail("copy-result-map",s?s:-1);
   range.memory=memories[b];s=vkInvalidateMappedMemoryRanges(d,1,&range);if(s)return fail("copy-invalidate",s);
   const auto *p=static_cast<const volatile uint32_t *>(mapped);const unsigned start=b?2048:1024;uint64_t hash=0xcbf29ce484222325ULL;
   for(unsigned n=0;n<65536/4;++n){const uint32_t v=p[n],want=n>=start&&n<start+4096?copy_pattern(n-start):0;if(v!=want)return fail(b?"copy-destination-content":"copy-source-content",int(n));for(unsigned k=0;k<4;++k)hash=(hash^((v>>(k*8))&255))*0x100000001b3ULL;}
   vkUnmapMemory(d,memories[b]);std::printf("ACE6 TURNIP COPY READBACK buffer=%u bytes=65536 fnv=%llx\n",b,(unsigned long long)hash);
  }
 }else if(s!=VK_ERROR_DEVICE_LOST)return fail("copy-expected-refusal",s);
 vkDestroyFence(d,fence,nullptr);vkDestroyCommandPool(d,pool,nullptr);for(unsigned n=0;n<2;++n){vkDestroyBuffer(d,buffers[n],nullptr);vkFreeMemory(d,memories[n],nullptr);}return 0;
}
