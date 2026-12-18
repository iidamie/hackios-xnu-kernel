static unsigned test_coherence_diagnostics(void){
 Ace6CoherenceReport r={0};Ace6CoherenceCommands s={0};Ace6CpMemoryReport m={0};
 r.phase=1;r.enabled=2;r.code=3;r.active=4;r.cpu_checked=5;r.leaf_phase=6;r.leaf_step=7;r.leaf_code=8;
 r.leaf_stores=9;r.leaf_cleans=10;r.leaf_syncs=11;r.leaf_polls=12;
 r.rounds=13;r.read_phase=14;r.padding_checked=15;r.operation=16;
 s.phase=17;s.code=18;s.pending=19;s.done=20;s.kicks=21;s.total_kicks=22;s.stopped=23;s.retired=24;
 s.rptr=25;s.bv=26;s.mask=27;s.scratch=28;s.rbbm=29;s.irq=30;s.global=31;s.cx=32;
 r.table_pa=UINT64_C(0x123456789);r.v4_pa=UINT64_C(0x23456789a);r.v9_pa=UINT64_C(0x3456789ab);
 m.coherence_armed=33;m.coherence_retired=34;m.memwrite_fence=35;m.memwrite_rptr=36;
 m.memwrite_shadow=37;m.memwrite_bv=38;r.leaf_index=39;r.leaf_value=UINT64_C(0x60000345678e83);
 m.memwrite_stopped=40;m.phase=41;m.released=42;m.immutable_checked=43;m.mutable_bytes=44;
 const uint32_t expected[][4]={{1,2,3,4},{5,6,7,8},{9,10,11,12},{13,14,15,16},
  {17,18,19,20},{21,22,23,24},{25,26,27,28},{29,30,31,32},
  {0x23456789,1,0x3456789a,2},{0x456789ab,3,33,34},{35,36,37,38}};
 uint32_t v[4]={0};char out[56];unsigned count=0;
 for(unsigned p=111;p<=121;++p){assert(Ace6CoherenceDiagnosticWords(p,&r,&s,&m,v));
  assert(!memcmp(v,expected[p-111],sizeof v)&&Ace6GpuDiagnosticFormat(p,v,out,sizeof out));count++;}
 for(unsigned i=0;i<16;++i)r.par[i]=(UINT64_C(0xff000000)<<32)|(0x90000000u+i);
 for(unsigned p=122;p<=129;++p){const unsigned i=(p-122)*2;
  const uint32_t want[4]={0x90000000u+i,0xff000000,0x90000001u+i,0xff000000};
  assert(Ace6CoherenceDiagnosticWords(p,&r,&s,&m,v)&&!memcmp(v,want,sizeof v));count++;}
 for(unsigned i=0;i<9;++i){const uint32_t a=0x12340000+i*16;
  s.sample[i]=(Ace6CoherenceSample){a,a+1,a+2,a+3,a+4,a+5,a+6,a+7,a+8,a+9,a+10,a+11};}
 for(unsigned p=130;p<=156;++p){const uint32_t a=0x12340000+((p-130)/3)*16+((p-130)%3)*4;
  const uint32_t want[4]={a,a+1,a+2,a+3};
  assert(Ace6CoherenceDiagnosticWords(p,&r,&s,&m,v)&&!memcmp(v,want,sizeof v));count++;}
 assert(Ace6CoherenceDiagnosticWords(157,&r,&s,&m,v)&&v[0]==39&&v[1]==0x45678e83&&v[2]==0x600003&&v[3]==40);count++;
 assert(Ace6CoherenceDiagnosticWords(158,&r,&s,&m,v)&&v[0]==41&&v[1]==42&&v[2]==43&&v[3]==44);count++;
 assert(!Ace6CoherenceDiagnosticWords(110,&r,&s,&m,v)&&!Ace6CoherenceDiagnosticWords(159,&r,&s,&m,v));
 assert(!Ace6CoherenceDiagnosticWords(111,0,&s,&m,v)&&!Ace6CoherenceDiagnosticWords(111,&r,0,&m,v)&&
  !Ace6CoherenceDiagnosticWords(111,&r,&s,0,v)&&!Ace6CoherenceDiagnosticWords(111,&r,&s,&m,0));
 for(unsigned mode=0;mode<=24;++mode){
  assert(Ace6CoherenceDiagnosticOptIn(mode,0)==0&&Ace6CoherenceDiagnosticOptIn(mode,2)==-1);
  assert(Ace6CoherenceDiagnosticOptIn(mode,1)==(mode==23?1:-1));
 }return count;
}
