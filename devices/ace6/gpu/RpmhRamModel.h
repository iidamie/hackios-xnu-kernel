/* SPDX-License-Identifier: MIT */
#pragma once
/* A RAM register model, not a physical RSC mapping. It supplies completion
 * and W1C behavior for the real upstream transaction body. */
typedef struct {
    uint32_t regs[0x1800/4];
    uint32_t wait,control,status,enable,msgid,stride;
    uint32_t reads,writes,triggers,delays,bad,assertions;
    uint32_t timeout,partial,irq_extra,drop_reg,drop_value;
    int (*lock_owned)(void *);
    void *lock_cookie;
} Ace6RpmhRam;
static inline void Ace6RpmhRamInit(Ace6RpmhRam *m,unsigned major,unsigned commands)
{
    memset(m,0,sizeof *m);
    m->wait=major==2?0x10:0x20;m->control=m->wait+4;m->status=m->wait+8;m->enable=m->wait+12;
    m->msgid=major==2?0x30:0x34;m->stride=major==2?20:24;
    m->regs[0]=major<<16;m->regs[3]=commands<<27|8u<<12;
    m->regs[Sm8750RpmhTcsBase/4]=0x87;
    for(unsigned s=0;s<3;++s) {
        uint32_t b=Sm8750RpmhTcsBase+s*Sm8750RpmhTcsStride;
        m->regs[(b+m->status)/4]=1;
        for(unsigned n=0;n<commands;++n)for(unsigned f=0;f<3;++f)
            m->regs[(b+m->msgid+n*m->stride+4*f)/4]=0x5a000000u+b+n*16+f;
    }
}
static int Ace6RpmhRamAccess(Ace6RpmhRam *m,uint32_t reg)
{
    if((reg&3)||reg>=sizeof m->regs){m->bad++;return 0;}
    if(m->lock_owned) {m->assertions++;if(!m->lock_owned(m->lock_cookie)){m->bad++;return 0;}}
    return 1;
}
static uint32_t Ace6RpmhRamRead(void *p,uint32_t reg)
{
    Ace6RpmhRam *m=(Ace6RpmhRam *)p;
    if(!Ace6RpmhRamAccess(m,reg))return UINT32_MAX;
    m->reads++;return m->regs[reg/4];
}
static void Ace6RpmhRamWrite(void *p,uint32_t reg,uint32_t value)
{
    Ace6RpmhRam *m=(Ace6RpmhRam *)p;
    if(!Ace6RpmhRamAccess(m,reg))return;
    m->writes++;
    if(m->triggers&&reg==m->drop_reg&&value==m->drop_value)return;
    if(reg==Sm8750RpmhTcsBase+8){m->regs[(Sm8750RpmhTcsBase+4)/4]&=~value;return;}
    m->regs[reg/4]=value;
    for(unsigned s=0;s<3;++s){
        const uint32_t b=Sm8750RpmhTcsBase+s*Sm8750RpmhTcsStride;
        if(reg!=b+m->control||!(value&Sm8750RpmhAmcTrigger))continue;
        m->triggers++;m->regs[Sm8750RpmhTcsBase/4]|=m->irq_extra;
        m->regs[(b+m->status)/4]=m->timeout?0:1;
        if(!m->timeout)m->regs[(Sm8750RpmhTcsBase+4)/4]|=1u<<s;
        const uint32_t enable=m->regs[(b+m->enable)/4];
        for(unsigned n=0;n<16;++n)if(enable&(1u<<n))
            m->regs[(b+m->msgid+n*m->stride+12)/4]=(m->timeout||(m->partial&&!(enable>>(n+1))))?0:0x10100;
    }
}
static void Ace6RpmhRamDelay(void *p,unsigned us){(void)us;((Ace6RpmhRam *)p)->delays++;}
static inline int Ace6RpmhRamRestored(const Ace6RpmhRam *m,unsigned commands)
{
    if(m->bad)return 0;
    for(unsigned s=0;s<3;++s){
        uint32_t b=Sm8750RpmhTcsBase+s*Sm8750RpmhTcsStride;
        if(m->regs[(b+m->control)/4]||m->regs[(b+m->wait)/4]||m->regs[(b+m->enable)/4])return 0;
        for(unsigned n=0;n<commands;++n)for(unsigned f=0;f<3;++f)
            if(m->regs[(b+m->msgid+n*m->stride+4*f)/4]!=0x5a000000u+b+n*16+f)return 0;
    }
    return m->regs[Sm8750RpmhTcsBase/4]==(0x87|m->irq_extra)&&!m->regs[(Sm8750RpmhTcsBase+4)/4];
}
