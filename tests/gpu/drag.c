#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <unistd.h>
#include <sys/timerfd.h>
#include <libinput.h>
#include <sys/resource.h>
#include <xf86drmMode.h>
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec*1e3+t.tv_nsec/1e6;}
static int tfd=-1,left; static double t0; static uint64_t tick; static bool started; static char fake;
static double lag[200000]; static int nl; static int frames,cursors,legacy; static double legacy_ms,start_ms;
#define REAL(n) ((__typeof__(&n))dlsym(RTLD_NEXT,#n))
int libinput_get_fd(struct libinput*l){if(tfd<0){tfd=timerfd_create(CLOCK_MONOTONIC,TFD_NONBLOCK|TFD_CLOEXEC);struct itimerspec s={{0,2000000},{0,2000000}};t0=now();timerfd_settime(tfd,0,&s,0);}return tfd;}
static double cpu(void){struct rusage u;getrusage(RUSAGE_SELF,&u);return (u.ru_utime.tv_sec+u.ru_stime.tv_sec)*1e3+(u.ru_utime.tv_usec+u.ru_stime.tv_usec)/1e3;}
static double cpu0;
static int cmp(const void*a,const void*b){double d=*(double*)a-*(double*)b;return d<0?-1:d>0;}
int libinput_dispatch(struct libinput*l){static int(*real)(struct libinput*);if(!real)real=dlsym(RTLD_NEXT,"libinput_dispatch");
 if(tfd<0)return real(l);uint64_t n=0;if(read(tfd,&n,8)!=8)return 0;double t=now();
 if(!started){ double e=t-t0; if(e<6000){tick+=n;return 0;}
  void*(*at)(int,int)=dlsym(RTLD_DEFAULT,"swc_window_at");void(*pos)(int,int)=dlsym(RTLD_DEFAULT,"swc_cursor_set_position");void(*mv)(void*)=dlsym(RTLD_DEFAULT,"swc_window_begin_move");
  void*w=0;int x=0,y=0;for(y=60;y<1000&&!w;y+=40)for(x=60;x<1800;x+=40)if((w=at(x,y)))break;
  if(!w){if(e>9000){fprintf(stderr,"BENCH no window\n");_exit(3);}tick+=n;return 0;}
  pos(x,y);mv(w);started=true;start_ms=t;cpu0=cpu();frames=cursors=legacy=0;legacy_ms=0;fprintf(stderr,"BENCH dragging window from %d,%d\n",x,y);tick+=n;return 0;}
 for(uint64_t i=0;i<n;i++)if(nl<200000)lag[nl++]=(double)(n-1-i)*2+fmod(t-t0,2);
 tick+=n;left=(int)n;
 if(t-start_ms>7000){qsort(lag,nl,sizeof*lag,cmp);double s=0;for(int i=0;i<nl;i++)s+=lag[i];double sec=(t-start_ms)/1000;
  fprintf(stderr,"BENCH mouse delay avg %.2f  95%% %.2f  99%% %.2f  worst %.2f ms | frames %.1f/s  cursor-only %.1f/s  blocking cursor calls %.1f/s taking %.2f ms each | CPU %.0f%%\n",s/nl,lag[nl*95/100],lag[nl*99/100],lag[nl-1],frames/sec,cursors/sec,legacy/sec,legacy?legacy_ms/legacy:0,(cpu()-cpu0)/(t-start_ms)*100);_exit(0);}
 return 0;}
struct libinput_event*libinput_get_event(struct libinput*l){if(left>0){left--;return(void*)&fake;}static struct libinput_event*(*r)(struct libinput*);if(!r)r=dlsym(RTLD_NEXT,"libinput_get_event");return started?NULL:r(l);}
enum libinput_event_type libinput_event_get_type(struct libinput_event*e){return (void*)e==&fake?LIBINPUT_EVENT_POINTER_MOTION:REAL(libinput_event_get_type)(e);}
struct libinput_event_pointer*libinput_event_get_pointer_event(struct libinput_event*e){return(void*)e;}
uint32_t libinput_event_pointer_get_time(struct libinput_event_pointer*e){return(uint32_t)now();}
double libinput_event_pointer_get_dx(struct libinput_event_pointer*e){return 1.6*cos((tick-left)*0.006);}
double libinput_event_pointer_get_dy(struct libinput_event_pointer*e){return 1.0*sin((tick-left)*0.006);}
void libinput_event_destroy(struct libinput_event*e){if((void*)e!=&fake)REAL(libinput_event_destroy)(e);}
int drmModeSetPlane(int fd,uint32_t p,uint32_t c,uint32_t f,uint32_t fl,int32_t x,int32_t y,uint32_t w,uint32_t h,uint32_t a,uint32_t b,uint32_t d,uint32_t e){double t=now();int r=REAL(drmModeSetPlane)(fd,p,c,f,fl,x,y,w,h,a,b,d,e);legacy++;legacy_ms+=now()-t;return r;}
int drmModePageFlip(int fd,uint32_t c,uint32_t f,uint32_t fl,void*u){frames++;return REAL(drmModePageFlip)(fd,c,f,fl,u);}
static int hasfb; int drmModeAtomicAddProperty(drmModeAtomicReqPtr q,uint32_t o,uint32_t p,uint64_t v){static uint32_t first;hasfb++;return REAL(drmModeAtomicAddProperty)(q,o,p,v);}
int drmModeAtomicCommit(int fd,const drmModeAtomicReqPtr q,uint32_t fl,void*u){int n=hasfb;hasfb=0;int r=REAL(drmModeAtomicCommit)(fd,q,fl,u);if(r)fprintf(stderr,"BENCH commit of %d props: %d\n",n,r);else if(n%10==0||n==2)cursors++;else frames++;return r;}
