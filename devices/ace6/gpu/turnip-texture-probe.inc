/* SPDX-License-Identifier: MIT */
static uint32_t texture_pixel(unsigned x,unsigned y,unsigned seed){
 return ((x*17+seed*23)&255)|(((y*19+seed*31)&255)<<8)|((((x^y)*13+seed*7)&255)<<16)|0xff000000u;
}
struct Ace6ProbeTexture {
 VkImage image=VK_NULL_HANDLE;VkDeviceMemory memory=VK_NULL_HANDLE;VkImageView view=VK_NULL_HANDLE;
 VkSampler sampler=VK_NULL_HANDLE;VkDescriptorSetLayout layout=VK_NULL_HANDLE;VkDescriptorPool pool=VK_NULL_HANDLE;VkDescriptorSet set=VK_NULL_HANDLE;
 int prepare(PFN_vkGetDeviceProcAddr gdpa,VkDevice d,const VkPhysicalDeviceMemoryProperties &mem,unsigned seed){
#define TEXTURE_PROC(name) auto name=reinterpret_cast<PFN_##name>(gdpa(d,#name));if(!name)return fail(#name,-1)
  TEXTURE_PROC(vkCreateImage);TEXTURE_PROC(vkGetImageMemoryRequirements);TEXTURE_PROC(vkAllocateMemory);TEXTURE_PROC(vkBindImageMemory);
  TEXTURE_PROC(vkGetImageSubresourceLayout);TEXTURE_PROC(vkMapMemory);TEXTURE_PROC(vkFlushMappedMemoryRanges);TEXTURE_PROC(vkUnmapMemory);
  TEXTURE_PROC(vkCreateImageView);TEXTURE_PROC(vkCreateSampler);TEXTURE_PROC(vkCreateDescriptorSetLayout);TEXTURE_PROC(vkCreateDescriptorPool);TEXTURE_PROC(vkAllocateDescriptorSets);TEXTURE_PROC(vkUpdateDescriptorSets);
#undef TEXTURE_PROC
  VkImageCreateInfo ii{};ii.sType=VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;ii.imageType=VK_IMAGE_TYPE_2D;ii.format=VK_FORMAT_R8G8B8A8_UNORM;ii.extent={16,16,1};ii.mipLevels=1;ii.arrayLayers=1;ii.samples=VK_SAMPLE_COUNT_1_BIT;ii.tiling=VK_IMAGE_TILING_LINEAR;ii.usage=VK_IMAGE_USAGE_SAMPLED_BIT;ii.sharingMode=VK_SHARING_MODE_EXCLUSIVE;ii.initialLayout=VK_IMAGE_LAYOUT_PREINITIALIZED;
  VkResult s=vkCreateImage(d,&ii,nullptr,&image);if(s)return fail("texture-image",s);VkMemoryRequirements req{};vkGetImageMemoryRequirements(d,image,&req);
  uint32_t type=0;while(type<mem.memoryTypeCount&&(!(req.memoryTypeBits&(1u<<type))||!(mem.memoryTypes[type].propertyFlags&VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)))++type;if(type==mem.memoryTypeCount)return fail("texture-memory-type",-1);
  VkMemoryAllocateInfo ai{};ai.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;ai.allocationSize=req.size;ai.memoryTypeIndex=type;s=vkAllocateMemory(d,&ai,nullptr,&memory);if(s)return fail("texture-memory",s);s=vkBindImageMemory(d,image,memory,0);if(s)return fail("texture-bind",s);
  VkImageSubresource sub{VK_IMAGE_ASPECT_COLOR_BIT,0,0};VkSubresourceLayout shape{};vkGetImageSubresourceLayout(d,image,&sub,&shape);if(shape.rowPitch<64||shape.offset>req.size||shape.rowPitch*15+64>req.size-shape.offset)return fail("texture-layout",-1);
  void *mapped=nullptr;s=vkMapMemory(d,memory,0,req.size,0,&mapped);if(s||!mapped)return fail("texture-map",s?s:-1);std::memset(mapped,0,req.size);
  for(unsigned y=0;y<16;++y)for(unsigned x=0;x<16;++x){const uint32_t v=texture_pixel(x,y,seed);std::memcpy(static_cast<unsigned char *>(mapped)+shape.offset+y*shape.rowPitch+x*4,&v,4);}
  VkMappedMemoryRange range{};range.sType=VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;range.memory=memory;range.size=VK_WHOLE_SIZE;s=vkFlushMappedMemoryRanges(d,1,&range);if(s)return fail("texture-flush",s);vkUnmapMemory(d,memory);
  VkImageViewCreateInfo vi{};vi.sType=VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;vi.image=image;vi.viewType=VK_IMAGE_VIEW_TYPE_2D;vi.format=ii.format;vi.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};s=vkCreateImageView(d,&vi,nullptr,&view);if(s)return fail("texture-view",s);
  VkSamplerCreateInfo si{};si.sType=VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;si.magFilter=VK_FILTER_NEAREST;si.minFilter=VK_FILTER_NEAREST;si.mipmapMode=VK_SAMPLER_MIPMAP_MODE_NEAREST;si.addressModeU=si.addressModeV=si.addressModeW=VK_SAMPLER_ADDRESS_MODE_REPEAT;si.maxLod=0;s=vkCreateSampler(d,&si,nullptr,&sampler);if(s)return fail("texture-sampler",s);
  VkDescriptorSetLayoutBinding binding{0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr};VkDescriptorSetLayoutCreateInfo li{};li.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;li.bindingCount=1;li.pBindings=&binding;s=vkCreateDescriptorSetLayout(d,&li,nullptr,&layout);if(s)return fail("texture-set-layout",s);
  VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1};VkDescriptorPoolCreateInfo pi{};pi.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;pi.maxSets=1;pi.poolSizeCount=1;pi.pPoolSizes=&size;s=vkCreateDescriptorPool(d,&pi,nullptr,&pool);if(s)return fail("texture-pool",s);
  VkDescriptorSetAllocateInfo di{};di.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;di.descriptorPool=pool;di.descriptorSetCount=1;di.pSetLayouts=&layout;s=vkAllocateDescriptorSets(d,&di,&set);if(s)return fail("texture-set",s);
  VkDescriptorImageInfo info{sampler,view,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};VkWriteDescriptorSet write{};write.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;write.dstSet=set;write.dstBinding=0;write.descriptorCount=1;write.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;write.pImageInfo=&info;vkUpdateDescriptorSets(d,1,&write,0,nullptr);
  std::printf("ACE6 TEXTURE UPLOAD seed=%u width=16 height=16 row-pitch=%llu\n",seed,(unsigned long long)shape.rowPitch);return 0;
 }
 void transition(PFN_vkGetDeviceProcAddr gdpa,VkDevice d,VkCommandBuffer command){
  auto barrier=reinterpret_cast<PFN_vkCmdPipelineBarrier>(gdpa(d,"vkCmdPipelineBarrier"));VkImageMemoryBarrier b{};b.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;b.srcAccessMask=VK_ACCESS_HOST_WRITE_BIT;b.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;b.oldLayout=VK_IMAGE_LAYOUT_PREINITIALIZED;b.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;b.image=image;b.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};barrier(command,VK_PIPELINE_STAGE_HOST_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,0,0,nullptr,0,nullptr,1,&b);
 }
 void bind(PFN_vkGetDeviceProcAddr gdpa,VkDevice d,VkCommandBuffer command,VkPipelineLayout pipeline){
  auto bind=reinterpret_cast<PFN_vkCmdBindDescriptorSets>(gdpa(d,"vkCmdBindDescriptorSets"));bind(command,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline,0,1,&set,0,nullptr);
 }
 void destroy(PFN_vkGetDeviceProcAddr gdpa,VkDevice d){
#define TEXTURE_DESTROY(name,object) reinterpret_cast<PFN_##name>(gdpa(d,#name))(d,object,nullptr)
  TEXTURE_DESTROY(vkDestroyDescriptorPool,pool);TEXTURE_DESTROY(vkDestroyDescriptorSetLayout,layout);TEXTURE_DESTROY(vkDestroySampler,sampler);TEXTURE_DESTROY(vkDestroyImageView,view);TEXTURE_DESTROY(vkDestroyImage,image);TEXTURE_DESTROY(vkFreeMemory,memory);
#undef TEXTURE_DESTROY
 }
};
