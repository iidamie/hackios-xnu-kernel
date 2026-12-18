/* SPDX-License-Identifier: MIT */
#include "S0Preflight.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL line %u: %s\n",__LINE__,#x);std::abort();}}while(0)
#include "S0VoteFixture.inc"
static Adreno830Board board;
static A830GmuBlocks blocks;
static A830VoteTables tables[2];
static std::vector<uint8_t> read(const char *dir,const char *name)
{
    std::ifstream f(std::string(dir)+"/"+name,std::ios::binary);CHECK(bool(f));
    return {(std::istreambuf_iterator<char>(f)),{}};
}
int main(int argc,char **argv)
{
    CHECK(argc==2);
    auto gmu=read(argv[1],"gen80000_gmu.bin"),sqe=read(argv[1],"gen80000_sqe.fw"),
         aqe=read(argv[1],"gen80000_aqe.fw"),zap=read(argv[1],"gen80000_zap.mbn");
    Ace6GpuFirmwareSet fw={{gmu.data(),gmu.size()},{sqe.data(),sqe.size()},{aqe.data(),aqe.size()},{zap.data(),zap.size()}};
    Ace6GpuS0Report r{};
    for(unsigned gmxc=0;gmxc<3;++gmxc)for(unsigned fuse=0;fuse<2;++fuse) {
        load({int(gmxc),false,{1,2,3},false,false});
        Ace6GpuS0Run(fw,db,fuse?0:A830VotesNoFuse,0,&board,&blocks,tables,&r);
        CHECK(r.passed&&r.phase==5&&r.firmware_ok==4&&blocks.count==15&&blocks.data==4&&blocks.end==gmu.size());
        CHECK(tables[0].levels==3&&tables[1].levels==11&&tables[0].gx_count==4&&tables[1].gx_count==12);
        CHECK(tables[0].ddr_levels==12&&tables[1].ddr_levels==12);
    }
    std::vector<uint8_t> *blobs[]={&gmu,&sqe,&aqe,&zap};
    for(unsigned i=0;i<4;++i) {
        blobs[i]->back()^=1;
        Ace6GpuS0Run(fw,db,0,0,&board,&blocks,tables,&r);
        CHECK(!r.passed&&r.phase==2&&r.firmware_ok==i&&r.firmware[i]==kIOReturnIOError);
        blobs[i]->back()^=1;
    }
    const auto length=fw.zap.length;--fw.zap.length;
    Ace6GpuS0Run(fw,db,0,0,&board,&blocks,tables,&r);
    CHECK(!r.passed&&r.phase==1);fw.zap.length=length;
    load({1,false,{1,2,3},false,true});
    Ace6GpuS0Run(fw,db,0,0,&board,&blocks,tables,&r);
    CHECK(!r.passed&&r.phase==4&&r.firmware_ok==4);
    CHECK(A830GmuFirmware::parse(gmu.data(),gmu.size()-1,&blocks)==kIOReturnBadArgument&&!blocks.count);
    CHECK(A830GmuFirmware::parse(nullptr,0,&blocks)==kIOReturnBadArgument&&!blocks.count);
    std::puts("PASS: 6 live-input-model profiles, 4 firmware corruptions, length refusal, missing resource and 2 GMU bounds controls");
}
