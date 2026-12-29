// preloaded into the compositor by stall.sh: no display is touched, frames are finished after 16 ms, a mouse moves every 2 ms,
// and whenever the main thread is away from its event loop for over 2 ms its stack is written down. With HOLD=ms the main thread
// also stands still for so long once a second, which the pointer on the display must not notice
#include <dlfcn.h>
#include <errno.h>
#include <link.h>
#include <libinput.h>
#include <math.h>
#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <sys/timerfd.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>
#include <xf86drm.h>
#include <xf86drmMode.h>
#define REAL(n) ((__typeof__(&n))dlsym(RTLD_NEXT,#n))
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec*1e3+t.tv_nsec/1e6;}
static int card(int fd){struct stat s;return fstat(fd,&s)==0&&S_ISCHR(s.st_mode)&&major(s.st_rdev)==226&&minor(s.st_rdev)<16?(int)minor(s.st_rdev):-1;}
static int timer(long ns){int f=timerfd_create(CLOCK_MONOTONIC,TFD_NONBLOCK|TFD_CLOEXEC);struct itimerspec i={{0,ns},{0,ns}};timerfd_settime(f,0,&i,0);return f;}
// displays
static struct{void*u;double at;int card;}q[64];static int nq,ftf[16],frames;
static pthread_mutex_t mx=PTHREAD_MUTEX_INITIALIZER;
// how long each display went without anything new while the mouse moved
static double began;static struct{void*u;double last,gap[6000];int n;}shows[8];
static void showed(void*u){double t=now();for(int i=0;i<8;i++)if(!shows[i].u||shows[i].u==u){shows[i].u=u;if(began&&shows[i].last>began&&shows[i].n<6000)shows[i].gap[shows[i].n++]=t-shows[i].last;shows[i].last=t;return;}}
static int hand(int fd,void*u){pthread_mutex_lock(&mx);showed(u);if(nq<64){q[nq].u=u;q[nq].card=card(fd);q[nq++].at=now()+16;}frames++;pthread_mutex_unlock(&mx);return 0;}
int drmModeSetCrtc(int fd,uint32_t c,uint32_t b,uint32_t x,uint32_t y,uint32_t*k,int m,drmModeModeInfoPtr i){return 0;}
int drmModePageFlip(int fd,uint32_t c,uint32_t f,uint32_t l,void*u){return hand(fd,u);}
int drmModeAtomicCommit(int fd,const drmModeAtomicReqPtr r,uint32_t l,void*u){return hand(fd,u);}
int drmModeSetPlane(int fd,uint32_t p,uint32_t c,uint32_t f,uint32_t l,int32_t x,int32_t y,uint32_t w,uint32_t h,uint32_t a,uint32_t b,uint32_t d,uint32_t e){showed((void*)(uintptr_t)p);return 0;}
int epoll_ctl(int e,int op,int fd,struct epoll_event*v){int m=card(fd);if(m>=0){if(!ftf[m])ftf[m]=timer(4000000);fd=ftf[m];}return REAL(epoll_ctl)(e,op,fd,v);}
int drmHandleEvent(int fd,drmEventContextPtr c){int m=card(fd);uint64_t x;if(m<0||!ftf[m]||read(ftf[m],&x,8)<0)return 0;double t=now();pthread_mutex_lock(&mx);
 for(int i=0;i<nq;)if(q[i].at<=t&&q[i].card==m){void*u=q[i].u;memmove(q+i,q+i+1,(size_t)(--nq-i)*sizeof*q);pthread_mutex_unlock(&mx);c->page_flip_handler2(fd,0,t/1000,0,0,u);pthread_mutex_lock(&mx);}else i++;pthread_mutex_unlock(&mx);return 0;}
// with SEAT=1 another console is in front for 300 ms out of every second
#include <libseat.h>
static const struct libseat_seat_listener*seat_l;static void*seat_d;static struct libseat*seat;static int sfd=-1,seats;static bool away;
struct libseat*libseat_open_seat(const struct libseat_seat_listener*l,void*d){seat_l=l;seat_d=d;return seat=REAL(libseat_open_seat)(l,d);}
int libseat_get_fd(struct libseat*s){if(!getenv("SEAT"))return REAL(libseat_get_fd)(s);if(sfd<0)sfd=timer(100000000);return sfd;}
int libseat_disable_seat(struct libseat*s){return 0;}
int libseat_dispatch(struct libseat*s,int t){uint64_t x;static int n;if(sfd<0)return REAL(libseat_dispatch)(s,t);if(read(sfd,&x,8)!=8||!began)return 0;n++;
 if(n%10==0){away=true;seat_l->disable_seat(s,seat_d);}if(n%10==3&&away){away=false;seats++;seat_l->enable_seat(s,seat_d);}return 1;}
// mouse
static const struct{uint32_t k;int s;}keys[]={{29,1},{56,1},{111,1},{111,0},{56,0},{29,0}};static int nkey=6;static char fkey[6];
#define KEY(e) ((char*)(e)>=fkey&&(char*)(e)<fkey+6)
static int tfd=-1,left;static double t0;static uint64_t tick;static char fake;static double lag[60000];static int nl;static bool dragging;
int libinput_get_fd(struct libinput*l){if(tfd<0){tfd=timer(2000000);t0=now();}return tfd;}
static int cmp(const void*a,const void*b){double d=*(double*)a-*(double*)b;return d<0?-1:d>0;}
static void aim(void){void*(*at)(int,int)=dlsym(RTLD_DEFAULT,"swc_window_at");void(*pos)(int,int)=dlsym(RTLD_DEFAULT,"swc_cursor_set_position");
 void(*mv)(void*)=dlsym(RTLD_DEFAULT,"swc_window_begin_move");for(int y=60;y<1300;y+=40)for(int x=60;x<6300;x+=40){void*w=at(x,y);if(w){pos(x,y);mv(w);dragging=true;return;}}}
int libinput_dispatch(struct libinput*l){uint64_t n=0;if(tfd<0)return REAL(libinput_dispatch)(l);if(read(tfd,&n,8)!=8)return 0;double t=now(),e=(t-t0)/1000;tick+=n;
 double from=atof(getenv("FROM")),to=atof(getenv("TO"));if(e<from)return 0;if(!began)began=t;left=(int)n;
 for(uint64_t i=0;i<n;i++)if(nl<60000)lag[nl++]=(double)(n-1-i)*2+fmod(t-t0,2);
 if(e>to){qsort(lag,(size_t)nl,sizeof*lag,cmp);double s=0;for(int i=0;i<nl;i++)s+=lag[i];
  fprintf(stderr,"BENCH mouse delay avg %.2f  95%% %.2f  99%% %.2f  99.9%% %.2f  worst %.2f ms, %d frames, dragging %d\n",s/nl,lag[nl*95/100],lag[nl*99/100],lag[nl*999L/1000],lag[nl-1],frames,dragging);
  if(seats)fprintf(stderr,"SEAT was away and back %d times\n",seats);int m=0;for(int i=1;i<8;i++)if(shows[i].n>shows[m].n)m=i;int k=shows[m].n;if(k){qsort(shows[m].gap,(size_t)k,sizeof(double),cmp);
  fprintf(stderr,"SHOWN the pointer's display was updated %d times, every %.1f ms, 99%% %.1f, worst %.1f ms\n",k,shows[m].gap[k/2],shows[m].gap[k*99/100],shows[m].gap[k-1]);}_exit(0);}
 return 0;}
struct libinput_event*libinput_get_event(struct libinput*l){static bool typed;if(began&&!typed&&getenv("KEYS")&&now()-t0>atof(getenv("KEYS"))*1000){typed=true;nkey=0;}if(nkey<6)return(void*)(fkey+nkey++);if(left>0){left--;return(void*)&fake;}return began?NULL:REAL(libinput_get_event)(l);}
enum libinput_event_type libinput_event_get_type(struct libinput_event*e){return KEY(e)?LIBINPUT_EVENT_KEYBOARD_KEY:(void*)e==&fake?LIBINPUT_EVENT_POINTER_MOTION:REAL(libinput_event_get_type)(e);}
struct libinput_event_pointer*libinput_event_get_pointer_event(struct libinput_event*e){return(void*)e;}
uint32_t libinput_event_pointer_get_time(struct libinput_event_pointer*e){return(uint32_t)now();}
double libinput_event_pointer_get_dx(struct libinput_event_pointer*e){return 1.6*cos((double)(tick-(uint64_t)left)*0.006);}
double libinput_event_pointer_get_dy(struct libinput_event_pointer*e){return 1.0*sin((double)(tick-(uint64_t)left)*0.006);}
void libinput_event_destroy(struct libinput_event*e){if((void*)e!=&fake&&!KEY(e))REAL(libinput_event_destroy)(e);}
// with KEYS=s somebody presses Control-Alt-Delete then, and the program whose number is in the file HANG names never gets an answer
struct libinput_event_keyboard*libinput_event_get_keyboard_event(struct libinput_event*e){return KEY(e)?(void*)e:REAL(libinput_event_get_keyboard_event)(e);}
uint32_t libinput_event_keyboard_get_time(struct libinput_event_keyboard*e){return(uint32_t)now();}
uint32_t libinput_event_keyboard_get_key(struct libinput_event_keyboard*e){return keys[(char*)e-fkey].k;}
enum libinput_key_state libinput_event_keyboard_get_key_state(struct libinput_event_keyboard*e){return keys[(char*)e-fkey].s;}
#include <wayland-server-core.h>
#include <execinfo.h>
// it is in a request that says what the program has drawn, those come all the time
static __thread struct wl_resource*asked;
void*wl_resource_get_user_data(struct wl_resource*r){static void*(*real)(struct wl_resource*);if(!real)real=dlsym(RTLD_NEXT,"wl_resource_get_user_data");asked=r;return real(r);}
int pixman_region32_union_rect(void*d,void*a,int x,int y,unsigned w,unsigned h){static int(*real)(void*,void*,int,int,unsigned,unsigned);if(!real)real=dlsym(RTLD_NEXT,"pixman_region32_union_rect");
 static bool done;const char*file=getenv("HANG");FILE*f;if(!done&&file&&asked&&(f=fopen(file,"r"))){int want=0;pid_t p=0;fscanf(f,"%d",&want);fclose(f);wl_client_get_credentials(wl_resource_get_client(asked),&p,0,0);
  if(want&&p==want){void*b[24];int n=backtrace(b,24);for(int k=0;k<n&&!done;k++){Dl_info at;if(dladdr(b[k],&at)&&at.dli_fname&&strstr(at.dli_fname,"libffi"))done=true;}
   if(done){fprintf(stderr,"HANG begins in a request of %d\n",p);for(volatile unsigned x=0;;)x++;}}}
 asked=NULL;return real(d,a,x,y,w,h);}
// stalls
static uintptr_t lo[2],hi[2],base[2],top;static volatile double busy;static pid_t main_id;static FILE*out;static volatile int ns;
static struct{int n;uintptr_t pc,f[16];}s[64];
static int find(struct dl_phdr_info*i,size_t n,void*u){static int k;int w=k++==0?1:i->dlpi_name&&strstr(i->dlpi_name,"libswc.so")?0:-1;if(w<0)return 0;
 for(int j=0;j<i->dlpi_phnum;j++)if(i->dlpi_phdr[j].p_type==PT_LOAD&&(i->dlpi_phdr[j].p_flags&PF_X)){base[w]=i->dlpi_addr;lo[w]=i->dlpi_addr+i->dlpi_phdr[j].p_vaddr;hi[w]=lo[w]+i->dlpi_phdr[j].p_memsz;}return 0;}
static void look(int g,siginfo_t*a,void*c){int e=errno,i=ns;if(i<64&&busy){greg_t*r=((ucontext_t*)c)->uc_mcontext.gregs;int n=0;s[i].pc=(uintptr_t)r[REG_RIP];
 if(s[i].pc>=lo[0]&&s[i].pc<hi[0])s[i].f[n++]=s[i].pc-base[0];
 for(uintptr_t*p=(uintptr_t*)r[REG_RSP];(uintptr_t)p<top&&n<16;p++)if(*p>=lo[0]&&*p<hi[0])s[i].f[n++]=*p-base[0];s[i].n=n;ns=i+1;}errno=e;}
static void*watch(void*u){struct timespec w={0,1000000};for(;;){nanosleep(&w,0);double b=busy;if(b&&now()-b>2&&ns<64)syscall(SYS_tgkill,getpid(),main_id,SIGUSR2);}}
int epoll_wait(int fd,struct epoll_event*e,int n,int t){static int(*real)(int,struct epoll_event*,int,int);if(!real)real=dlsym(RTLD_NEXT,"epoll_wait");if(syscall(SYS_gettid)!=main_id)return real(fd,e,n,t);
 double b=busy;busy=0;if(b&&began&&out&&now()-b>2){fprintf(out,"%.2f %.1f",(b-t0)/1000,now()-b);for(int i=0;i<ns;i++){Dl_info d;fprintf(out,"|%s",dladdr((void*)s[i].pc,&d)&&d.dli_fname?basename(d.dli_fname):"?");for(int k=0;k<s[i].n;k++)fprintf(out," %lx",s[i].f[k]);}fputc('\n',out);fflush(out);}ns=0;
 static double tried,held;double at=now();if(began&&!dragging&&getenv("DRAG")&&at-tried>100){tried=at;aim();}
 if(began&&getenv("HOLD")&&at-held>1000){held=at;usleep((useconds_t)atoi(getenv("HOLD"))*1000);}
 int r=real(fd,e,n,t);busy=now();return r;}
__attribute__((constructor))static void start(void){char x[4096]="";if(readlink("/proc/self/exe",x,4095)<0||!strstr(x,"neuswc"))return;main_id=getpid();out=fopen(getenv("STALLS"),"w");dl_iterate_phdr(find,0);extern void*__libc_stack_end;top=(uintptr_t)__libc_stack_end;
 struct sigaction a={.sa_sigaction=look,.sa_flags=SA_RESTART|SA_SIGINFO};sigaction(SIGUSR2,&a,0);sigset_t all,was;sigfillset(&all);pthread_sigmask(SIG_SETMASK,&all,&was);pthread_t t;pthread_create(&t,0,watch,0);pthread_sigmask(SIG_SETMASK,&was,0);}
