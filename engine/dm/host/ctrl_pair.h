// Discovery policy, independent of the radio. Addresses are used only in
// memory. A completed scan without a device is the evidence it left pairing
// mode. A canceled scan or closing and reopening the guide is not.
#pragma once
#include "pad_glyph.h"
enum { PAIR_NONE, PAIR_QUEUED, PAIR_TRYING, PAIR_WAIT_INPUT, PAIR_FAILED, PAIR_READY, PAIR_SKIP };
enum { PAIR_LIMIT=32 };
typedef struct {
    uint64_t id;
    pad_kind kind;
    unsigned order, seen;
    int state, paired, minor;
    double found, observed;
} pair_device;
typedef struct {
    pair_device list[PAIR_LIMIT];
    int open, air;
    unsigned order, scan;
    int fallback;
} pair_queue;
static inline pair_device *pair_find(pair_queue *q,uint64_t id) {
    for(int i=0;i<PAIR_LIMIT;i++) if(q->list[i].id==id)return q->list+i;
    return NULL;
}
static inline int pair_allowed(const pair_queue *q) { return q->open && !q->air; }
static inline void pair_enable(pair_queue *q,int open,int air) {
    q->open=open; q->air=air;
    if(!open)q->fallback=0;
    if(!pair_allowed(q))for(int i=0;i<PAIR_LIMIT;i++) if(q->list[i].id) q->list[i].state=PAIR_SKIP;
}
static inline int pair_gamepad(int major,int minor) {
    return major==5 && (minor==1 || minor==2); // Exact class. Reject keyboard and pointer bits too.
}
// Only live inquiry responses reach this queue. Being saved is not a reason
// to discard a fresh request, but is never a reason to start one either.
static inline pair_device *pair_found(pair_queue *q,uint64_t id,int major,int minor,int paired,int connected,pad_kind k,double now) {
    if(!pair_allowed(q)||!id||!pair_gamepad(major,minor))return NULL;
    pair_device *d=pair_find(q,id);
    if(d)d->seen=q->scan;
    if(connected) { if(d && d->state==PAIR_QUEUED)d->state=PAIR_SKIP; return NULL; }
    if(d)return d;
    if(!(d=pair_find(q,0)))return NULL;
    q->fallback=0;
    *d=(pair_device){.id=id,.kind=k,.seen=q->scan,.state=PAIR_QUEUED,.found=now,.observed=now,
                     .paired=paired,.minor=minor,.order=++q->order};
    return d;
}
static inline void pair_scan_done(pair_queue *q,int complete) {
    if(!pair_allowed(q))return;
    for(int i=0;i<PAIR_LIMIT;i++) {
        pair_device *d=q->list+i;
        if(!d->id)continue;
        if(!complete) {
            if(d->state==PAIR_QUEUED && d->seen==q->scan)*d=(pair_device){0};
            continue;
        }
        if(d->seen==q->scan)continue;
        if(d->state==PAIR_SKIP || d->state==PAIR_FAILED || d->state==PAIR_READY) *d=(pair_device){0};
        else if(d->state==PAIR_QUEUED)d->state=PAIR_FAILED;
    }
}
static inline pair_device *pair_next(pair_queue *q) {
    if(!pair_allowed(q))return NULL;
    pair_device *first=NULL;
    for(int i=0;i<PAIR_LIMIT;i++) {
        pair_device *d=q->list+i;
        if(d->state==PAIR_TRYING || d->state==PAIR_WAIT_INPUT)return NULL;
        if(d->state==PAIR_QUEUED && (!first || d->order<first->order))first=d;
    }
    return first;
}
static inline int pair_begin(pair_queue *q,pair_device *d,int already) {
    if(!d || d!=pair_next(q))return 0;
    d->state=already ? PAIR_SKIP : PAIR_TRYING;
    return !already;
}
static inline void pair_finished(pair_queue *q,uint64_t id,int success) {
    pair_device *d=pair_find(q,id);
    if(d && d->state==PAIR_TRYING) { d->state=success?PAIR_WAIT_INPUT:PAIR_FAILED; if(!success)q->fallback=1; }
}
static inline void pair_tick(pair_queue *q,double now) {
    for(int i=0;i<PAIR_LIMIT;i++) {
        pair_device *d=q->list+i;
        if(d->state>=PAIR_QUEUED && d->state<=PAIR_WAIT_INPUT && now-d->found>=30) { d->state=PAIR_FAILED; q->fallback=1; }
    }
}
static inline void pair_input(pair_queue *q,uint64_t id) {
    pair_device *d=pair_find(q,id);
    if(pair_allowed(q) && d && d->state>=PAIR_TRYING && d->state<=PAIR_FAILED) { d->state=PAIR_READY; q->fallback=0; }
}

typedef struct {
    int state, air, count, failed, focus, setup, settingUp, manual, refresh, wake;
    pad_kind kind, hand, pending[8];
    uint32_t connected;
} pair_display;
static inline int pair_column(pad_kind kind) {
    switch(pad_kind_make(kind)) {
    case PAD_XBOX:return 0;
    case PAD_PLAYSTATION:return 1;
    case PAD_PRO:return 2;
    case PAD_JOYCON_L:case PAD_JOYCON_R:case PAD_JOYCONS:return 3;
    case PAD_PRO2:return 4;
    case PAD_JOYCON2_L:case PAD_JOYCON2_R:case PAD_JOYCONS2:return 5;
    default:return 6;
    }
}
static inline pair_display pair_display_now(pair_queue *q,double now) {
    pair_display v={.air=q->air,.failed=q->fallback};
    unsigned latest=0, first=0;
    for(int i=0;i<PAIR_LIMIT;i++) {
        pair_device *d=q->list+i;
        if(!d->id || d->state==PAIR_SKIP)continue;
        if(d->state==PAIR_FAILED && now-d->found>=30)v.failed=1;
        if(d->state==PAIR_READY)v.connected|=1u<<pair_column(d->kind);
        else if(d->state!=PAIR_FAILED && v.count<8)v.pending[v.count++]=d->kind;
        if(d->state>=PAIR_QUEUED && d->state<=PAIR_WAIT_INPUT) {
            if(!first || d->order<first) { first=d->order; v.kind=d->kind; v.state=d->state; }
        } else if(!first && d->order>latest) { latest=d->order; v.kind=d->kind; v.state=d->state; }
    }
    return v;
}
