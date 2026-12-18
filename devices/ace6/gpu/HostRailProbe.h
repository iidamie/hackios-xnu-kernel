/* SPDX-License-Identifier: MIT */
#pragma once
/* Include Sm8750Rpmh.h first. Shared HLOS votes have no readable prior value.
 * Request each rail's table maximum, never a guessed lower floor; retain the
 * requests until a hardware reset. Restored TCS configuration is a separate fact. */
typedef struct {
    int first,repeat;
    uint32_t passed,idempotent,mx,cx,mx_vlvl,cx_vlvl,sent,held;
} Ace6HostRailReport;
static inline int Ace6HostRailRun(Sm8750RpmhHost *host,Ace6HostRailReport *report)
{
    if(!host||!host->res||!host->drv2||!report)return Sm8750RpmhArgument;
    memset(report,0,sizeof *report);report->repeat=Sm8750RpmhArgument;
    /* An existing host session is not reused or reset by this diagnostic. */
    if(host->held||host->sent)return Sm8750RpmhBusy;
    uint32_t mx=0,cx=0;
    int rc=Sm8750RpmhArcTop(&host->res->mx,&mx);
    if(!rc)rc=Sm8750RpmhArcTop(&host->res->cx,&cx);
    if(rc)return rc;
    if(host->res->mx.vlvl[mx]<Sm8750RpmhLowSvs||host->res->cx.vlvl[cx]<Sm8750RpmhLowSvs||
       host->res->mx.addr==host->res->cx.addr)return Sm8750RpmhCorrupt;
    report->first=Sm8750RpmhHostRails(host,1);
    report->sent=host->sent;report->held=host->held;
    if(report->first)return report->first;
    report->mx=host->mx_hlvl;report->cx=host->cx_hlvl;
    if(report->mx>=host->res->mx.count||report->cx>=host->res->cx.count)return Sm8750RpmhCorrupt;
    report->mx_vlvl=host->res->mx.vlvl[report->mx];
    report->cx_vlvl=host->res->cx.vlvl[report->cx];
    const uint32_t sent=host->sent;
    report->repeat=Sm8750RpmhHostRails(host,1);
    report->idempotent=!report->repeat&&host->sent==sent;
    report->passed=report->idempotent&&sent==1&&host->held==Sm8750RpmhHeldRails&&
        host->request.count==2&&host->request.wait_mask==3&&
        host->request.cmd[0].addr==host->res->mx.addr&&host->request.cmd[0].data==report->mx&&
        host->request.cmd[1].addr==host->res->cx.addr&&host->request.cmd[1].data==report->cx&&
        report->mx_vlvl>=Sm8750RpmhLowSvs&&report->cx_vlvl>=Sm8750RpmhLowSvs;
    return report->passed?Sm8750RpmhOk:Sm8750RpmhCorrupt;
}
