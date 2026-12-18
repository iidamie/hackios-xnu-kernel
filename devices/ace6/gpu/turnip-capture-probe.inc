/* SPDX-License-Identifier: MIT */
static int capture_fill(PFN_vkGetDeviceProcAddr gdpa,VkDevice d,VkQueue queue,
 uint32_t family,const VkPhysicalDeviceMemoryProperties &mem,bool execute=false){
#define ACE6_PROC(name) auto name=reinterpret_cast<PFN_##name>(gdpa(d,#name));if(!name)return fail(#name,-1)
 ACE6_PROC(vkCreateBuffer);ACE6_PROC(vkGetBufferMemoryRequirements);ACE6_PROC(vkAllocateMemory);
 ACE6_PROC(vkBindBufferMemory);ACE6_PROC(vkCreateCommandPool);ACE6_PROC(vkAllocateCommandBuffers);
 ACE6_PROC(vkBeginCommandBuffer);ACE6_PROC(vkCmdFillBuffer);ACE6_PROC(vkEndCommandBuffer);
 ACE6_PROC(vkCreateFence);ACE6_PROC(vkQueueSubmit);ACE6_PROC(vkDestroyFence);
 ACE6_PROC(vkWaitForFences);ACE6_PROC(vkGetFenceStatus);ACE6_PROC(vkMapMemory);ACE6_PROC(vkUnmapMemory);ACE6_PROC(vkInvalidateMappedMemoryRanges);
 ACE6_PROC(vkDestroyCommandPool);ACE6_PROC(vkDestroyBuffer);ACE6_PROC(vkFreeMemory);
#undef ACE6_PROC
 VkBufferCreateInfo bi{};bi.sType=VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;bi.size=65536;
 bi.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT|VK_BUFFER_USAGE_TRANSFER_SRC_BIT;bi.sharingMode=VK_SHARING_MODE_EXCLUSIVE;
 VkBuffer buffer=VK_NULL_HANDLE;VkResult s=vkCreateBuffer(d,&bi,nullptr,&buffer);if(s)return fail("capture-buffer",s);
 VkMemoryRequirements req{};vkGetBufferMemoryRequirements(d,buffer,&req);uint32_t type=0;
 while(type<mem.memoryTypeCount&&(!(req.memoryTypeBits&(1u<<type))||(execute&&!(mem.memoryTypes[type].propertyFlags&VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT))))++type;
 if(type==mem.memoryTypeCount)return fail("capture-memory-type",-1);
 VkMemoryAllocateInfo ai{};ai.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;ai.allocationSize=req.size;ai.memoryTypeIndex=type;
 VkDeviceMemory memory=VK_NULL_HANDLE;s=vkAllocateMemory(d,&ai,nullptr,&memory);if(s)return fail("capture-allocate",s);
 s=vkBindBufferMemory(d,buffer,memory,0);if(s)return fail("capture-bind",s);
 VkCommandPoolCreateInfo pi{};pi.sType=VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;pi.queueFamilyIndex=family;
 VkCommandPool pool=VK_NULL_HANDLE;s=vkCreateCommandPool(d,&pi,nullptr,&pool);if(s)return fail("capture-pool",s);
 VkCommandBufferAllocateInfo ca{};ca.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;ca.commandPool=pool;
 ca.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;ca.commandBufferCount=1;VkCommandBuffer command=VK_NULL_HANDLE;
 s=vkAllocateCommandBuffers(d,&ca,&command);if(s)return fail("capture-command",s);
 VkCommandBufferBeginInfo begin{};begin.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
 s=vkBeginCommandBuffer(command,&begin);if(s)return fail("capture-begin",s);
 vkCmdFillBuffer(command,buffer,4096,16384,0x6ace0120);
 s=vkEndCommandBuffer(command);if(s)return fail("capture-end",s);
 VkFenceCreateInfo fi{};fi.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;VkFence fence=VK_NULL_HANDLE;
 s=vkCreateFence(d,&fi,nullptr,&fence);if(s)return fail("capture-fence",s);
 VkSubmitInfo submit{};submit.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO;submit.commandBufferCount=1;submit.pCommandBuffers=&command;
 s=vkQueueSubmit(queue,1,&submit,fence);
 if(execute){
  std::printf("ACE6 TURNIP FILL SUBMIT status=%d offset=4096 bytes=16384 pattern=6ace0120\n",s);
  if(s)return fail("fill-submit",s);
  s=vkWaitForFences(d,1,&fence,VK_TRUE,5000000000ULL);if(s)return fail("fill-wait",s);
  s=vkGetFenceStatus(d,fence);if(s)return fail("fill-fence",s);
  void *mapped=nullptr;s=vkMapMemory(d,memory,0,65536,0,&mapped);if(s||!mapped)return fail("fill-map",s?s:-1);
  VkMappedMemoryRange range{};range.sType=VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;range.memory=memory;range.size=VK_WHOLE_SIZE;
  s=vkInvalidateMappedMemoryRanges(d,1,&range);if(s)return fail("fill-invalidate",s);
  const auto *p=static_cast<const volatile uint32_t *>(mapped);uint64_t fnv=0xcbf29ce484222325ULL;
  for(unsigned n=0;n<65536/4;++n){const uint32_t v=p[n],want=n>=1024&&n<5120?0x6ace0120:0;if(v!=want)return fail("fill-content",int(n));for(unsigned j=0;j<4;++j)fnv=(fnv^((v>>(j*8))&255))*0x100000001b3ULL;}
  vkUnmapMemory(d,memory);std::printf("ACE6 TURNIP FILL READBACK bytes=65536 filled=16384 guards=49152 fnv=%llx\n",(unsigned long long)fnv);
 }else{
  std::printf("ACE6 TURNIP CAPTURE SUBMIT status=%d offset=4096 bytes=16384 pattern=6ace0120\n",s);
 }
 vkDestroyFence(d,fence,nullptr);vkDestroyCommandPool(d,pool,nullptr);
 vkDestroyBuffer(d,buffer,nullptr);vkFreeMemory(d,memory,nullptr);
 return execute?0:(s==VK_ERROR_DEVICE_LOST?0:fail("capture-expected-refusal",s));
}
