/* SPDX-License-Identifier: MIT */
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
extern int hakios_ace6_gpu_fill_diagnostic(unsigned,uint32_t [4]);
#endif
#define A6DQ(x) __atomic_load_n(&(x),__ATOMIC_RELAXED)
static int a6_gpu_saved_diagnostics(unsigned page,char *out,unsigned bytes)
{
 uint32_t v[4]={0};const Ace6HfiReport *h=hakios_ace6_gpu_hfi_report();
 const Ace6ZapMapReport *z=hakios_ace6_gpu_zap_mapping_report();
 const Ace6ExactZapReport *e=hakios_ace6_zap_window_report();
 const Ace6ZapSessionReport *a=hakios_ace6_gpu_zap_report();
 const Ace6CpMemoryReport *c=hakios_ace6_gpu_cp_memory_report();
 if(page>=111){
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
  if(hakios_ace6_gpu_fill_diagnostic(page-111,v))return Ace6GpuDiagnosticFormat(page,v,out,bytes);
#endif
  if(!Ace6CoherenceDiagnosticWords(page,hakios_ace6_gpu_coherence_report(),&ace6_cp_init.coherence,c,v))return 0;
  return Ace6GpuDiagnosticFormat(page,v,out,bytes);
 }
 switch(page){
 case 4:v[0]=A6DQ(ace6_gmu_boot.phase);v[1]=A6DQ(ace6_gmu_boot.step);v[2]=A6DQ(ace6_gmu_boot.code);v[3]=A6DQ(ace6_gmu_boot.stop_code);break;
 case 5:v[0]=A6DQ(ace6_gmu_boot.init_result);v[1]=A6DQ(ace6_gmu_boot.hfi_status);v[2]=A6DQ(ace6_gmu_boot.init_us);v[3]=A6DQ(ace6_gmu_boot.hfi_us);break;
 case 6:v[0]=A6DQ(ace6_gmu_boot.reset);v[1]=A6DQ(ace6_gmu_boot.gx);v[2]=A6DQ(ace6_gmu_boot.halt_ack);v[3]=A6DQ(ace6_gmu_boot.tcs_idle);break;
 case 7:v[0]=A6DQ(ace6_gmu_boot.rsc_before);v[1]=A6DQ(ace6_gmu_boot.rsc_after);v[2]=A6DQ(ace6_gmu_boot.seq_busy);v[3]=A6DQ(ace6_gmu_boot.last_offset);break;
 case 8:v[0]=A6DQ(ace6_gmu_boot.last_value);v[1]=A6DQ(ace6_gmu_boot.expected);v[2]=A6DQ(ace6_gmu_boot.reads);v[3]=A6DQ(ace6_gmu_boot.writes);break;
 case 9:v[0]=A6DQ(ace6_context_lease.phase);v[1]=A6DQ(ace6_context_lease.step);v[2]=A6DQ(ace6_context_lease.code);v[3]=A6DQ(ace6_context_lease.prepared);break;
 case 10:v[0]=A6DQ(ace6_context_lease.last_offset);v[1]=A6DQ(ace6_context_lease.last_value);v[2]=A6DQ(ace6_context_lease.expected);v[3]=A6DQ(ace6_context_lease.enabled);break;
 case 11:v[0]=A6DQ(ace6_stream_lease.phase);v[1]=A6DQ(ace6_stream_lease.step);v[2]=A6DQ(ace6_stream_lease.code);v[3]=A6DQ(ace6_stream_lease.routed);break;
 case 12:v[0]=A6DQ(ace6_gmu_stage.phase);v[1]=A6DQ(ace6_gmu_stage.step);v[2]=A6DQ(ace6_gmu_stage.code);v[3]=A6DQ(ace6_gmu_stage.writes);break;
 case 13:v[0]=A6DQ(ace6_tree_lease.phase);v[1]=A6DQ(ace6_scm_gate.phase);v[2]=A6DQ(ace6_cx_lease.phase);v[3]=A6DQ(ace6_context_lease.prepared);break;
 case 14:v[0]=A6DQ(ace6_gmu_boot.configs);v[1]=A6DQ(ace6_gmu_boot.release_attempted);v[2]=A6DQ(ace6_gmu_boot.stopped);v[3]=A6DQ(ace6_gmu_boot.completed);break;
 case 15:v[0]=A6DQ(ace6_gmu_boot.quarantines);v[1]=A6DQ(ace6_gmu_boot.denied);v[2]=A6DQ(ace6_gmu_boot.memory_armed);v[3]=A6DQ(ace6_gmu_boot.memory_quiesced);break;
 case 16:v[0]=A6DQ(ace6_gmu_boot.request_echo);v[1]=A6DQ(ace6_gmu_boot.ack_echo);v[2]=A6DQ(ace6_gmu_boot.rscc_us);v[3]=A6DQ(ace6_gmu_boot.rscc_diag_valid);break;
 case 17:v[0]=A6DQ(ace6_gmu_boot.request_after);v[1]=A6DQ(ace6_gmu_boot.ack_after);v[2]=A6DQ(ace6_gmu_boot.seq_after);v[3]=A6DQ(ace6_gmu_boot.gx_after);break;
 case 18:v[0]=A6DQ(ace6_gmu_boot.platform_after[0]);v[1]=A6DQ(ace6_gmu_boot.platform_after[1]);v[2]=A6DQ(ace6_gmu_boot.platform_after[2]);v[3]=A6DQ(ace6_gmu_boot.platform_after[3]);break;
 case 19:v[0]=A6DQ(ace6_gmu_boot.platform_after[4]);v[1]=A6DQ(ace6_gmu_boot.platform_after[5]);v[2]=A6DQ(ace6_gmu_boot.platform_after[6]);v[3]=A6DQ(ace6_gmu_boot.platform_after[7]);break;
 case 20:v[0]=A6DQ(ace6_gmu_boot.platform_after[8]);v[1]=A6DQ(ace6_gmu_boot.platform_after[9]);v[2]=A6DQ(ace6_gmu_boot.platform_after[10]);v[3]=A6DQ(ace6_gmu_boot.platform_after[11]);break;
 case 21:v[0]=A6DQ(ace6_gmu_boot.platform_after[12]);v[1]=A6DQ(ace6_gmu_boot.platform_after[13]);v[2]=A6DQ(ace6_gmu_boot.platform_after[14]);v[3]=A6DQ(ace6_gmu_boot.platform_after[15]);break;
 case 22:v[0]=A6DQ(ace6_gmu_boot.platform_valid);v[1]=A6DQ(ace6_gmu_boot.tcs_after_idle);v[2]=A6DQ(ace6_gmu_boot.rscc_us);v[3]=A6DQ(ace6_gmu_boot.step);break;
 case 23:v[0]=A6DQ(h->phase);v[1]=A6DQ(h->rc);v[2]=A6DQ(h->sent);v[3]=A6DQ(h->acks);break;
 case 24:v[0]=A6DQ(h->step);v[1]=A6DQ(h->reason);v[2]=A6DQ(h->io_failed);v[3]=A6DQ(h->timeouts);break;
 case 25:v[0]=A6DQ(h->hdr);v[1]=A6DQ(h->value);v[2]=A6DQ(h->expected);v[3]=A6DQ(h->locks);break;
 case 26:v[0]=A6DQ(h->status[0]);v[1]=A6DQ(h->status[1]);v[2]=A6DQ(h->status[2]);v[3]=A6DQ(h->status[3]);break;
 case 27:v[0]=A6DQ(h->status[4]);v[1]=A6DQ(h->status[5]);v[2]=A6DQ(h->status[6]);v[3]=A6DQ(h->status[7]);break;
 case 28:v[0]=A6DQ(h->status[8]);v[1]=A6DQ(h->status[9]);v[2]=A6DQ(ace6_gmu_boot.protocol_enabled);v[3]=A6DQ(ace6_gmu_boot.protocol_done);break;
 case 29:v[0]=hakios_ace6_gpu_hfi_can_return();v[1]=A6DQ(h->raw_acks);v[2]=A6DQ(h->stale_acks);v[3]=A6DQ(ace6_gmu_boot.memory_quiesced);break;
 case 30:v[0]=A6DQ(ace6_gmu_boot.cycle_enabled);v[1]=A6DQ(ace6_gmu_boot.cycle_phase);v[2]=A6DQ(ace6_gmu_boot.cycle_completed);v[3]=A6DQ(ace6_gmu_boot.cycle_denied);break;
 case 31:v[0]=A6DQ(ace6_gmu_boot.cycle_first_seq);v[1]=A6DQ(ace6_gmu_boot.cycle_wake_ack);v[2]=A6DQ(ace6_gmu_boot.cycle_awake_seq);v[3]=A6DQ(ace6_gmu_boot.cycle_wake_status);break;
 case 32:v[0]=A6DQ(ace6_gmu_boot.cycle_resleep_status);v[1]=A6DQ(ace6_gmu_boot.cycle_final_seq);v[2]=A6DQ(ace6_gmu_boot.cycle_final_status);v[3]=A6DQ(ace6_gmu_boot.cycle_reset);break;
 case 33:v[0]=A6DQ(ace6_gmu_boot.cycle_request_before);v[1]=A6DQ(ace6_gmu_boot.cycle_sleep_before);v[2]=A6DQ(ace6_gmu_boot.cycle_wake_us);v[3]=A6DQ(ace6_gmu_boot.cycle_resleep_us);break;
 case 34:v[0]=A6DQ(h->vote_enabled);v[1]=A6DQ(h->vote_level);v[2]=A6DQ(h->vote_bus);v[3]=A6DQ(h->vote_khz);break;
 case 35:v[0]=A6DQ(h->votes);v[1]=A6DQ(h->vote_header);v[2]=A6DQ(h->gx_vote);v[3]=A6DQ(h->dep_vote);break;
 case 36:v[0]=A6DQ(ace6_gx_lease.phase);v[1]=A6DQ(ace6_gx_lease.step);v[2]=A6DQ(ace6_gx_lease.code);v[3]=A6DQ(ace6_gx_lease.quarantines);break;
 case 37:v[0]=A6DQ(ace6_gx_lease.before_info);v[1]=A6DQ(ace6_gx_lease.ack_received);v[2]=A6DQ(ace6_gx_lease.ack_us);v[3]=A6DQ(ace6_gx_lease.gx_status);break;
 case 38:v[0]=A6DQ(ace6_gx_lease.gdscr_before);v[1]=A6DQ(ace6_gx_lease.gdscr_after);v[2]=A6DQ(ace6_gx_lease.cfg_after);v[3]=A6DQ(ace6_gx_lease.rails_retained);break;
 case 39:v[0]=A6DQ(ace6_gx_lease.ready);v[1]=A6DQ(ace6_gx_lease.quiet);v[2]=A6DQ(ace6_gx_lease.stopped);v[3]=A6DQ(ace6_gx_lease.finished);break;
 case 40:v[0]=A6DQ(ace6_gx_lease.reads);v[1]=A6DQ(ace6_gx_lease.writes);v[2]=A6DQ(ace6_gx_lease.denied);v[3]=A6DQ(ace6_gx_lease.polls);break;
 case 41:v[0]=A6DQ(ace6_gx_lease.request_cleared);v[1]=A6DQ(ace6_gx_lease.gx_on_us);v[2]=A6DQ(ace6_gx_lease.collapse_us);v[3]=A6DQ(ace6_gx_lease.ack);break;
 case 42:v[0]=A6DQ(z->phase);v[1]=A6DQ(z->step);v[2]=A6DQ(z->code);v[3]=A6DQ(z->mapped);break;
 case 43:v[0]=A6DQ(z->unmapped);v[1]=A6DQ(z->rw_mask);v[2]=A6DQ(z->fault_mask);v[3]=A6DQ(z->page_bytes);break;
 case 44:v[0]=A6DQ(z->va_lo);v[1]=A6DQ(z->va_hi);v[2]=A6DQ(z->length);v[3]=A6DQ(z->offset);break;
 case 45:v[0]=A6DQ(z->par_lo[0]);v[1]=A6DQ(z->par_lo[1]);v[2]=A6DQ(z->par_lo[2]);v[3]=A6DQ(z->par_lo[3]);break;
 case 46:v[0]=A6DQ(z->par_hi[0]);v[1]=A6DQ(z->par_hi[1]);v[2]=A6DQ(z->par_hi[2]);v[3]=A6DQ(z->par_hi[3]);break;
 case 47:v[0]=A6DQ(z->after_lo[0]);v[1]=A6DQ(z->after_lo[1]);v[2]=A6DQ(z->after_lo[2]);v[3]=A6DQ(z->after_lo[3]);break;
 case 48:v[0]=A6DQ(z->after_hi[0]);v[1]=A6DQ(z->after_hi[1]);v[2]=A6DQ(z->after_hi[2]);v[3]=A6DQ(z->after_hi[3]);break;
 case 49:v[0]=A6DQ(z->tcr_lo);v[1]=A6DQ(z->tcr_hi);v[2]=A6DQ(z->base_lo);v[3]=A6DQ(z->base_hi);break;
 case 50:v[0]=A6DQ(e->phase);v[1]=A6DQ(e->step);v[2]=A6DQ(e->code);v[3]=A6DQ(e->allocated);break;
 case 51:v[0]=A6DQ(e->mapped);v[1]=A6DQ(e->unmapped);v[2]=A6DQ(e->freed);v[3]=A6DQ(e->stores);break;
 case 52:v[0]=A6DQ(e->va_lo);v[1]=A6DQ(e->va_hi);v[2]=A6DQ(e->expanded);v[3]=A6DQ(e->flushes);break;
 case 53:v[0]=A6DQ(e->live_lo[0]);v[1]=A6DQ(e->live_lo[1]);v[2]=A6DQ(e->live_lo[2]);v[3]=A6DQ(e->live_lo[3]);break;
 case 54:v[0]=A6DQ(e->live_hi[0]);v[1]=A6DQ(e->live_hi[1]);v[2]=A6DQ(e->live_hi[2]);v[3]=A6DQ(e->live_hi[3]);break;
 case 55:v[0]=A6DQ(e->before_lo[0]);v[1]=A6DQ(e->before_lo[1]);v[2]=A6DQ(e->before_lo[2]);v[3]=A6DQ(e->before_lo[3]);break;
 case 56:v[0]=A6DQ(e->after_lo[0]);v[1]=A6DQ(e->after_lo[1]);v[2]=A6DQ(e->after_lo[2]);v[3]=A6DQ(e->after_lo[3]);break;
 case 57:v[0]=A6DQ(a->phase);v[1]=A6DQ(a->step);v[2]=A6DQ(a->code);v[3]=A6DQ(a->metadata_phase);break;
 case 58:v[0]=A6DQ(a->gate_phase);v[1]=A6DQ(a->gate_stage);v[2]=A6DQ(a->attempted);v[3]=A6DQ(a->completed);break;
 case 59:v[0]=A6DQ(a->region_active);v[1]=A6DQ(a->mapped);v[2]=A6DQ(a->unmapped);v[3]=A6DQ(a->denied);break;
 case 60:v[0]=A6DQ(a->meta_lo);v[1]=A6DQ(a->meta_hi);v[2]=A6DQ(a->metadata_bytes);v[3]=A6DQ(a->span);break;
 case 61:v[0]=A6DQ(a->loaded_bytes);v[1]=A6DQ(a->padding_checked);v[2]=A6DQ(a->calls);v[3]=A6DQ(a->elapsed_us);break;
 case 62:v[0]=A6DQ(a->fid[0]);v[1]=A6DQ(a->fid[1]);v[2]=A6DQ(a->fid[2]);v[3]=A6DQ(a->fid[3]);break;
 case 63:v[0]=A6DQ(a->status[0]);v[1]=A6DQ(a->status[1]);v[2]=A6DQ(a->status[2]);v[3]=A6DQ(a->status[3]);break;
 case 64:v[0]=A6DQ(a->x0_lo[0]);v[1]=A6DQ(a->x0_lo[1]);v[2]=A6DQ(a->x0_lo[2]);v[3]=A6DQ(a->x0_lo[3]);break;
 case 65:v[0]=A6DQ(a->x0_hi[0]);v[1]=A6DQ(a->x0_hi[1]);v[2]=A6DQ(a->x0_hi[2]);v[3]=A6DQ(a->x0_hi[3]);break;
 case 66:v[0]=A6DQ(a->x1_lo[0]);v[1]=A6DQ(a->x1_lo[1]);v[2]=A6DQ(a->x1_lo[2]);v[3]=A6DQ(a->x1_lo[3]);break;
 case 67:v[0]=A6DQ(a->x1_hi[0]);v[1]=A6DQ(a->x1_hi[1]);v[2]=A6DQ(a->x1_hi[2]);v[3]=A6DQ(a->x1_hi[3]);break;
 case 68:v[0]=A6DQ(a->n_calls[0]);v[1]=A6DQ(a->n_calls[1]);v[2]=A6DQ(a->n_calls[2]);v[3]=A6DQ(a->n_calls[3]);break;
 case 69:v[0]=A6DQ(c->phase);v[1]=A6DQ(c->enabled);v[2]=A6DQ(c->prepared);v[3]=A6DQ(c->published);break;
 case 70:v[0]=A6DQ(c->checked);v[1]=A6DQ(c->released);v[2]=A6DQ(c->code);v[3]=A6DQ(c->active);break;
 case 71:v[0]=A6DQ(c->bytes);v[1]=A6DQ(c->table_bytes);v[2]=A6DQ(c->sqe_bytes);v[3]=A6DQ(c->aqe_bytes);break;
 case 72:v[0]=A6DQ(c->table_lo);v[1]=A6DQ(c->table_hi);v[2]=A6DQ(c->data_lo);v[3]=A6DQ(c->data_hi);break;
 case 73:v[0]=A6DQ(ace6_cp_init.phase);v[1]=A6DQ(ace6_cp_init.step);v[2]=A6DQ(ace6_cp_init.code);v[3]=A6DQ(ace6_cp_init.quarantines);break;
 case 74:v[0]=A6DQ(ace6_cp_init.init_index);v[1]=A6DQ(ace6_cp_init.init_done);v[2]=A6DQ(ace6_cp_init.stop_done);v[3]=A6DQ(ace6_cp_init.denied);break;
 case 75:v[0]=A6DQ(ace6_cp_init.reads);v[1]=A6DQ(ace6_cp_init.writes);v[2]=A6DQ(ace6_cp_init.barriers);v[3]=A6DQ(ace6_cp_init.polls);break;
 case 76:v[0]=A6DQ(ace6_cp_init.sqe_after);v[1]=A6DQ(ace6_cp_init.gx_ack);v[2]=A6DQ(ace6_cp_init.client_ack);v[3]=A6DQ(ace6_cp_init.arb_ack);break;
 case 77:v[0]=A6DQ(a6ci_report.rc);v[1]=A6DQ(a6ci_report.step);v[2]=A6DQ(a6ci_report.reason);v[3]=A6DQ(a6ci_report.reg_lo);break;
 case 78:v[0]=A6DQ(a6ci_report.value_lo);v[1]=A6DQ(a6ci_report.expect_lo);v[2]=A6DQ(a6ci_report.reg_hi);v[3]=A6DQ(a6ci_report.hw_inits);break;
 case 79:v[0]=A6DQ(a6ci_gpu_window.maps);v[1]=A6DQ(a6ci_gpu_window.releases);v[2]=A6DQ(a6ci_gpu_window.active);v[3]=A6DQ(a6ci_gpu_window.errors);break;
 case 80:v[0]=A6DQ(ace6_gx_lease.hold_oob);v[1]=A6DQ(ace6_gx_lease.held_oob);v[2]=A6DQ(ace6_gx_lease.request_cleared);v[3]=A6DQ(ace6_cp_init.aperture_after);break;
 case 81:v[0]=A6DQ(ace6_cp_init.setup_required);v[1]=A6DQ(ace6_cp_init.setup_index);v[2]=A6DQ(ace6_cp_init.microcode_done);v[3]=A6DQ(ace6_cp_init.ring_done);break;
 case 82:v[0]=A6DQ(a6ci_report.setup_rc);v[1]=A6DQ(a6ci_report.ring_detached);v[2]=A6DQ(a6ci_report.rptr);v[3]=A6DQ(a6ci_report.wptr);break;
 case 83:v[0]=A6DQ(ace6_cp_init.exec_required);v[1]=A6DQ(ace6_cp_init.exec_sqe_writes);v[2]=A6DQ(ace6_cp_init.exec_wptr_writes);v[3]=A6DQ(ace6_cp_init.exec_done);break;
 case 84:v[0]=A6DQ(a6ci_report.exec_rc);v[1]=A6DQ(a6ci_report.cp_starts);v[2]=A6DQ(a6ci_report.target);v[3]=A6DQ(a6ci_report.shadow);break;
 case 85:v[0]=A6DQ(ace6_cp_init.exec_sqe);v[1]=A6DQ(ace6_cp_init.exec_rptr);v[2]=A6DQ(ace6_cp_init.exec_bv);v[3]=A6DQ(a6ci_report.bv_shadow);break;
 case 86:v[0]=A6DQ(ace6_cp_init.exec_rbbm);v[1]=A6DQ(ace6_cp_init.exec_irq);v[2]=A6DQ(ace6_cp_init.exec_global);v[3]=A6DQ(ace6_cp_init.exec_cx);break;
 case 87:v[0]=A6DQ(a6ci_report.route);v[1]=A6DQ(a6ci_report.sgfsr_before);v[2]=A6DQ(a6ci_report.sgfsr_after);v[3]=A6DQ(a6ci_report.health_reads);break;
 case 88:v[0]=A6DQ(a6ci_report.idle_us);v[1]=A6DQ(a6ci_report.gmu_info);v[2]=A6DQ(a6ci_report.gmu_init);v[3]=A6DQ(ace6_cp_init.exec_fence);break;
 case 89:v[0]=A6DQ(a6ci_report.sticky_gfsr);v[1]=A6DQ(a6ci_report.sticky_cb0);v[2]=A6DQ(a6ci_report.sticky_cb2);v[3]=A6DQ(a6ci_report.ring_detached);break;
 case 90:v[0]=A6DQ(c->execution_armed);v[1]=A6DQ(c->execution_stopped);v[2]=A6DQ(c->immutable_checked);v[3]=A6DQ(c->mutable_bytes);break;
 case 91:v[0]=A6DQ(ace6_cp_init.secure_required);v[1]=A6DQ(ace6_cp_init.secure_wptr_writes);v[2]=A6DQ(ace6_cp_init.secure_done);v[3]=A6DQ(a6ci_report.secure_rc);break;
 case 92:v[0]=A6DQ(a6ci_report.secure_exits);v[1]=A6DQ(a6ci_report.secure_target);v[2]=A6DQ(a6ci_report.secure_shadow);v[3]=A6DQ(a6ci_report.secure_idle_us);break;
 case 93:v[0]=A6DQ(ace6_cp_init.secure_rptr);v[1]=A6DQ(ace6_cp_init.secure_bv);v[2]=A6DQ(a6ci_report.secure_bv_shadow);v[3]=A6DQ(ace6_cp_init.secure_fence);break;
 case 94:v[0]=A6DQ(ace6_cp_init.secure_rbbm);v[1]=A6DQ(ace6_cp_init.secure_irq);v[2]=A6DQ(ace6_cp_init.secure_global);v[3]=A6DQ(ace6_cp_init.secure_cx);break;
 case 95:v[0]=A6DQ(a6ci_report.zap_authenticated);v[1]=A6DQ(a6ci_report.zap_resident_seen);v[2]=A6DQ(a6ci_report.zap_shutdown);v[3]=A6DQ(a6ci_report.ring_detached);break;
 case 96:v[0]=A6DQ(c->secure_armed);v[1]=A6DQ(c->secure_completed);v[2]=A6DQ(c->immutable_checked);v[3]=A6DQ(c->mutable_bytes);break;
 case 97:v[0]=A6DQ(a->hold_for_cp);v[1]=A6DQ(a->authenticated);v[2]=A6DQ(a->cp_stop_proven);v[3]=A6DQ(a->shutdown_completed);break;
 case 98:v[0]=A6DQ(ace6_cp_init.post.required);v[1]=A6DQ(ace6_cp_init.post.done);v[2]=A6DQ(ace6_cp_init.post.index);v[3]=A6DQ(ace6_cp_init.post.samples);break;
 case 99:v[0]=A6DQ(ace6_cp_init.post.reads);v[1]=A6DQ(ace6_cp_init.post.writes);v[2]=A6DQ(ace6_cp_init.post.barriers);v[3]=A6DQ(ace6_cp_init.post.all_ones);break;
 case 100:v[0]=A6DQ(ace6_cp_init.post.gmem);v[1]=A6DQ(ace6_cp_init.post.aperture);v[2]=A6DQ(ace6_cp_init.post.checked);v[3]=A6DQ(ace6_cp_init.post.page_hash);break;
 case 101:v[0]=A6DQ(c->post_armed);v[1]=A6DQ(c->post_committed);v[2]=A6DQ(c->post_checked);v[3]=A6DQ(c->post_hash);break;
 case 102:v[0]=A6DQ(c->post_retired);v[1]=A6DQ(c->post_retire_hash);v[2]=A6DQ(c->immutable_checked);v[3]=A6DQ(c->mutable_bytes);break;
 case 103:v[0]=A6DQ(ace6_cp_init.memwrite.phase);v[1]=A6DQ(ace6_cp_init.memwrite.kicks);v[2]=A6DQ(ace6_cp_init.memwrite.completed);v[3]=A6DQ(ace6_cp_init.memwrite.stopped);break;
 case 104:v[0]=A6DQ(a6ci_report.mw_rc);v[1]=A6DQ(a6ci_report.mw_seq);v[2]=A6DQ(a6ci_report.mw_observed);v[3]=A6DQ(a6ci_report.mw_scratch);break;
 case 105:v[0]=A6DQ(ace6_cp_init.mw_rptr);v[1]=A6DQ(a6ci_report.mw_shadow);v[2]=A6DQ(a6ci_report.mw_bv);v[3]=A6DQ(a6ci_report.mw_retired_fence);break;
 case 106:v[0]=A6DQ(ace6_cp_init.mw_irq_mask);v[1]=A6DQ(ace6_cp_init.mw_scratch_reg);v[2]=A6DQ(a6ci_report.mw_idle);v[3]=A6DQ(ace6_cp_init.mw_irq);break;
 case 107:v[0]=A6DQ(c->memwrite_armed);v[1]=A6DQ(c->memwrite_stopped);v[2]=A6DQ(c->memwrite_fence);v[3]=A6DQ(c->memwrite_scratch);break;
 case 108:v[0]=A6DQ(c->phase);v[1]=A6DQ(c->active);v[2]=A6DQ(c->immutable_checked);v[3]=A6DQ(c->mutable_bytes);break;
 case 109:v[0]=A6DQ(ace6_cp_init.memwrite.submitted);v[1]=A6DQ(ace6_cp_init.memwrite.retired);v[2]=A6DQ(ace6_cp_init.mw_rbbm);v[3]=A6DQ(ace6_cp_init.mw_cx);break;
 case 110:v[0]=A6DQ(ace6_cp_init.mw_global);v[1]=A6DQ(c->released);v[2]=A6DQ(c->post_retired);v[3]=A6DQ(ace6_cp_init.memwrite.code);break;
 default:return 0;
 }
 return Ace6GpuDiagnosticFormat(page,v,out,bytes);
}
#undef A6DQ
