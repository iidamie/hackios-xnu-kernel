#include "ClientAdmissionProbe.h"
int main(){
 Peer p;p.allocate();CHECK(!p.prepare());p.expose();CHECK(!p.owner.attach(p.adapter.programmer()));
 Ace6ClientCommandWindowPool unused;LeasedSessionPeer client(p,unused,{});
 auto env=client.environment;env.window_pool=nullptr;env.window_lease={};
 env.execute=[](void *,void (*fn)(void *),void *arg){fn(arg);return 0;};
 for(unsigned n=0;n<4;++n){
  Ace6ClientAdmissionProbe probe;CHECK(probe.run(client.task(),env)&&probe.canReturn());
  CHECK(client.held==0&&client.dropped==2*(n+1)&&p.owner.vm()->objectCount()==6);
 }
 p.stopped=true;CHECK(!p.owner.detachAfterStop());p.clearRoots();CHECK(!p.owner.retireAfterRootsCleared());p.release();
 return 0;
}
