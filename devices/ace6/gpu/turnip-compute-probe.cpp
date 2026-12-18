/* SPDX-License-Identifier: MIT */
#define VK_NO_PROTOTYPES 1
#include <vulkan/vulkan_core.h>
#include <dlfcn.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>
#include "generated/SubgroupReductionSpirv.h"
#include "generated/DispatchArgumentsSpirv.h"
#include "generated/SubgroupReductionFinalSpirv.h"
#include "generated/SubgroupBallotShuffleSpirv.h"
#include "generated/StorageAtomicSpirv.h"
static int failed(const char *stage,int status=-1){
 std::printf("ACE6 COMPUTE FAILED stage=%s status=%d\n",stage,status);return 1;
}
static int run(){
 setenv("TU_DARWIN_SERVICE","Ace6NativeVmDiagnostic",1);
 setenv("TU_DARWIN_OPEN_TYPE","2",1);setenv("TU_DARWIN_BO_CACHE","0",1);
 setenv("MESA_SHADER_CACHE_DISABLE","true",1);
 void *lib=dlopen("/redwood/lib/libvulkan_freedreno.dylib",RTLD_NOW|RTLD_LOCAL);
 if(!lib)return failed("dlopen");
 auto gipa=reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(lib,"vkGetInstanceProcAddr"));
 if(!gipa)return failed("gipa");
 VkInstance instance=VK_NULL_HANDLE;
#define INSTANCE(name) auto name=reinterpret_cast<PFN_##name>(gipa(instance,#name));if(!name)return failed(#name)
#define OK(stage,expr) do {const VkResult result=(expr);if(result)return failed(stage,result);}while(0)
 INSTANCE(vkCreateInstance);
 VkApplicationInfo app{};app.sType=VK_STRUCTURE_TYPE_APPLICATION_INFO;app.apiVersion=VK_API_VERSION_1_1;
 app.pApplicationName="Ace6ComputeTransform";
 VkInstanceCreateInfo ii{};ii.sType=VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;ii.pApplicationInfo=&app;
 OK("instance",vkCreateInstance(&ii,nullptr,&instance));
 INSTANCE(vkEnumeratePhysicalDevices);INSTANCE(vkGetPhysicalDeviceProperties);
 INSTANCE(vkGetPhysicalDeviceProperties2);
 INSTANCE(vkGetPhysicalDeviceMemoryProperties);INSTANCE(vkGetPhysicalDeviceQueueFamilyProperties);
 INSTANCE(vkCreateDevice);INSTANCE(vkGetDeviceProcAddr);INSTANCE(vkDestroyInstance);
 uint32_t count=1;VkPhysicalDevice physical=VK_NULL_HANDLE;
 OK("physical",vkEnumeratePhysicalDevices(instance,&count,&physical));
 VkPhysicalDeviceProperties props{};vkGetPhysicalDeviceProperties(physical,&props);
 if(count!=1||props.vendorID!=0x5143||!strstr(props.deviceName,"830"))return failed("identity");
 VkPhysicalDeviceSubgroupProperties subgroup{};subgroup.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES;
 VkPhysicalDeviceProperties2 props2{};props2.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;props2.pNext=&subgroup;
 vkGetPhysicalDeviceProperties2(physical,&props2);
 if(!(subgroup.supportedStages&VK_SHADER_STAGE_COMPUTE_BIT)||
    !(subgroup.supportedOperations&VK_SUBGROUP_FEATURE_ARITHMETIC_BIT)||
    !(subgroup.supportedOperations&VK_SUBGROUP_FEATURE_BALLOT_BIT)||
    !(subgroup.supportedOperations&VK_SUBGROUP_FEATURE_SHUFFLE_BIT)||
    !(subgroup.supportedOperations&VK_SUBGROUP_FEATURE_SHUFFLE_RELATIVE_BIT)||
    subgroup.subgroupSize<2u||subgroup.subgroupSize>64u||64u%subgroup.subgroupSize||
    props.limits.maxComputeWorkGroupInvocations<64u||props.limits.maxComputeWorkGroupSize[0]<64u||
    props.limits.maxComputeSharedMemorySize<256u)return failed("subgroup-capability");
 std::printf("ACE6 COMPUTE SUBGROUP CAPABILITY PASS size=%u stages=%x operations=%x local=64 shared=256 arithmetic=1\n",
  subgroup.subgroupSize,subgroup.supportedStages,subgroup.supportedOperations);
 VkPhysicalDeviceMemoryProperties mem{};vkGetPhysicalDeviceMemoryProperties(physical,&mem);
 VkQueueFamilyProperties families[16]{};count=16;vkGetPhysicalDeviceQueueFamilyProperties(physical,&count,families);
 uint32_t family=0;while(family<count&&!(families[family].queueCount&&(families[family].queueFlags&VK_QUEUE_COMPUTE_BIT)))++family;
 if(family==count)return failed("compute-queue");
 float priority=1;VkDeviceQueueCreateInfo qi{};qi.sType=VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
 qi.queueFamilyIndex=family;qi.queueCount=1;qi.pQueuePriorities=&priority;
 VkDeviceCreateInfo di{};di.sType=VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;di.queueCreateInfoCount=1;di.pQueueCreateInfos=&qi;
 VkDevice d=VK_NULL_HANDLE;OK("device",vkCreateDevice(physical,&di,nullptr,&d));
#define DEVICE(name) auto name=reinterpret_cast<PFN_##name>(vkGetDeviceProcAddr(d,#name));if(!name)return failed(#name)
 DEVICE(vkGetDeviceQueue);DEVICE(vkDestroyDevice);DEVICE(vkCreateBuffer);DEVICE(vkDestroyBuffer);
 DEVICE(vkGetBufferMemoryRequirements);DEVICE(vkAllocateMemory);DEVICE(vkFreeMemory);DEVICE(vkBindBufferMemory);
 DEVICE(vkMapMemory);DEVICE(vkUnmapMemory);DEVICE(vkFlushMappedMemoryRanges);DEVICE(vkInvalidateMappedMemoryRanges);
 DEVICE(vkCreateDescriptorSetLayout);DEVICE(vkDestroyDescriptorSetLayout);DEVICE(vkCreateDescriptorPool);
 DEVICE(vkDestroyDescriptorPool);DEVICE(vkAllocateDescriptorSets);DEVICE(vkUpdateDescriptorSets);
 DEVICE(vkCreateShaderModule);DEVICE(vkDestroyShaderModule);DEVICE(vkCreatePipelineLayout);DEVICE(vkDestroyPipelineLayout);
 DEVICE(vkCreateComputePipelines);DEVICE(vkDestroyPipeline);DEVICE(vkCreateCommandPool);DEVICE(vkDestroyCommandPool);
 DEVICE(vkAllocateCommandBuffers);DEVICE(vkBeginCommandBuffer);DEVICE(vkEndCommandBuffer);
 DEVICE(vkCmdBindPipeline);DEVICE(vkCmdBindDescriptorSets);DEVICE(vkCmdDispatch);DEVICE(vkCmdDispatchIndirect);DEVICE(vkCmdPipelineBarrier);
 DEVICE(vkCreateFence);DEVICE(vkDestroyFence);DEVICE(vkQueueSubmit);DEVICE(vkWaitForFences);
 VkQueue queue=VK_NULL_HANDLE;vkGetDeviceQueue(d,family,0,&queue);
 constexpr uint32_t words=1024,bytes=16384,offset=256;
 VkBuffer buffers[4]{};VkDeviceMemory memory[4]{};void *mapped[4]{};
 for(unsigned n=0;n<4;++n){
  VkBufferCreateInfo bi{};bi.sType=VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;bi.size=bytes;
  bi.usage=n==2?(VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT|VK_BUFFER_USAGE_STORAGE_BUFFER_BIT):VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;bi.sharingMode=VK_SHARING_MODE_EXCLUSIVE;
  OK("buffer",vkCreateBuffer(d,&bi,nullptr,buffers+n));
  VkMemoryRequirements req{};vkGetBufferMemoryRequirements(d,buffers[n],&req);
  uint32_t type=0;while(type<mem.memoryTypeCount&&(!(req.memoryTypeBits&(1u<<type))||
      !(mem.memoryTypes[type].propertyFlags&VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)))++type;
  if(type==mem.memoryTypeCount)return failed("visible-memory");
  VkMemoryAllocateInfo ai{};ai.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;ai.allocationSize=req.size;ai.memoryTypeIndex=type;
  OK("allocate",vkAllocateMemory(d,&ai,nullptr,memory+n));
  OK("bind",vkBindBufferMemory(d,buffers[n],memory[n],0));
  OK("map",vkMapMemory(d,memory[n],0,VK_WHOLE_SIZE,0,mapped+n));
  memset(mapped[n],0x5a,bytes);
  if(!n){auto *v=reinterpret_cast<uint32_t *>(static_cast<unsigned char *>(mapped[n])+offset);
   for(unsigned i=0;i<words;++i)v[i]=0x12345678u+i*0x10203u;}
  VkMappedMemoryRange range{};range.sType=VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;range.memory=memory[n];range.size=VK_WHOLE_SIZE;
  OK("flush",vkFlushMappedMemoryRanges(d,1,&range));
 }
 VkDescriptorSetLayoutBinding bindings[2]{};
 for(unsigned n=0;n<2;++n){bindings[n].binding=n;bindings[n].descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
  bindings[n].descriptorCount=1;bindings[n].stageFlags=VK_SHADER_STAGE_COMPUTE_BIT;}
 VkDescriptorSetLayoutCreateInfo sli{};sli.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;sli.bindingCount=2;sli.pBindings=bindings;
 VkDescriptorSetLayout set_layout{};OK("set-layout",vkCreateDescriptorSetLayout(d,&sli,nullptr,&set_layout));
 VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,6};
 VkDescriptorPoolCreateInfo dpi{};dpi.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;dpi.maxSets=3;dpi.poolSizeCount=1;dpi.pPoolSizes=&size;
 VkDescriptorPool descriptor_pool{};OK("descriptor-pool",vkCreateDescriptorPool(d,&dpi,nullptr,&descriptor_pool));
 VkDescriptorSetAllocateInfo sai{};sai.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;sai.descriptorPool=descriptor_pool;sai.descriptorSetCount=1;sai.pSetLayouts=&set_layout;
 VkDescriptorSet set{};OK("descriptor-set",vkAllocateDescriptorSets(d,&sai,&set));
 VkDescriptorBufferInfo infos[2]{};VkWriteDescriptorSet writes[2]{};
 for(unsigned n=0;n<2;++n){infos[n]={buffers[n],offset,(words+(n?16u:0u))*4};
  writes[n].sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;writes[n].dstSet=set;writes[n].dstBinding=n;
  writes[n].descriptorCount=1;writes[n].descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;writes[n].pBufferInfo=infos+n;}
 vkUpdateDescriptorSets(d,2,writes,0,nullptr);
 VkDescriptorSet generator_set{};OK("generator-set",vkAllocateDescriptorSets(d,&sai,&generator_set));
 VkDescriptorBufferInfo generator_infos[2]={{buffers[0],offset,words*4},{buffers[2],offset,12}};
 VkWriteDescriptorSet generator_writes[2]{};
 for(unsigned n=0;n<2;++n){generator_writes[n]=writes[n];generator_writes[n].dstSet=generator_set;generator_writes[n].pBufferInfo=generator_infos+n;}
 vkUpdateDescriptorSets(d,2,generator_writes,0,nullptr);
 VkDescriptorSet final_set{};OK("final-set",vkAllocateDescriptorSets(d,&sai,&final_set));
 VkDescriptorBufferInfo final_infos[2]={{buffers[1],offset+words*4,16*4},{buffers[3],offset,4}};
 VkWriteDescriptorSet final_writes[2]{};
 for(unsigned n=0;n<2;++n){final_writes[n]=writes[n];final_writes[n].dstSet=final_set;final_writes[n].pBufferInfo=final_infos+n;}
 vkUpdateDescriptorSets(d,2,final_writes,0,nullptr);
 VkShaderModuleCreateInfo smi{};smi.sType=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;smi.codeSize=sizeof(Ace6SubgroupReduction);smi.pCode=Ace6SubgroupReduction;
 VkShaderModule shader{};OK("shader",vkCreateShaderModule(d,&smi,nullptr,&shader));
 VkPipelineLayoutCreateInfo pli{};pli.sType=VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;pli.setLayoutCount=1;pli.pSetLayouts=&set_layout;
 VkPipelineLayout layout{};OK("pipeline-layout",vkCreatePipelineLayout(d,&pli,nullptr,&layout));
 VkComputePipelineCreateInfo pci{};pci.sType=VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
 pci.stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;pci.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT;
 pci.stage.module=shader;pci.stage.pName="main";pci.layout=layout;
 VkPipeline pipeline{};OK("compute-pipeline",vkCreateComputePipelines(d,VK_NULL_HANDLE,1,&pci,nullptr,&pipeline));
 VkShaderModuleCreateInfo generator_smi=smi;generator_smi.codeSize=sizeof(Ace6DispatchArguments);generator_smi.pCode=Ace6DispatchArguments;
 VkShaderModule generator_shader{};OK("generator-shader",vkCreateShaderModule(d,&generator_smi,nullptr,&generator_shader));
 VkComputePipelineCreateInfo generator_pci=pci;generator_pci.stage.module=generator_shader;
 VkPipeline generator_pipeline{};OK("generator-pipeline",vkCreateComputePipelines(d,VK_NULL_HANDLE,1,&generator_pci,nullptr,&generator_pipeline));
 VkShaderModuleCreateInfo final_smi=smi;final_smi.codeSize=sizeof(Ace6SubgroupReductionFinal);final_smi.pCode=Ace6SubgroupReductionFinal;
 VkShaderModule final_shader{};OK("final-shader",vkCreateShaderModule(d,&final_smi,nullptr,&final_shader));
 VkComputePipelineCreateInfo final_pci=pci;final_pci.stage.module=final_shader;
 VkPipeline final_pipeline{};OK("final-pipeline",vkCreateComputePipelines(d,VK_NULL_HANDLE,1,&final_pci,nullptr,&final_pipeline));
 VkCommandPoolCreateInfo cpi{};cpi.sType=VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;cpi.queueFamilyIndex=family;
 VkCommandPool pool{};OK("command-pool",vkCreateCommandPool(d,&cpi,nullptr,&pool));
 VkCommandBufferAllocateInfo cai{};cai.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;cai.commandPool=pool;
 cai.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;cai.commandBufferCount=1;
 VkCommandBuffer command{};OK("command",vkAllocateCommandBuffers(d,&cai,&command));
 VkCommandBufferBeginInfo begin{};begin.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

 VkCommandBuffer generator{};OK("generator-command",vkAllocateCommandBuffers(d,&cai,&generator));
 OK("generator-begin",vkBeginCommandBuffer(generator,&begin));
 VkMemoryBarrier generator_barrier{};generator_barrier.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER;
 generator_barrier.srcAccessMask=VK_ACCESS_HOST_WRITE_BIT;generator_barrier.dstAccessMask=VK_ACCESS_SHADER_WRITE_BIT;
 vkCmdPipelineBarrier(generator,VK_PIPELINE_STAGE_HOST_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,1,&generator_barrier,0,nullptr,0,nullptr);
 vkCmdBindPipeline(generator,VK_PIPELINE_BIND_POINT_COMPUTE,generator_pipeline);
 vkCmdBindDescriptorSets(generator,VK_PIPELINE_BIND_POINT_COMPUTE,layout,0,1,&generator_set,0,nullptr);
 vkCmdDispatch(generator,1,1,1);
 generator_barrier.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;generator_barrier.dstAccessMask=VK_ACCESS_HOST_READ_BIT|VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
 vkCmdPipelineBarrier(generator,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_HOST_BIT|VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT,0,1,&generator_barrier,0,nullptr,0,nullptr);
 OK("generator-end",vkEndCommandBuffer(generator));
 VkFenceCreateInfo generator_fi{};generator_fi.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
 VkFence generator_fence{};OK("generator-fence",vkCreateFence(d,&generator_fi,nullptr,&generator_fence));
 VkSubmitInfo generator_submit{};generator_submit.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO;
 generator_submit.commandBufferCount=1;generator_submit.pCommandBuffers=&generator;
 std::puts("ACE6 COMPUTE ARGUMENT PRODUCER SUBMIT groups=1,1,1 words=3 cpu-argument-writes=0");
 OK("generator-submit",vkQueueSubmit(queue,1,&generator_submit,generator_fence));
 OK("generator-wait",vkWaitForFences(d,1,&generator_fence,VK_TRUE,30000000000ULL));
 // Cache maintenance only. No CPU read, calculation or write of the triplet
 // occurs before the consumer is submitted and the driver validates it.
 VkMappedMemoryRange generated_range{};generated_range.sType=VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
 generated_range.memory=memory[2];generated_range.size=VK_WHOLE_SIZE;
 OK("generator-invalidate",vkInvalidateMappedMemoryRanges(d,1,&generated_range));
 vkDestroyFence(d,generator_fence,nullptr);
 OK("begin",vkBeginCommandBuffer(command,&begin));
 VkMemoryBarrier barrier{};barrier.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER;
 barrier.srcAccessMask=VK_ACCESS_HOST_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT|VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
 vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_HOST_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT|VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT,0,1,&barrier,0,nullptr,0,nullptr);
 vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_COMPUTE,pipeline);
 vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_COMPUTE,layout,0,1,&set,0,nullptr);
 vkCmdDispatchIndirect(command,buffers[2],offset);
 // Both reductions execute in this single command buffer and submission.
 // Make the first shader's group sums visible to the final shader's reads.
 barrier.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
 vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,1,&barrier,0,nullptr,0,nullptr);
 vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_COMPUTE,final_pipeline);
 vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_COMPUTE,layout,0,1,&final_set,0,nullptr);
 vkCmdDispatch(command,1,1,1);
 barrier.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
 vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&barrier,0,nullptr,0,nullptr);
 OK("end",vkEndCommandBuffer(command));
 VkFenceCreateInfo fi{};fi.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;VkFence fence{};OK("fence",vkCreateFence(d,&fi,nullptr,&fence));
 VkSubmitInfo submit{};submit.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO;submit.commandBufferCount=1;submit.pCommandBuffers=&command;
 std::puts("ACE6 COMPUTE INDIRECT SUBMIT groups=16,1,1 local=64 elements=1024 storage-buffers=3 argument-buffers=1 dependent-dispatches=2 cpu-intermediate=0 automatic=1");
 OK("submit",vkQueueSubmit(queue,1,&submit,fence));
 OK("wait",vkWaitForFences(d,1,&fence,VK_TRUE,30000000000ULL));
 for(unsigned n=0;n<4;++n){
  VkMappedMemoryRange range{};range.sType=VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;range.memory=memory[n];range.size=VK_WHOLE_SIZE;
  OK("invalidate",vkInvalidateMappedMemoryRanges(d,1,&range));
  const auto *v=static_cast<const uint32_t *>(mapped[n]);
  for(unsigned i=0;i<bytes/4;++i){
   uint32_t expected=0x5a5a5a5a;
   if(n<2&&i>=offset/4&&i<offset/4+words){const unsigned index=i-offset/4;expected=0x12345678u+index*0x10203u;if(n)expected=(expected*3u+index)^0x9e3779b9u;}
   if(n==1&&i>=offset/4+words&&i<offset/4+words+16){
    const unsigned group=i-offset/4-words;expected=0;
    for(unsigned lane=0;lane<64;++lane){const unsigned index=group*64+lane;
     const uint32_t value=0x12345678u+index*0x10203u;
     expected+=(value*3u+index)^0x9e3779b9u;}
   }
   if(n==3&&i==offset/4){
    expected=0;
    for(unsigned index=0;index<words;++index){const uint32_t value=0x12345678u+index*0x10203u;
     expected+=(value*3u+index)^0x9e3779b9u;}
   }
   if(n==2&&i>=offset/4&&i<offset/4+3)expected=i==offset/4?words/64:1;
   if(v[i]!=expected){std::printf("ACE6 COMPUTE MISMATCH buffer=%u word=%u expected=%x actual=%x\n",n,i,expected,v[i]);return failed("readback");}
  }
 }

 constexpr uint32_t atomic_groups=4,atomic_lanes=atomic_groups*64,atomic_words=2+2*atomic_lanes;
 VkDescriptorPoolSize ballot_pool_size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,4};
 VkDescriptorPoolCreateInfo ballot_dpi{};ballot_dpi.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
 ballot_dpi.maxSets=2;ballot_dpi.poolSizeCount=1;ballot_dpi.pPoolSizes=&ballot_pool_size;
 VkDescriptorPool ballot_pool{};OK("ballot-descriptor-pool",vkCreateDescriptorPool(d,&ballot_dpi,nullptr,&ballot_pool));
 VkDescriptorSetAllocateInfo ballot_sai=sai;ballot_sai.descriptorPool=ballot_pool;
 VkDescriptorSet ballot_set{};OK("ballot-descriptor-set",vkAllocateDescriptorSets(d,&ballot_sai,&ballot_set));
 VkDescriptorBufferInfo ballot_infos[2]={{buffers[0],offset,words*4},{buffers[1],offset,bytes-offset}};
 VkWriteDescriptorSet ballot_writes[2]{};
 for(unsigned n=0;n<2;++n){
  ballot_writes[n].sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;ballot_writes[n].dstSet=ballot_set;
  ballot_writes[n].dstBinding=n;ballot_writes[n].descriptorCount=1;
  ballot_writes[n].descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;ballot_writes[n].pBufferInfo=ballot_infos+n;
 }
 vkUpdateDescriptorSets(d,2,ballot_writes,0,nullptr);
 VkDescriptorSet atomic_set{};OK("atomic-descriptor-set",vkAllocateDescriptorSets(d,&ballot_sai,&atomic_set));
 VkDescriptorBufferInfo atomic_output_info{buffers[3],offset,atomic_words*4u};
 VkWriteDescriptorSet atomic_writes[]={ballot_writes[0],ballot_writes[1]};
 for(auto &write:atomic_writes)write.dstSet=atomic_set;
 atomic_writes[1].pBufferInfo=&atomic_output_info;
 vkUpdateDescriptorSets(d,2,atomic_writes,0,nullptr);
 VkShaderModuleCreateInfo ballot_smi=smi;ballot_smi.codeSize=sizeof(Ace6SubgroupBallotShuffle);
 ballot_smi.pCode=Ace6SubgroupBallotShuffle;VkShaderModule ballot_shader{};
 OK("ballot-shader",vkCreateShaderModule(d,&ballot_smi,nullptr,&ballot_shader));
 VkComputePipelineCreateInfo ballot_pci=pci;ballot_pci.stage.module=ballot_shader;
 VkPipeline ballot_pipeline{};OK("ballot-pipeline",vkCreateComputePipelines(d,VK_NULL_HANDLE,1,&ballot_pci,nullptr,&ballot_pipeline));
 VkShaderModuleCreateInfo atomic_smi=smi;atomic_smi.codeSize=sizeof(Ace6StorageAtomic);
 atomic_smi.pCode=Ace6StorageAtomic;VkShaderModule atomic_shader{};
 OK("atomic-shader",vkCreateShaderModule(d,&atomic_smi,nullptr,&atomic_shader));
 VkComputePipelineCreateInfo atomic_pci=pci;atomic_pci.stage.module=atomic_shader;
 VkPipeline atomic_pipeline{};OK("atomic-pipeline",vkCreateComputePipelines(d,VK_NULL_HANDLE,1,&atomic_pci,nullptr,&atomic_pipeline));
 memset(static_cast<unsigned char *>(mapped[1])+offset,0x5a,bytes-offset);
 auto *atomic_data=static_cast<uint32_t *>(mapped[3]);
 atomic_data[offset/4]=0;atomic_data[offset/4+1]=0;
 VkMappedMemoryRange ballot_flush{};ballot_flush.sType=VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
 ballot_flush.memory=memory[1];ballot_flush.size=VK_WHOLE_SIZE;OK("ballot-flush",vkFlushMappedMemoryRanges(d,1,&ballot_flush));
 VkMappedMemoryRange atomic_flush=ballot_flush;atomic_flush.memory=memory[3];
 OK("atomic-flush",vkFlushMappedMemoryRanges(d,1,&atomic_flush));
 VkCommandBuffer ballot_command{};OK("ballot-command",vkAllocateCommandBuffers(d,&cai,&ballot_command));
 OK("ballot-begin",vkBeginCommandBuffer(ballot_command,&begin));
 VkMemoryBarrier ballot_barrier{};ballot_barrier.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER;
 ballot_barrier.srcAccessMask=VK_ACCESS_HOST_WRITE_BIT;ballot_barrier.dstAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT;
 vkCmdPipelineBarrier(ballot_command,VK_PIPELINE_STAGE_HOST_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,
  1,&ballot_barrier,0,nullptr,0,nullptr);
 vkCmdBindPipeline(ballot_command,VK_PIPELINE_BIND_POINT_COMPUTE,ballot_pipeline);
 vkCmdBindDescriptorSets(ballot_command,VK_PIPELINE_BIND_POINT_COMPUTE,layout,0,1,&ballot_set,0,nullptr);
 vkCmdDispatch(ballot_command,1,1,1);
 // The two dispatches write distinct buffer objects; both are read only after the fence.
 vkCmdBindPipeline(ballot_command,VK_PIPELINE_BIND_POINT_COMPUTE,atomic_pipeline);
 vkCmdBindDescriptorSets(ballot_command,VK_PIPELINE_BIND_POINT_COMPUTE,layout,0,1,&atomic_set,0,nullptr);
 vkCmdDispatch(ballot_command,atomic_groups,1,1);
 ballot_barrier.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;ballot_barrier.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
 vkCmdPipelineBarrier(ballot_command,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,
  1,&ballot_barrier,0,nullptr,0,nullptr);
 OK("ballot-end",vkEndCommandBuffer(ballot_command));
 VkFenceCreateInfo ballot_fi{};ballot_fi.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
 VkFence ballot_fence{};OK("ballot-fence",vkCreateFence(d,&ballot_fi,nullptr,&ballot_fence));
 VkSubmitInfo ballot_submit{};ballot_submit.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO;
 ballot_submit.commandBufferCount=1;ballot_submit.pCommandBuffers=&ballot_command;
 constexpr uint32_t subgroup_words_per_lane=11;
 std::printf("ACE6 COMPUTE SUBGROUP BALLOT SHUFFLE SUBMIT local=64 subgroup=%u output-words-per-lane=%u\n",
  subgroup.subgroupSize,subgroup_words_per_lane);
 OK("ballot-submit",vkQueueSubmit(queue,1,&ballot_submit,ballot_fence));
 OK("ballot-wait",vkWaitForFences(d,1,&ballot_fence,VK_TRUE,30000000000ULL));
 VkMappedMemoryRange ballot_read{};ballot_read.sType=VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
 ballot_read.memory=memory[1];ballot_read.size=VK_WHOLE_SIZE;OK("ballot-invalidate",vkInvalidateMappedMemoryRanges(d,1,&ballot_read));
 VkMappedMemoryRange atomic_read=ballot_read;atomic_read.memory=memory[3];
 OK("atomic-invalidate",vkInvalidateMappedMemoryRanges(d,1,&atomic_read));
 const auto *ballot_output=static_cast<const uint32_t *>(mapped[1]);
 const uint32_t subgroup_size=subgroup.subgroupSize;
 uint32_t ballot_checked=0,shuffle_checked=0,guard_checked=0;
 for(uint32_t lane=0;lane<64;++lane){
  uint32_t mask[4]{};
  for(uint32_t bit=1;bit<subgroup_size;bit+=2)mask[bit/32]|=1u<<(bit%32);
  const uint32_t relative=lane%subgroup_size,group_base=lane-relative;
  const uint32_t base=offset/4+lane*subgroup_words_per_lane;
  for(unsigned word=0;word<4;++word)if(ballot_output[base+word]!=mask[word])return failed("ballot-mask");
  const uint32_t expected_count=subgroup_size/2;
  const uint32_t expected_first=1;
  const uint32_t expected_exclusive=relative/2;
  if(ballot_output[base+4]!=expected_count||ballot_output[base+5]!=expected_first||
     ballot_output[base+6]!=expected_exclusive)return failed("ballot-counts");
  ballot_checked+=7;
  const uint32_t peers[]={
   group_base+((relative*5u+3u)&(subgroup_size-1u)),
   group_base+(relative^(subgroup_size>>1u)),
   relative==0u?lane:lane-1u,
   relative+1u==subgroup_size?lane:lane+1u,
  };
  for(unsigned op=0;op<4;++op){
   const uint32_t expected=0x12345678u+peers[op]*0x10203u;
   if(ballot_output[base+7u+op]!=expected){
    std::printf("ACE6 COMPUTE SHUFFLE MISMATCH lane=%u op=%u source=%u expected=%x actual=%x\n",
     lane,op,peers[op],expected,ballot_output[base+7u+op]);
    return failed("shuffle-readback");
   }
   ++shuffle_checked;
  }
 }
 for(uint32_t word=0;word<bytes/4;++word){
  if(word>=offset/4&&word<offset/4+64u*subgroup_words_per_lane)continue;
  if(ballot_output[word]!=0x5a5a5a5a)return failed("subgroup-guard");
  ++guard_checked;
 }
 std::printf("ACE6 COMPUTE SUBGROUP BALLOT PASS subgroup=%u lanes=64 words=%u ballot=1 bit-count=1 find-lsb=1 exclusive-count=1 guard=1\n",
  subgroup_size,ballot_checked);
 std::printf("ACE6 COMPUTE SUBGROUP SHUFFLE PASS subgroup=%u lanes=64 words=%u indexed=1 xor=1 up=1 down=1 guard-words=%u\n",
  subgroup_size,shuffle_checked,guard_checked);
 const uint32_t *atomic_results=atomic_data+offset/4;
 const uint32_t counter=atomic_results[0],winner=atomic_results[1];
 if(counter!=atomic_lanes||!winner||winner>atomic_lanes){
  std::printf("ACE6 COMPUTE ATOMIC MISMATCH counter=%u winner=%u\n",counter,winner);
  return failed("atomic-counters");
 }
 bool ticket_seen[atomic_lanes]{};
 for(uint32_t lane=0;lane<atomic_lanes;++lane){
  const uint32_t ticket=atomic_results[2+lane*2],previous=atomic_results[3+lane*2];
  if(ticket>=atomic_lanes||ticket_seen[ticket]||previous!=(lane+1==winner?0u:winner)){
   std::printf("ACE6 COMPUTE ATOMIC MISMATCH lane=%u ticket=%u previous=%u winner=%u\n",lane,ticket,previous,winner);
   return failed("atomic-trace");
  }
  ticket_seen[ticket]=true;
 }
 uint32_t atomic_guard_words=0;
 for(uint32_t word=0;word<bytes/4;++word){
  if(word>=offset/4&&word<offset/4+atomic_words)continue;
  if(atomic_data[word]!=0x5a5a5a5a)return failed("atomic-guard");
  ++atomic_guard_words;
 }
 std::printf("ACE6 COMPUTE STORAGE ATOMIC PASS groups=%u lanes=%u tickets=%u counter=%u cas-winners=1 winner=%u cas-readbacks=%u guard-words=%u shared-submit=1\n",
  atomic_groups,atomic_lanes,atomic_lanes,counter,winner,atomic_lanes,atomic_guard_words);
 vkDestroyPipeline(d,atomic_pipeline,nullptr);vkDestroyShaderModule(d,atomic_shader,nullptr);
 vkDestroyFence(d,ballot_fence,nullptr);vkDestroyPipeline(d,ballot_pipeline,nullptr);
 vkDestroyShaderModule(d,ballot_shader,nullptr);vkDestroyDescriptorPool(d,ballot_pool,nullptr);
 vkDestroyFence(d,fence,nullptr);vkDestroyCommandPool(d,pool,nullptr);
 vkDestroyPipeline(d,final_pipeline,nullptr);vkDestroyShaderModule(d,final_shader,nullptr);
 vkDestroyPipeline(d,pipeline,nullptr);vkDestroyPipelineLayout(d,layout,nullptr);
 vkDestroyPipeline(d,generator_pipeline,nullptr);vkDestroyShaderModule(d,generator_shader,nullptr);
 vkDestroyShaderModule(d,shader,nullptr);vkDestroyDescriptorPool(d,descriptor_pool,nullptr);
 vkDestroyDescriptorSetLayout(d,set_layout,nullptr);
 for(unsigned n=0;n<4;++n){vkUnmapMemory(d,memory[n]);vkDestroyBuffer(d,buffers[n],nullptr);vkFreeMemory(d,memory[n],nullptr);}
 vkDestroyDevice(d,nullptr);vkDestroyInstance(instance,nullptr);
 const char *result="ACE6 COMPUTE SUBGROUP REDUCTION PASS dispatches=3 submissions=2 producer-groups=1,1,1 groups=16,1,1 elements=1024 source-checked=1024 output-checked=1024 reduction-checked=16 final-checked=1 subgroup-arithmetic=1 shared-bytes=256 barrier-stages=7 compute-barriers=1 cpu-intermediate=0 argument-checked=3 guard-checked=14316 cpu-argument-writes=0 completion-boundaries=1 automatic=1 cleaned=1; ACE6 COMPUTE SUBGROUP BALLOT PASS lanes=64 ballot=1 bit-count=1 find-lsb=1 exclusive-count=1 guard=1; ACE6 COMPUTE SUBGROUP SHUFFLE PASS lanes=64 words=256 indexed=1 xor=1 up=1 down=1 guard-words=3392; ACE6 COMPUTE STORAGE ATOMIC PASS groups=4 lanes=256 tickets=256 counter=256 cas-winners=1 cas-readbacks=256 guard-words=3582 shared-submit=1";
 std::puts(result);
 if(setenv("ACE6_COMPUTE_COMPLETED_RESULT",result,1))return failed("checkpoint");
 return 0;
}
int main(){
 unsetenv("ACE6_COMPUTE_COMPLETED_RESULT");setvbuf(stdout,nullptr,_IONBF,0);if(geteuid())return failed("root");
 const int result=run();if(result)return result;
 execl("/redwood/lib/ace6-metal-system-baseline-probe","/redwood/lib/ace6-metal-system-baseline-probe",static_cast<char *>(nullptr));
 return failed("chain-metal");
}
