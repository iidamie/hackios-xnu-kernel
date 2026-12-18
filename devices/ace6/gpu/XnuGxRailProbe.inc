/* SPDX-License-Identifier: MIT */
/* Compiled with XnuHostRailProbe, sharing its parsed resources and guarded
 * RSC accessors. No independent raw WriteActive entry is exposed. */
static unsigned a6gx_rail_called,a6gx_rail_pass;
int hakios_ace6_gpu_gx_rails_retain(void);
int hakios_ace6_gpu_gx_rails_retain(void)
{
 if(a6gx_rail_called++||!hakios_ace6_gpu_host_rails_ready()||
  a6hr_rsc_window.active||!hakios_ace6_gpu_rpmh_background_begin())return 0;
 Sm8750RpmhRequest request={0};Sm8750RpmhResult result={0};
 int rc=Ace6GxRailPlan(&a6hr_resources,&request);
 if(!rc&&!Ace6IoWindowOpen(&a6hr_rsc_window,&a6hr_maps,0x16520000,0x10000,PAGE_SIZE))rc=Sm8750RpmhIoError;
 if(!rc)rc=Sm8750RpmhSend(&a6hr_rsc_io,&request,&result);
 const Ace6RpmhBridge *s=hakios_ace6_gpu_rpmh_state();
 const int idle=!__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE)&&!s->quarantines&&(!s->journal.count||s->journal.restored)&&!s->journal.denied;
 if(idle&&a6hr_rsc_window.active)(void)Ace6IoWindowClose(&a6hr_rsc_window,&a6hr_maps,a6hr_rsc_window.address,0x10000);
 if(idle&&!a6hr_rsc_window.active)hakios_ace6_gpu_rpmh_background_end();
 a6gx_rail_pass=!rc&&idle&&!a6hr_rsc_window.active&&!a6hr_rsc_window.errors&&!a6hr_denied;
 hakios_tl("ace6-gx-rails: rc=%d pass=%u count=%u mask=%x retained=1\n",rc,a6gx_rail_pass,request.count,request.wait_mask);
 for(unsigned n=0;n<request.count;++n)hakios_tl("ace6-gx-rails: entry=%u addr=%x level=%u\n",n,request.cmd[n].addr,request.cmd[n].data);
 hakios_tl("ace6-gx-rails: phase=%u journal=%u quarantine=%u rsc-active=%u\n",s->phase,s->journal.count,s->quarantines,a6hr_rsc_window.active);
 return (int)a6gx_rail_pass;
}
