int main(int argc,char **argv){
 assert(!legacyZapMain(argc,argv));const auto fw=zapFile(argv[1]);unsigned retained=0;
 {fresh();Ace6ZapSession s;session=&s;
  assert(!s.authenticate(fw.data(),fw.size(),&scmOps,&regionOps,1,true)&&s.resident()&&!s.canReturn());
  const auto *r=s.report();assert(r->phase==3&&r->step==7&&r->hold_for_cp&&r->authenticated&&
   !r->cp_stop_proven&&!r->shutdown_completed&&r->completed==7&&r->attempted==7&&
   r->metadata_phase==2&&r->gate_phase==1&&r->gate_stage==4&&!r->region_active&&r->mapped==1&&r->unmapped==1);
  assert(z.smcs==3&&!host.allocated&&a6zw.unmapped&&a6zw.freed&&!a6zap_auth_window&&!fixture.live.empty());
  assert(s.shutdown(&scmOps,false)&&z.smcs==3&&s.resident()&&!s.canReturn());
  uint64_t request[8]={ACE6_ZAP_PAS_SHUTDOWN,1,13,0,0,0,0,0};
  assert(!s.authorize(request)&&s.authenticate(fw.data(),fw.size(),&scmOps,&regionOps,1,true)&&z.smcs==3);
  assert(!s.shutdown(&scmOps,true)&&z.smcs==4&&s.canReturn()&&!s.resident()&&r->hold_for_cp&&r->authenticated&&r->cp_stop_proven&&r->shutdown_completed);
  assert(s.shutdown(&scmOps,true)&&z.smcs==4);no_live();
 }
 for(unsigned mode=0;mode<3;++mode){fresh();Ace6ZapSession s;session=&s;
  assert(!s.authenticate(fw.data(),fw.size(),&scmOps,&regionOps,1,true));z.fail_call=4;z.mode=mode;
  assert(s.shutdown(&scmOps,true)&&s.report()->phase==4&&!s.resident()&&!s.canReturn()&&!fixture.live.empty());
  assert(s.shutdown(&scmOps,true)&&z.smcs==4);retained++;clearRetainedFixture();
 }
 {fresh();Ace6ZapSession s;session=&s;assert(!s.authenticate(fw.data(),fw.size(),&scmOps,&regionOps,1,true));
  fixture.complete_fail=true;assert(s.shutdown(&scmOps,true)&&s.report()->phase==4&&s.report()->shutdown_completed&&!s.canReturn());
  retained++;clearRetainedFixture();
 }
 printf("PASS: actual native16 metadata, exact pmap/region adapter and PAS/SCM engine; authenticated resident state blocks return and premature shutdown, no post-AUTH RAM access; CP-stop proof before one-shot shutdown; %u shutdown/retirement failures retain; legacy four-call diagnostic preserved; model only\n",retained);return 0;
}
