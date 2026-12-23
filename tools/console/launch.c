/* Starts PPSA99403 the way its tile does; no title may be running. */
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <unistd.h>
typedef struct { uint32_t size; int user_id; uint32_t app_opt; uint64_t crash_report, check_flag; } P;
int main(void){
  setvbuf(stdout,0,_IONBF,0);
  void*h=dlopen("libSceSystemService.sprx",RTLD_NOW|RTLD_GLOBAL),*u=dlopen("libSceUserService.sprx",RTLD_NOW|RTLD_GLOBAL);
  if(!h||!u){puts("no libraries");return 1;}
  int(*go)(const char*,const char**,P*)=dlsym(h,"sceLncUtilLaunchApp"); uint32_t(*big)(void)=dlsym(h,"sceLncUtilGetAppIdOfRunningBigApp");
  int(*ui)(void*)=dlsym(u,"sceUserServiceInitialize"),(*fg)(int*)=dlsym(u,"sceUserServiceGetForegroundUser");
  if(!go||!big||!ui||!fg){puts("no symbols");return 1;}
  ui(0); int user=-1; int r=fg(&user); uint32_t b=big();
  printf("user rc %x, running app %x\n",r,b);
  if(r||(b&&b!=0xffffffffu)){puts("not started: a title runs or no user");return 1;}
  P p={sizeof(P),user,0,0,0};
  printf("launch = 0x%08x\n",(unsigned)go("PPSA99403",0,&p));
  sleep(3); printf("running app %x\n",big()); return 0;
}
