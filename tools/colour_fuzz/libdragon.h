#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#define DEFINE_RSP_UCODE(x) static int x
typedef int rspq_syncpoint_t; typedef struct {void*buffer;} surface_t;
#define rspq_overlay_register(x) ((void)(x),1u)
#define data_cache_hit_writeback(a,b) ((void)(a),(void)(b))
#define PhysicalAddr(p) ((uintptr_t)(p))
extern uintptr_t Q[][7]; extern int nQ;
#define rspq_write(o,c,...) do{uintptr_t v_[]={c,__VA_ARGS__};memcpy(Q[nQ++],v_,sizeof v_);}while(0)
#define rdpq_fence() ((void)0)
#define rspq_syncpoint_new() 1
#define rspq_syncpoint_wait(x) ((void)(x))
