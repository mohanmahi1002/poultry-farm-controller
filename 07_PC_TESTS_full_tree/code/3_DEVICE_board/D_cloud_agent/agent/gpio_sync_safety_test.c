#define _GNU_SOURCE
#include "gpio_sync.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>

static int pass, fail;
static void check(int c,const char *name){if(c){pass++;printf("PASS %s\n",name);}else{fail++;printf("FAIL %s\n",name);}}
static void put(const char *p,const char *s){char d[512];snprintf(d,sizeof d,"%s",p);char *q=strrchr(d,'/');if(q){*q=0;char b[512];snprintf(b,sizeof b,"mkdir -p '%.480s'",d);{int rc=system(b);(void)rc;}}FILE*f=fopen(p,"w");if(f){fputs(s,f);fclose(f);}}
static char report[65536];
static int post(void *ctx,const char *body,size_t len,char *resp,size_t cap){(void)ctx;if(strstr(body,"\"action\":\"gpio_report\"")){size_t n=len<sizeof report-1?len:sizeof report-1;memcpy(report,body,n);report[n]=0;}snprintf(resp,cap,"{\"ok\":true,\"pending\":[],\"server_time\":1795300000}");return 0;}
static void fresh(char *root,size_t cap){snprintf(root,cap,"/tmp/gpio-sync-test-XXXXXX");if(!mkdtemp(root))root[0]=0;}
static void base_files(const char *r){char p[512];snprintf(p,sizeof p,"%s/proc",r);mkdir(p,0700);snprintf(p,sizeof p,"%s/sysfs",r);mkdir(p,0700);snprintf(p,sizeof p,"%s/leds",r);mkdir(p,0700);snprintf(p,sizeof p,"%s/dev",r);mkdir(p,0700);snprintf(p,sizeof p,"%s/tmp",r);mkdir(p,0700);snprintf(p,sizeof p,"%s/legacy_aux",r);mkdir(p,0700);snprintf(p,sizeof p,"%s/debug",r);put(p,"");snprintf(p,sizeof p,"%s/map.json",r);put(p,"{\"channels\":[{\"name\":\"other\",\"dir\":\"out\"}]}");snprintf(p,sizeof p,"%s/leds/testled",r);mkdir(p,0700);strcat(p,"/brightness");put(p,"0\n");}
static void pinfile(const char *r,const char *backend,const char *led,int number,const char *owner,int allow,const char *boot,const char *id){char p[512],b[2048];snprintf(p,sizeof p,"%s/pins.json",r);snprintf(b,sizeof b,"{\"pins\":[{\"id\":\"%s\",\"label\":\"%s\",\"backend\":\"%s\",\"led\":\"%s\",\"number\":%d,\"dir\":\"out\",\"active_low\":false,\"boot_state\":\"%s\",\"allow_write\":%s,\"owner\":\"%s\"}]}",id,id,backend,led?led:"",number,boot,allow?"true":"false",owner);put(p,b);}
static gpio_sync_t *open_sync(const char *r,int gpio_only,const char *map,const char *legacy_conf,const char *script_dir){
 gpio_sync_options_t o;memset(&o,0,sizeof o);char sysfs[512],leds[512],dev[512],proc[512],debug[512],tmp[512],pins[512],aux[512],e[256]="";
 snprintf(sysfs,sizeof sysfs,"%s/sysfs",r);o.sysfs_root=sysfs;
 snprintf(leds,sizeof leds,"%s/leds",r);o.led_root=leds;
 snprintf(dev,sizeof dev,"%s/dev",r);o.dev_root=dev;
 snprintf(proc,sizeof proc,"%s/proc",r);o.proc_root=proc;
 snprintf(debug,sizeof debug,"%s/debug",r);o.debug_gpio_file=debug;
 snprintf(aux,sizeof aux,"%s/legacy_aux",r);o.legacy_aux_dir=aux;
 o.legacy_conf=legacy_conf?legacy_conf:"";o.legacy_scripts_dir=script_dir?script_dir:"";
 snprintf(tmp,sizeof tmp,"%s/tmp",r);o.tmp_dir=tmp;o.gpio_only=gpio_only;
 snprintf(pins,sizeof pins,"%s/pins.json",r);return gpio_sync_open_ex(pins,map,&o,e,sizeof e);
}
int main(void){
 char r[256],p[512];
 /* gpio_only may allow missing/empty map only if poultryd is absent. */
 fresh(r,sizeof r);base_files(r);pinfile(r,"led","testled",600,"user",1,"LOW","LED_TEST");
 gpio_sync_t*g=open_sync(r,1,NULL,NULL,NULL);check(g!=NULL,"gpio_only accepts missing poultry map when poultryd absent");report[0]=0;if(g){gpio_sync_boot_report(g,"device",post,NULL);if(!strstr(report,"\"allow_write\":true"))fprintf(stderr,"GPIO_ONLY REPORT=%s\n",report);check(strstr(report,"\"allow_write\":true")!=NULL,"gpio_only plus absent daemon map permits only explicitly configured user pin");gpio_sync_close(g);}
 g=open_sync(r,0,NULL,NULL,NULL);report[0]=0;if(g){gpio_sync_boot_report(g,"device",post,NULL);check(strstr(report,"\"allow_write\":false")!=NULL,"missing map without gpio_only stays fail-closed");gpio_sync_close(g);}else check(1,"missing map without gpio_only is refused");

 /* Empty maps are permitted only in gpio_only mode, with no poultryd. */
 fresh(r,sizeof r);base_files(r);snprintf(p,sizeof p,"%s/empty-map.json",r);put(p,"{\"channels\":[]} ");
 pinfile(r,"led","testled",600,"user",1,"LOW","EMPTY_MAP");
 g=open_sync(r,1,p,NULL,NULL);check(g!=NULL,"gpio_only accepts an empty poultry map when poultryd is absent");if(g)gpio_sync_close(g);
 g=open_sync(r,0,p,NULL,NULL);check(g!=NULL,"empty poultry map loads but keeps outputs fail-closed outside gpio_only");if(g){report[0]=0;gpio_sync_boot_report(g,"device",post,NULL);check(strstr(report,"\"allow_write\":false")!=NULL,"empty poultry map outside gpio_only never enables writes");gpio_sync_close(g);}
 snprintf(p,sizeof p,"%s/proc/123",r);mkdir(p,0700);strcat(p,"/cmdline");put(p,"/usr/bin/poultryd\0--config");
 g=open_sync(r,1,NULL,NULL,NULL);report[0]=0;if(g){gpio_sync_boot_report(g,"device",post,NULL);check(strstr(report,"\"allow_write\":false")!=NULL,"gpio_only refuses missing map while poultryd process exists");gpio_sync_close(g);}else check(1,"gpio_only refuses startup with poultryd running");
 /* Kernel consumer protects sysfs/gpiod backends even if config says USER + writable. */
 fresh(r,sizeof r);base_files(r);put((snprintf(p,sizeof p,"%s/debug",r),p),"gpio-520 (sys_led) out hi ACTIVE LOW\n");
 pinfile(r,"sysfs",NULL,520,"user",1,"LOW","KERNEL_PIN");g=open_sync(r,1,NULL,NULL,NULL);report[0]=0;
 if(g){gpio_sync_boot_report(g,"device",post,NULL);if(!strstr(report,"\"owner\":\"kernel\""))fprintf(stderr,"KERNEL REPORT=%s\n",report);check(strstr(report,"\"owner\":\"kernel\"")!=NULL&&strstr(report,"\"allow_write\":false")!=NULL,"kernel-claimed line is forced owner=kernel and read-only");gpio_sync_close(g);}else check(0,"kernel line config loads for validation");
 /* LED brightness readback is cross-checked against debug GPIO; disagree -> mismatch. */
 fresh(r,sizeof r);base_files(r);put((snprintf(p,sizeof p,"%s/debug",r),p),"gpio-512 (led-consumer) out lo\n");
 pinfile(r,"led","testled",512,"user",1,"HIGH","LED_MISMATCH");g=open_sync(r,1,NULL,NULL,NULL);report[0]=0;
 if(g){gpio_sync_tick(g,"device",post,NULL);if(!strstr(report,"led_debug_mismatch"))fprintf(stderr,"LED REPORT=%s\n",report);check(strstr(report,"led_debug_mismatch")!=NULL,"LED driver/debug GPIO disagreement is reported for mismatch detection");gpio_sync_close(g);}else check(0,"LED mismatch fixture opens");
 /* Kernel LED classes: mmc indicators stay read-only; usr_gpio needs explicit owner confirmation. */
 fresh(r,sizeof r);base_files(r);pinfile(r,"led","mmc0::",0,"user",1,"LOW","MMC_LED");
 g=open_sync(r,1,NULL,NULL,NULL);report[0]=0;if(g){gpio_sync_boot_report(g,"device",post,NULL);check(strstr(report,"\"allow_write\":false")!=NULL,"mmc0:: LED class remains read-only even when config requests writes");gpio_sync_close(g);}else check(0,"mmc LED config loads");
 fresh(r,sizeof r);base_files(r);pinfile(r,"led","usr_gpio",567,"user",1,"LOW","USR_GPIO");
 g=open_sync(r,1,NULL,NULL,NULL);report[0]=0;if(g){gpio_sync_boot_report(g,"device",post,NULL);check(strstr(report,"\"allow_write\":false")!=NULL,"usr_gpio is read-only without led_function_confirmed");gpio_sync_close(g);}else check(0,"usr_gpio config loads");
 /* An opaque legacy configuration is never guessed: outputs fail closed. */
 fresh(r,sizeof r);base_files(r);char opaque[512];snprintf(opaque,sizeof opaque,"%s/legacy.conf",r);put(opaque,"led_mode=custom\noutput_mode=automatic\n");
 pinfile(r,"led","testled",600,"user",1,"LOW","LEGACY_UNKNOWN");
 g=open_sync(r,1,NULL,opaque,"");report[0]=0;if(g){gpio_sync_boot_report(g,"device",post,NULL);check(strstr(report,"legacy_pin_ownership_unknown")!=NULL&&strstr(report,"\"allow_write\":false")!=NULL,"opaque legacy config fails closed for every output");gpio_sync_close(g);}else check(0,"opaque legacy config fixture opens");
 /* Legacy /root/gpio_control helper directory is scanned per line. */
 fresh(r,sizeof r);base_files(r);snprintf(p,sizeof p,"%s/legacy_aux/output-map.cfg",r);put(p,"output_gpio=514\n");
 snprintf(p,sizeof p,"%s/sysfs/gpio515",r);mkdir(p,0700);snprintf(p,sizeof p,"%s/sysfs/gpio515/direction",r);put(p,"in\n");snprintf(p,sizeof p,"%s/sysfs/gpio515/value",r);put(p,"0\n");
 snprintf(p,sizeof p,"%s/pins.json",r);put(p,"{\"pins\":[{\"id\":\"AUX_514\",\"backend\":\"sysfs\",\"number\":514,\"dir\":\"out\",\"active_low\":false,\"boot_state\":\"LOW\",\"allow_write\":true,\"owner\":\"user\"},{\"id\":\"AUX_515\",\"backend\":\"sysfs\",\"number\":515,\"dir\":\"out\",\"active_low\":false,\"boot_state\":\"LOW\",\"allow_write\":true,\"owner\":\"user\"}]}");
 g=open_sync(r,1,NULL,NULL,"");report[0]=0;if(g){gpio_sync_boot_report(g,"device",post,NULL);check(strstr(report,"pin_in_use_by_legacy_gpio_agent")!=NULL,"legacy auxiliary script GPIO line is blocked");check(strstr(report,"AUX_515")&&strstr(report,"\"allow_write\":true"),"non-overlapping auxiliary-directory pin remains eligible");gpio_sync_close(g);}else check(0,"legacy auxiliary directory fixture opens");
 /* A running but unparseable legacy agent reserves all outputs until inspected. */
 fresh(r,sizeof r);base_files(r);snprintf(p,sizeof p,"%s/proc/234",r);mkdir(p,0700);strcat(p,"/comm");put(p,"gpio-agent\n");
 pinfile(r,"led","testled",600,"user",1,"LOW","LEGACY_RUNNING");g=open_sync(r,1,NULL,NULL,"");report[0]=0;if(g){gpio_sync_boot_report(g,"device",post,NULL);check(strstr(report,"legacy_pin_ownership_unknown")!=NULL,"running legacy agent with unknown pin map disables all outputs");gpio_sync_close(g);}else check(0,"legacy process guard fixture opens");
 /* Legacy config references global GPIO 512; only that line is blocked, not line 513. */
 fresh(r,sizeof r);base_files(r);char legacy_path[512];snprintf(legacy_path,sizeof legacy_path,"%s/legacy.conf",r);put(legacy_path,"GPIO_LINE=512\n");
 snprintf(p,sizeof p,"%s/sysfs/gpio513",r);mkdir(p,0700);snprintf(p,sizeof p,"%s/sysfs/gpio513/direction",r);put(p,"in\n");snprintf(p,sizeof p,"%s/sysfs/gpio513/value",r);put(p,"0\n");
 snprintf(p,sizeof p,"%s/pins.json",r);put(p,"{\"pins\":[{\"id\":\"LEGACY_512\",\"backend\":\"sysfs\",\"number\":512,\"dir\":\"out\",\"active_low\":false,\"boot_state\":\"LOW\",\"allow_write\":true,\"owner\":\"user\"},{\"id\":\"FREE_513\",\"backend\":\"sysfs\",\"number\":513,\"dir\":\"out\",\"active_low\":false,\"boot_state\":\"LOW\",\"allow_write\":true,\"owner\":\"user\"}]}");
 g=open_sync(r,1,NULL,legacy_path,"");report[0]=0;if(g){gpio_sync_boot_report(g,"device",post,NULL);check(strstr(report,"\"owner\":\"legacy\"")!=NULL,"legacy config line conflict marks the matching pin as legacy-owned");if(!strstr(report,"\"allow_write\":true"))fprintf(stderr,"LEGACY REPORT=%s\n",report);check(strstr(report,"\"allow_write\":true")!=NULL,"non-conflicting line remains eligible (per-line legacy guard)");gpio_sync_close(g);}else check(0,"legacy line guard fixture opens");
 /* -D inventories chips, exported sysfs GPIOs, LEDs and debugfs kernel consumers; never overwrites. */
 fresh(r,sizeof r);base_files(r);
 snprintf(p,sizeof p,"%s/dev/gpiochip0",r);put(p,"");
 snprintf(p,sizeof p,"%s/sysfs/gpiochip0",r);mkdir(p,0700);
 snprintf(p,sizeof p,"%s/sysfs/gpiochip0/base",r);put(p,"512\n");
 snprintf(p,sizeof p,"%s/sysfs/gpiochip0/ngpio",r);put(p,"4\n");
 snprintf(p,sizeof p,"%s/sysfs/gpiochip0/label",r);put(p,"zynq_gpio\n");
 snprintf(p,sizeof p,"%s/debug",r);put(p,"gpio-512 (sys_led) out hi ACTIVE LOW\ngpio-566 (usr_led) out lo ACTIVE LOW\n");
 snprintf(p,sizeof p,"%s/leds/mmc0::",r);mkdir(p,0700);strcat(p,"/brightness");put(p,"0\n");
 snprintf(p,sizeof p,"%s/leds/usr_gpio",r);mkdir(p,0700);strcat(p,"/brightness");put(p,"0\n");
 char draft[512],draft_err[256]="",devroot[512],sysroot[512],ledroot[512],debugpath[512];
 snprintf(draft,sizeof draft,"%s/draft.json",r);snprintf(devroot,sizeof devroot,"%s/dev",r);
 snprintf(sysroot,sizeof sysroot,"%s/sysfs",r);snprintf(ledroot,sizeof ledroot,"%s/leds",r);snprintf(debugpath,sizeof debugpath,"%s/debug",r);
 int dr=gpio_sync_write_draft(draft,devroot,sysroot,ledroot,debugpath,draft_err,sizeof draft_err);
 FILE *df=fopen(draft,"r");static char content[65536];content[0]=0;if(df){size_t z=fread(content,1,sizeof content-1,df);content[z]=0;fclose(df);}
 check(dr==0&&strstr(content,"\"allow_write\":false")&&strstr(content,"\"boot_state\":\"LOW\""),"-D writes an all-disabled LOW draft inventory");
 check(strstr(content,"\"owner\":\"kernel\"")&&strstr(content,"KERNEL_GPIO_512"),"-D records debugfs kernel consumers as owner=kernel");
 check(strstr(content,"\"led\":\"mmc0::\"")&&strstr(content,"\"led\":\"usr_gpio\""),"-D includes LED-class devices");
 if(dr==0){int again=gpio_sync_write_draft(draft,NULL,NULL,NULL,NULL,draft_err,sizeof draft_err);check(again!=0&&strstr(draft_err,"refusing to overwrite")!=NULL,"-D refuses to overwrite an existing pin file");}
 char nested[512];snprintf(nested,sizeof nested,"%s/new/subdir/gpio_pins.json",r);
 int nested_rc=gpio_sync_write_draft(nested,devroot,sysroot,ledroot,debugpath,draft_err,sizeof draft_err);
 check(nested_rc==0&&access(nested,R_OK)==0,"-D creates missing destination directories for the draft file");
 /* Linux 6.6 exposes /sys/class/gpio/gpiochip512/device/gpiochip0 when /sys/class/gpio/gpiochip0 does not exist. */
 fresh(r,sizeof r);base_files(r);
 snprintf(p,sizeof p,"%s/dev/gpiochip0",r);put(p,"");
 snprintf(p,sizeof p,"%s/sysfs/gpiochip512",r);mkdir(p,0700);
 snprintf(p,sizeof p,"%s/sysfs/gpiochip512/device",r);mkdir(p,0700);
 snprintf(p,sizeof p,"%s/sysfs/gpiochip512/device/gpiochip0",r);mkdir(p,0700);
 snprintf(p,sizeof p,"%s/sysfs/gpiochip512/base",r);put(p,"512\n");
 snprintf(p,sizeof p,"%s/sysfs/gpiochip512/ngpio",r);put(p,"118\n");
 snprintf(p,sizeof p,"%s/sysfs/gpiochip512/label",r);put(p,"zynq_gpio\n");
 snprintf(p,sizeof p,"%s/dev",r);snprintf(devroot,sizeof devroot,"%s",p);
 snprintf(p,sizeof p,"%s/sysfs",r);snprintf(sysroot,sizeof sysroot,"%s",p);
 snprintf(p,sizeof p,"%s/leds",r);snprintf(ledroot,sizeof ledroot,"%s",p);
 snprintf(p,sizeof p,"%s/debug",r);snprintf(debugpath,sizeof debugpath,"%s",p);
 snprintf(draft,sizeof draft,"%s/draft66.json",r);
 dr=gpio_sync_write_draft(draft,devroot,sysroot,ledroot,debugpath,draft_err,sizeof draft_err);
 content[0]=0; df=fopen(draft,"r");if(df){size_t z=fread(content,1,sizeof content-1,df);content[z]=0;fclose(df);}
 check(dr==0&&strstr(content,"\"id\":\"GC0_L0\"")!=NULL&&strstr(content,"\"id\":\"GC0_L117\"")!=NULL,"-D resolves Linux 6.6 gpiochip<base>/device/gpiochipN across 118 lines");
 /* Field relay bank 0x41220000 stays reserved for poultryd even in gpio_only mode. */
 fresh(r,sizeof r);base_files(r);
 snprintf(p,sizeof p,"%s/pins.json",r);put(p,"{\"pins\":[{\"id\":\"RELAY_BANK\",\"backend\":\"axi_gpio\",\"device\":\"/dev/uio0\",\"mode\":\"uio\",\"address\":\"0x41220000\",\"channel\":1,\"bit\":0,\"dir\":\"out\",\"active_low\":false,\"boot_state\":\"LOW\",\"allow_write\":true,\"owner\":\"user\"}]}");
 g=open_sync(r,1,NULL,NULL,"");report[0]=0;
 if(g){gpio_sync_boot_report(g,"device",post,NULL);check(strstr(report,"\"allow_write\":false")!=NULL&&strstr(report,"\"owner\":\"poultryd\"")!=NULL,"field relay bank 0x41220000 stays reserved for poultryd");gpio_sync_close(g);}else check(1,"field relay bank refused");
 printf("RESULT: %d passed, %d failed\n",pass,fail);return fail?1:0;
}
