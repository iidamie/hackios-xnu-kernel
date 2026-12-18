/* SPDX-License-Identifier: MIT */
/* Kernel-object preparation only; no IOService/AGX publication or boot hook. */
#include "NativeClientSession.h"
#include "NativeClientExecutor.h"
#include <IOKit/IOUserClient.h>
#include <kern/task.h>
static int a6nc_hold_task(void *,void *raw){
 task_t task=static_cast<task_t>(raw);if(!task||task==kernel_task)return -1;task_reference(task);return 0;
}
static void a6nc_drop_task(void *,void *raw){task_deallocate(static_cast<task_t>(raw));}
extern "C" IOReturn ace6_native_client_open_current(Ace6NativeClientSession *session,const Ace6NativeClientEnvironment *platform){
 if(!session||!platform)return kIOReturnBadArgument;task_t task=current_task();
 if(!task||task==kernel_task)return kIOReturnNotPermitted;
 const IOReturn privilege=IOUserClient::clientHasPrivilege(task,kIOClientPrivilegeAdministrator);if(privilege)return privilege;
 Ace6NativeClientEnvironment env=*platform;env.hold_task=a6nc_hold_task;env.drop_task=a6nc_drop_task;
 return session->open(task,env,0x800000,0x800000);
}
extern "C" IOReturn ace6_native_client_call_current(Ace6NativeClientSession *session,uint32_t method,const void *in,size_t ni,void *out,size_t no){
 return session?session->call(current_task(),method,in,ni,out,no):kIOReturnBadArgument;
}
extern "C" IOReturn ace6_native_client_view_current(Ace6NativeClientSession *s,uint32_t token){return s?s->view(current_task(),token):kIOReturnBadArgument;}
extern "C" IOReturn ace6_native_client_close_current(Ace6NativeClientSession *s){return s?s->close(current_task()):kIOReturnBadArgument;}
extern "C" IOReturn ace6_native_client_shutdown(Ace6NativeClientSession *s){return s?s->shutdown():kIOReturnBadArgument;}
extern "C" int ace6_native_client_can_return(Ace6NativeClientSession *s){return s&&s->canReturn();}
extern "C" int ace6_native_client_executor_configure(Ace6NativeClientExecutor *e,const Ace6NativeClientExecutorOps *ops){return e&&ops?e->configure(*ops):-1;}
extern "C" int ace6_native_client_executor_run(Ace6NativeClientExecutor *e,void (*fn)(void *),void *arg){return e?e->run(fn,arg,2000000):-1;}
extern "C" int ace6_native_client_executor_poll(Ace6NativeClientExecutor *e){return e?e->poll():-1;}
extern "C" int ace6_native_client_executor_seal(Ace6NativeClientExecutor *e){return e&&e->seal()&&e->canReturn();}
