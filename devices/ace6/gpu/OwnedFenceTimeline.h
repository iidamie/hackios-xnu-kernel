/* SPDX-License-Identifier: MIT */
#ifndef ACE6_OWNED_FENCE_TIMELINE_H
#define ACE6_OWNED_FENCE_TIMELINE_H
/* The physical ring is shared. Numeric ordering alone does not prove that a
 * fence belongs to this queue. Retain exact ownership for the connection's
 * lifetime, merging consecutive fences but never filling another queue's gap.
 * Metadata is reserved before any DMA publication; allocation failure cannot
 * leave an accepted job without a corresponding ownership record.
 * All access is serialized by the VM owner / publisher's call lock. */
class Ace6OwnedFenceTimeline final {
 struct Range {uint32_t first=0,last=0;Range *next=nullptr;};
 Range *head_=nullptr,*tail_=nullptr;
 uint32_t completed_=1;
public:
 Ace6OwnedFenceTimeline()=default;
 Ace6OwnedFenceTimeline(const Ace6OwnedFenceTimeline&)=delete;
 Ace6OwnedFenceTimeline&operator=(const Ace6OwnedFenceTimeline&)=delete;
 ~Ace6OwnedFenceTimeline(){while(head_){auto *next=head_->next;delete head_;head_=next;}}
 class Reservation final {
  Ace6OwnedFenceTimeline &owner_;Range *range_;
 public:
  explicit Reservation(Ace6OwnedFenceTimeline &owner):owner_(owner),range_(new Range){}
  Reservation(const Reservation&)=delete;
  Reservation&operator=(const Reservation&)=delete;
  ~Reservation(){delete range_;}
  bool ready()const{return range_!=nullptr;}
  bool publish(uint32_t fence){
   if(!range_||fence<2||(owner_.tail_&&fence<=owner_.tail_->last))return false;
   if(owner_.tail_&&owner_.tail_->last==fence-1)owner_.tail_->last=fence;
   else{range_->first=range_->last=fence;
    if(owner_.tail_)owner_.tail_->next=range_;else owner_.head_=range_;
    owner_.tail_=range_;range_=nullptr;}
   return true;
  }
 };
 bool owns(uint64_t fence)const{
  if(fence<2||fence>UINT32_MAX)return false;
  for(const Range *r=head_;r;r=r->next){
   if(fence<r->first)return false;if(fence<=r->last)return true;
  }return false;
 }
 bool completed(uint64_t fence)const{return owns(fence)&&fence<=completed_;}
 bool complete(uint32_t fence){
  if(!owns(fence)||fence<completed_)return false;completed_=fence;return true;
 }
};
#endif
