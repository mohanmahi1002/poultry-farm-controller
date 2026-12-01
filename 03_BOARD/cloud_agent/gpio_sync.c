#define _GNU_SOURCE
#include "gpio_sync.h"
#include "hal_json.h"
#include "io.h"
#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <sys/types.h>
#include <errno.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define GPIO_SYNC_MAX 256
#define GPIO_RESP_CAP (64u * 1024u)
#define GPIO_BODY_CAP (64u * 1024u)

typedef struct {
    char id[41], label[65], backend[16], chip[128], led_name[64], axi_device[128], axi_mode[16], owner[40];
    char error[96], request_id[40], map_path[320];
    bool output, active_low, boot_high, allow_config, allow_effective, led_function_confirmed;
    bool has_number, has_address, has_bit, has_channel;
    int number, bit, channel, global_number;
    uint64_t address;
    bool has_global, kernel_owned;
    bool actual_known, actual;
    io_t *io;
} gpio_pin_t;

struct gpio_sync {
    gpio_pin_t pins[GPIO_SYNC_MAX];
    size_t count;
    int pending_count;
    int fail_streak;
    bool owner_map_ok;
    char sysfs_root[160], led_root[160], dev_root[160], debug_gpio_file[256];
    char legacy_conf[256], legacy_scripts_dir[256], legacy_aux_dir[256], proc_root[256];
    char tmp_dir[160];
    bool gpio_only, legacy_unknown;
};

typedef struct { char *p; size_t n, cap; bool failed; } sbuf_t;
static void sb_init(sbuf_t *b, char *p, size_t cap) { b->p=p; b->n=0; b->cap=cap; b->failed=false; if(cap)p[0]=0; }
static void sb_addn(sbuf_t *b, const char *s, size_t n) { if(b->failed||n>=b->cap-b->n){b->failed=true;return;}memcpy(b->p+b->n,s,n);b->n+=n;b->p[b->n]=0; }
static void sb_add(sbuf_t *b,const char*s){sb_addn(b,s,strlen(s));}
static void sb_str(sbuf_t *b,const char*s){sb_add(b,"\"");for(const unsigned char*p=(const unsigned char*)s;*p;p++){char t[7];if(*p=='"'||*p=='\\'){t[0]='\\';t[1]=(char)*p;sb_addn(b,t,2);}else if(*p<0x20){snprintf(t,sizeof t,"\\u%04x",*p);sb_add(b,t);}else sb_addn(b,(const char*)p,1);}sb_add(b,"\"");}
static void sb_bool(sbuf_t*b,bool v){sb_add(b,v?"true":"false");}
static void sb_num(sbuf_t*b,long long v){char t[40];snprintf(t,sizeof t,"%lld",v);sb_add(b,t);}
static const char *jstr(const jv_t *v,const char *fallback){return v&&v->t==J_STR?v->str:fallback;}
static bool jbool(const jv_t *v,bool fallback){return v&&v->t==J_BOOL?v->b:fallback;}
static bool id_valid(const char*s){if(!s||!*s||strlen(s)>40)return false;for(;*s;s++)if(!(isalnum((unsigned char)*s)||*s=='_'||*s=='-'))return false;return true;}
static bool path_is_gpiochip(const char*s){return s&&strncmp(s,"/dev/gpiochip",13)==0&&s[13]&&strspn(s+13,"0123456789")==strlen(s+13);}
static void set_error(gpio_pin_t*p,const char*e){snprintf(p->error,sizeof p->error,"%s",e?e:"");}
static int read_small(const char *path,char *out,size_t cap){FILE*f=fopen(path,"r");if(!f)return -1;if(!fgets(out,(int)cap,f)){fclose(f);return -1;}fclose(f);out[strcspn(out,"\r\n")]=0;return 0;}
static int read_integer(const char *path, int *out)
{
    char b[64]; char *end = NULL; long v;
    if (read_small(path, b, sizeof b) != 0) return -1;
    v = strtol(b, &end, 10);
    if (!end || *end || v < 0 || v > 1000000) return -1;
    *out = (int)v; return 0;
}
static int debug_gpio_lookup(const char *path, int global, char *consumer, size_t consumer_cap,
                             int *is_out, int *active_low, int *raw_high)
{
    FILE *f; char line[512];
    if (!path || !*path || !(f = fopen(path, "r"))) return 0;
    while (fgets(line, sizeof line, f)) {
        char *g = strstr(line, "gpio-"); char *end = NULL; long n;
        if (!g) continue;
        n = strtol(g + 5, &end, 10);
        if (end == g + 5 || n != global) continue;
        char *lp = strchr(end, '('), *rp = lp ? strchr(lp + 1, ')') : NULL;
        if (!lp || !rp) continue;
        if (consumer && consumer_cap) {
            size_t z = (size_t)(rp - lp - 1); if (z >= consumer_cap) z = consumer_cap - 1;
            memcpy(consumer, lp + 1, z); consumer[z] = 0;
            char *a = consumer; while (*a && isspace((unsigned char)*a)) a++;
            if (a != consumer) memmove(consumer, a, strlen(a) + 1);
            z = strlen(consumer); while (z && isspace((unsigned char)consumer[z-1])) consumer[--z] = 0;
        }
        const char *tail = rp + 1; char direction[16] = "", level[16] = "";
        (void)sscanf(tail, "%15s %15s", direction, level);
        if (is_out) *is_out = !strcmp(direction, "out");
        if (active_low) *active_low = strstr(tail, "ACTIVE LOW") != NULL;
        if (raw_high) *raw_high = !strcmp(level, "hi") || !strcmp(level, "high");
        fclose(f); return 1;
    }
    fclose(f); return 0;
}
static int chip_global_base(const char *sysfs_root, const char *chip_path, int *base)
{
    const char *name = strrchr(chip_path, '/'); char p[384];
    name = name ? name + 1 : chip_path;
    if (snprintf(p, sizeof p, "%s/%s/base", sysfs_root, name) < (int)sizeof p && read_integer(p, base) == 0) return 0;
    if (snprintf(p, sizeof p, "/sys/bus/gpio/devices/%s/base", name) < (int)sizeof p && read_integer(p, base) == 0) return 0;
    if (snprintf(p, sizeof p, "/sys/class/gpio/%s/base", name) < (int)sizeof p && read_integer(p, base) == 0) return 0;
    return -1;
}
static int proc_has_command(const char *proc_root, const char *needle)
{
    const char *root = proc_root && *proc_root ? proc_root : "/proc";
    DIR *d = opendir(root); struct dirent *de;
    if (!d) return 0;
    while ((de = readdir(d))) {
        if (!isdigit((unsigned char)de->d_name[0])) continue;
        char path[512], cmd[1024] = "", comm[128] = "";
        if (snprintf(path, sizeof path, "%s/%s/cmdline", root, de->d_name) < (int)sizeof path) {
            FILE *f = fopen(path, "r"); if (f) { size_t n = fread(cmd, 1, sizeof cmd - 1, f); fclose(f); cmd[n] = 0; }
        }
        if (snprintf(path, sizeof path, "%s/%s/comm", root, de->d_name) < (int)sizeof path) (void)read_small(path, comm, sizeof comm);
        if (strstr(cmd, needle) || strstr(comm, needle)) { closedir(d); return 1; }
    }
    closedir(d); return 0;
}
static int proc_has_legacy_agent(const char *proc_root)
{
    return proc_has_command(proc_root, "gpio-agent") || proc_has_command(proc_root, "gpio-net.sh") || proc_has_command(proc_root, "gpio-info.sh");
}
static int proc_has_poultryd(const char *proc_root)
{
    return proc_has_command(proc_root, "poultryd");
}
static int numeric_token_matches(const char *text, const gpio_pin_t *p)
{
    const char *q = text;
    while (q && *q) {
        if (isdigit((unsigned char)*q)) {
            char *end = NULL; long n = strtol(q, &end, 10);
            if (end != q && ((p->has_number && n == p->number) || (p->has_global && n == p->global_number))) return 1;
            q = end;
        } else q++;
    }
    return 0;
}
static int scan_legacy_file(const char *path, const gpio_pin_t *p, int *recognised)
{
    FILE *f = fopen(path, "r"); char line[1024]; int conflict = 0;
    if (!f) return 0;
    while (fgets(line, sizeof line, f)) {
        char lower[1024]; size_t n = strlen(line); if (n >= sizeof lower) n = sizeof lower - 1;
        for (size_t i=0;i<n;i++) { lower[i]=(char)tolower((unsigned char)line[i]); }
        lower[n]=0;
        if (strstr(lower,"gpio") || strstr(lower,"pin") || strstr(lower,"line") || strstr(lower,"export") || strstr(lower,"brightness")) {
            /* A keyword/comment is not proof of a parsed assignment. Count only
             * a numeric line reference or an exact named LED reference. */
            if (numeric_token_matches(line,p)) { conflict=1; (*recognised)++; }
            if (p->led_name[0] && strstr(lower,p->led_name)) { conflict=1; (*recognised)++; }
            else if (strpbrk(line,"0123456789") && (strchr(line,'=') || strchr(line,':'))) (*recognised)++;
        }
    }
    fclose(f); return conflict;
}
static int scan_legacy_directory(const char *dir,const gpio_pin_t *pin,int *recognised,int *files)
{
    DIR *d=opendir(dir);struct dirent *de;int conflict=0;if(!d)return 0;
    while((de=readdir(d))){
        if(de->d_name[0]=='.')continue;
        char path[512];struct stat st;
        if(snprintf(path,sizeof path,"%s/%s",dir,de->d_name)>=(int)sizeof path)continue;
        if(stat(path,&st)!=0||!S_ISREG(st.st_mode))continue;
        (*files)++;conflict|=scan_legacy_file(path,pin,recognised);
        if(*files>128){closedir(d);return conflict;}
    }
    closedir(d);return conflict;
}
static int legacy_line_conflict(gpio_sync_t *g, gpio_pin_t *p)
{
    int recognised = 0, conflict = 0, files = 0, running = proc_has_legacy_agent(g->proc_root);
    if (g->legacy_conf[0] && access(g->legacy_conf, R_OK) == 0) {
        files++; conflict |= scan_legacy_file(g->legacy_conf, p, &recognised);
    }
    if (g->legacy_scripts_dir[0]) {
        const char *scripts[] = {"gpio-agent.sh", "gpio-net.sh", "gpio-info.sh"};
        for (size_t i=0;i<sizeof scripts/sizeof scripts[0];i++) {
            char path[512]; int before=recognised;
            if (snprintf(path,sizeof path,"%s/%s",g->legacy_scripts_dir,scripts[i]) >= (int)sizeof path) continue;
            if (access(path,R_OK)==0) { files++; conflict |= scan_legacy_file(path,p,&recognised); }
            /* An installed but opaque output controller cannot be proven disjoint. */
            if (i==0 && access(path,R_OK)==0 && recognised==before) g->legacy_unknown=true;
        }
    }
    if (g->legacy_aux_dir[0]) conflict |= scan_legacy_directory(g->legacy_aux_dir,p,&recognised,&files);
    if (files > 0 && recognised == 0) g->legacy_unknown=true;
    if (running) {
        char controller[512];
        int have_controller = g->legacy_scripts_dir[0] &&
            snprintf(controller,sizeof controller,"%s/gpio-agent.sh",g->legacy_scripts_dir) < (int)sizeof controller &&
            access(controller,R_OK)==0;
        if (!have_controller || recognised==0) g->legacy_unknown=true;
    }
    /* Unknown/opaque legacy ownership fails closed even when its init action
       is currently stopped; known numeric/LED references are blocked per line. */
    if (g->legacy_unknown) return 1;
    if (conflict) return 1;
    return 0;
}

static void gpio_sync_discover_at(const char *dev_root, const char *sysfs_root)
{
    const char *devroot=dev_root&&*dev_root?dev_root:"/dev";
    const char *sysroot=sysfs_root&&*sysfs_root?sysfs_root:"/sys/class/gpio";
    DIR *d=opendir(devroot); struct dirent *de; int found=0;
    if(d){while((de=readdir(d))){if(!strncmp(de->d_name,"gpiochip",8)&&strspn(de->d_name+8,"0123456789")==strlen(de->d_name+8)&&de->d_name[8]){printf("GPIO discovery: %s/%s\n",devroot,de->d_name);found++;}}closedir(d);}
    char sysbus[320]; snprintf(sysbus,sizeof sysbus,"%s",sysroot);
    const char *roots[]={sysbus,"/sys/bus/gpio/devices"};
    for(size_t r=0;r<sizeof roots/sizeof roots[0];r++){
        d=opendir(roots[r]);if(!d)continue;
        while((de=readdir(d))){if(strncmp(de->d_name,"gpiochip",8)||!de->d_name[8])continue;char basep[320],npgp[320],labp[320],base[32]="?",ngpio[32]="?",lab[96]="?";
            snprintf(basep,sizeof basep,"%s/%s/base",roots[r],de->d_name);snprintf(npgp,sizeof npgp,"%s/%s/ngpio",roots[r],de->d_name);snprintf(labp,sizeof labp,"%s/%s/label",roots[r],de->d_name);
            (void)read_small(basep,base,sizeof base);(void)read_small(npgp,ngpio,sizeof ngpio);(void)read_small(labp,lab,sizeof lab);
            printf("GPIO discovery: %s/%s label=%s base=%s ngpio=%s\n",roots[r],de->d_name,lab,base,ngpio);found++;
        }closedir(d);
    }
    if(!found)printf("GPIO discovery: no gpiochip device/sysfs entries found\n");
}

/* Detect conflicts against every physical channel in the currently configured poultryd map.
 * A missing or unreadable map is handled by the caller as a global fail-closed condition. */
typedef struct {
    char id[41], label[100], backend[16], chip[128], led[64], owner[40], dir[8];
    int number, has_number, active_low;
} draft_pin_t;
static void json_file_string(FILE *f, const char *s)
{
    fputc('"',f);
    for (const unsigned char *p=(const unsigned char *)(s?s:""); *p; p++) {
        if (*p=='"' || *p=='\\') { fputc('\\',f); fputc(*p,f); }
        else if (*p<0x20) fprintf(f,"\\u%04x",*p);
        else fputc(*p,f);
    }
    fputc('"',f);
}
static int draft_add(draft_pin_t *pins,size_t *count,const draft_pin_t *p)
{
    for(size_t i=0;i<*count;i++) if(!strcmp(pins[i].id,p->id)) return 0;
    if(*count>=GPIO_SYNC_MAX) return -1;
    pins[(*count)++]=*p; return 0;
}
static void draft_debug(draft_pin_t *p,const char *debug_file,int global)
{
    char consumer[96]=""; int out=0,low=0,raw=0;
    if(debug_gpio_lookup(debug_file,global,consumer,sizeof consumer,&out,&low,&raw)) {
        p->active_low=low;
        if(consumer[0]) { snprintf(p->owner,sizeof p->owner,"kernel"); snprintf(p->dir,sizeof p->dir,"%s",out?"out":"in");
            snprintf(p->label,sizeof p->label,"GPIO %d (%.80s)",global,consumer); }
    }
}
static int ensure_parent_dirs(const char *file_path)
{
    char path[512]; size_t n=strlen(file_path);
    if (!n || n>=sizeof path) return -1;
    memcpy(path,file_path,n+1);
    char *slash=strrchr(path,'/'); if(!slash) return 0;
    if(slash==path) return 0;
    *slash=0;
    for(char *p=path+1; ;p++) {
        if(*p=='/' || *p=='\0') {
            char saved=*p; *p='\0';
            if(mkdir(path,0750)!=0 && errno!=EEXIST) return -1;
            struct stat st; if(stat(path,&st)!=0 || !S_ISDIR(st.st_mode)) return -1;
            *p=saved; if(!saved) break;
        }
    }
    return 0;
}

static int resolve_sysfs_chip(const char *sys, const char *devname, int *base, int *ngpio, char *lab, size_t lab_cap)
{
    char basep[384], ngp[384], labelp[384];
    if (lab && lab_cap) lab[0] = 0;
    snprintf(basep, sizeof basep, "%s/%s/base", sys, devname);
    snprintf(ngp, sizeof ngp, "%s/%s/ngpio", sys, devname);
    snprintf(labelp, sizeof labelp, "%s/%s/label", sys, devname);
    if (read_integer(basep, base) == 0 && read_integer(ngp, ngpio) == 0 && *ngpio >= 1 && *ngpio <= GPIO_SYNC_MAX) {
        if (lab && lab_cap) (void)read_small(labelp, lab, lab_cap);
        return 0;
    }
    /* Linux 6.x exposes /sys/class/gpio/gpiochip<base>/device/<devname> rather than /sys/class/gpio/<devname>. */
    DIR *sd = opendir(sys);
    struct dirent *se;
    if (!sd) return -1;
    while ((se = readdir(sd))) {
        if (strncmp(se->d_name, "gpiochip", 8) || !se->d_name[8]) continue;
        char linkp[1024]; struct stat st;
        int ln = snprintf(linkp, sizeof linkp, "%.255s/%.255s/device/%.255s", sys, se->d_name, devname);
        if (ln < 0 || (size_t)ln >= sizeof linkp || stat(linkp, &st) != 0 || !S_ISDIR(st.st_mode)) continue;
        snprintf(basep, sizeof basep, "%s/%s/base", sys, se->d_name);
        snprintf(ngp, sizeof ngp, "%s/%s/ngpio", sys, se->d_name);
        snprintf(labelp, sizeof labelp, "%s/%s/label", sys, se->d_name);
        if (read_integer(basep, base) == 0 && read_integer(ngp, ngpio) == 0 && *ngpio >= 1 && *ngpio <= GPIO_SYNC_MAX) {
            if (lab && lab_cap) (void)read_small(labelp, lab, lab_cap);
            closedir(sd);
            return 0;
        }
    }
    closedir(sd);
    return -1;
}

int gpio_sync_write_draft(const char *out_path,const char *dev_root,const char *sysfs_root,
                          const char *led_root,const char *debug_gpio_file,char *err,size_t err_cap)
{
    draft_pin_t *pins = calloc(GPIO_SYNC_MAX, sizeof *pins);
    size_t count = 0;
    int ret = -1;
    if (!pins) { if (err && err_cap) snprintf(err, err_cap, "out of memory"); return -1; }
    const char *dev=dev_root&&*dev_root?dev_root:"/dev";
    const char *sys=sysfs_root&&*sysfs_root?sysfs_root:"/sys/class/gpio";
    const char *leds=led_root&&*led_root?led_root:"/sys/class/leds";
    const char *debug=debug_gpio_file&&*debug_gpio_file?debug_gpio_file:"/sys/kernel/debug/gpio";
    DIR *d=opendir(dev); struct dirent *de;
    if(d) {
        while((de=readdir(d))) {
            if(strncmp(de->d_name,"gpiochip",8)||!de->d_name[8]||strspn(de->d_name+8,"0123456789")!=strlen(de->d_name+8))continue;
            char chip[256], lab[96]=""; int base=0,ngpio=0;
            snprintf(chip,sizeof chip,"%.120s/%.120s",dev,de->d_name);
            if(resolve_sysfs_chip(sys, de->d_name, &base, &ngpio, lab, sizeof lab) != 0) {
                printf("GPIO draft: %s found; line count/base unavailable under %s (no pin numbers invented)\n",chip,sys); continue;
            }
            printf("GPIO draft: %s label=%s base=%d ngpio=%d\n",chip,lab,base,ngpio);
            for(int off=0;off<ngpio;off++) {
                draft_pin_t x; memset(&x,0,sizeof x); snprintf(x.id,sizeof x.id,"GC%s_L%d",de->d_name+8,off);
                if (base==512 && off<54) snprintf(x.label,sizeof x.label,"MIO %d global %d (no connector pin assigned)",off,base+off);
                else if (base==512 && off<118) snprintf(x.label,sizeof x.label,"EMIO %d global %d (header route unverified)",off-54,base+off);
                else snprintf(x.label,sizeof x.label,"%.35s offset %d global %d",de->d_name,off,base+off);
                snprintf(x.backend,sizeof x.backend,"gpiod");snprintf(x.chip,sizeof x.chip,"%.127s",chip);
                snprintf(x.dir,sizeof x.dir,"in");snprintf(x.owner,sizeof x.owner,"TODO_USER");
                x.number=off;x.has_number=1;draft_debug(&x,debug,base+off);
                if(draft_add(pins,&count,&x)!=0){closedir(d);if(err&&err_cap)snprintf(err,err_cap,"too many GPIO lines for draft");goto out;}
            }
        }
        closedir(d);
    }
    d=opendir(sys);
    if(d) {
        while((de=readdir(d))) {
            if(strncmp(de->d_name,"gpio",4)||!isdigit((unsigned char)de->d_name[4])||strspn(de->d_name+4,"0123456789")!=strlen(de->d_name+4))continue;
            int num=atoi(de->d_name+4); draft_pin_t x; memset(&x,0,sizeof x); snprintf(x.id,sizeof x.id,"SYSFS_GPIO_%d",num);
            snprintf(x.label,sizeof x.label,"sysfs exported GPIO %d",num);snprintf(x.backend,sizeof x.backend,"sysfs");
            snprintf(x.dir,sizeof x.dir,"in");snprintf(x.owner,sizeof x.owner,"TODO_USER");x.number=num;x.has_number=1;draft_debug(&x,debug,num);
            char pth[384],v[32];snprintf(pth,sizeof pth,"%s/%s/direction",sys,de->d_name);
            if(read_small(pth,v,sizeof v)==0 && !strncmp(v,"out",3))snprintf(x.dir,sizeof x.dir,"out");
            (void)draft_add(pins,&count,&x);
        }
        closedir(d);
    }
    d=opendir(leds);
    if(d) {
        while((de=readdir(d))) {
            if(de->d_name[0]=='.')continue;
            char path[384],brightness[32]; struct stat st;
            snprintf(path,sizeof path,"%s/%s",leds,de->d_name);if(stat(path,&st)!=0||!S_ISDIR(st.st_mode))continue;
            snprintf(path,sizeof path,"%s/%s/brightness",leds,de->d_name);if(access(path,R_OK)!=0)continue;
            draft_pin_t x; memset(&x,0,sizeof x);
            size_t j=0;for(const unsigned char*q=(const unsigned char*)de->d_name;*q&&j<39;q++)x.id[j++]=(isalnum(*q)||*q=='_'||*q=='-')?(char)toupper(*q):'_';x.id[j]=0;
            if(!x.id[0])continue;
            snprintf(x.label,sizeof x.label,"LED %.60s (driver state only)",de->d_name);snprintf(x.backend,sizeof x.backend,"led");
            snprintf(x.led,sizeof x.led,"%.63s",de->d_name);snprintf(x.dir,sizeof x.dir,"out");snprintf(x.owner,sizeof x.owner,"TODO_USER");
            if(!strcmp(de->d_name,"mmc0::")||!strcmp(de->d_name,"mmc1::")||!strcmp(de->d_name,"usr_gpio"))snprintf(x.owner,sizeof x.owner,"kernel");
            (void)read_small(path,brightness,sizeof brightness);
            /* Map named LED consumers to the debug GPIO line, if present. */
            FILE *df=fopen(debug,"r"); if(df){char line[512];while(fgets(line,sizeof line,df)){if(strstr(line,de->d_name)){char *g=strstr(line,"gpio-");if(g){int n=atoi(g+5);x.number=n;x.has_number=1;draft_debug(&x,debug,n);}break;}}fclose(df);}
            (void)draft_add(pins,&count,&x);
        }
        closedir(d);
    }
    /* Include kernel-claimed debugfs consumers even if they are not exported
     * under /sys/class/gpio. These are always draft-only and owner=kernel. */
    FILE *df=fopen(debug,"r");
    if(df){char line[512];while(fgets(line,sizeof line,df)){
        char *gp=strstr(line,"gpio-"); if(!gp)continue; char *end=NULL; long num=strtol(gp+5,&end,10);
        if(end==gp+5||num<0||num>65535)continue;
        char consumer[96]="";char *lp=strchr(end,'('),*rp=lp?strchr(lp+1,')'):NULL;
        if(lp&&rp){size_t z=(size_t)(rp-lp-1);if(z>=sizeof consumer)z=sizeof consumer-1;memcpy(consumer,lp+1,z);consumer[z]=0;}
        if(!consumer[0])continue;
        draft_pin_t x;memset(&x,0,sizeof x);snprintf(x.id,sizeof x.id,"KERNEL_GPIO_%ld",num);
        snprintf(x.label,sizeof x.label,"GPIO %ld (%.55s)",num,consumer);snprintf(x.backend,sizeof x.backend,"sysfs");
        snprintf(x.dir,sizeof x.dir,"%s",strstr(rp?rp:""," out ")?"out":"in");snprintf(x.owner,sizeof x.owner,"kernel");
        x.number=(int)num;x.has_number=1;draft_debug(&x,debug,(int)num);
        (void)draft_add(pins,&count,&x);
    }fclose(df);}
    if(!out_path||!*out_path){if(err&&err_cap)snprintf(err,err_cap,"draft output path is empty");goto out;}
    if (ensure_parent_dirs(out_path)!=0) { if(err&&err_cap)snprintf(err,err_cap,"cannot create draft directory for %s: %s",out_path,strerror(errno)); goto out; }
    int fd=open(out_path,O_WRONLY|O_CREAT|O_EXCL,0600);
    if(fd<0){if(err&&err_cap)snprintf(err,err_cap,"refusing to overwrite %s: %s",out_path,strerror(errno));goto out;}
    FILE *f=fdopen(fd,"w");if(!f){close(fd);unlink(out_path);goto out;}
    fprintf(f,"{\n  \"schema_version\": 1,\n  \"description\": \"DRAFT ONLY. No pins are writable. Verify every connector assignment and owner before editing.\",\n  \"pins\": [\n");
    for(size_t i=0;i<count;i++) {
        draft_pin_t *x=&pins[i];if(i)fprintf(f,",\n");fprintf(f,"    {\"id\":");json_file_string(f,x->id);fprintf(f,",\"label\":");json_file_string(f,x->label);
        fprintf(f,",\"backend\":");json_file_string(f,x->backend);
        if(!strcmp(x->backend,"gpiod")){fprintf(f,",\"chip\":");json_file_string(f,x->chip);}
        if(!strcmp(x->backend,"led")){fprintf(f,",\"led\":");json_file_string(f,x->led);}
        if(x->has_number)fprintf(f,",\"number\":%d",x->number);
        fprintf(f,",\"dir\":");json_file_string(f,x->dir);fprintf(f,",\"active_low\":%s,\"boot_state\":\"LOW\",\"allow_write\":false,\"owner\":",x->active_low?"true":"false");json_file_string(f,x->owner);fprintf(f,"}");
    }
    fprintf(f,"\n  ]\n}\n");
    if(fclose(f)!=0){unlink(out_path);if(err&&err_cap)snprintf(err,err_cap,"failed writing GPIO draft");goto out;}
    printf("GPIO draft written: %s (%zu read-only entries; existing files are never overwritten)\n",out_path,count);
    ret = 0;
out:
    free(pins);
    return ret;
}

static int physical_backend_class(const char *be)
{
    if (!strcmp(be,"sysfs") || !strcmp(be,"sysfs_gpio")) return 1;
    if (!strcmp(be,"gpiod")) return 2;
    if (!strcmp(be,"axi_gpio")) return 3;
    return 0;
}
static bool map_conflicts(const jv_t *root,const gpio_pin_t*p)
{
    const jv_t *channels=jget(root,"channels"),*sysfs=jget(root,"sysfs_gpio"),*blocks=jget(root,"axi_gpio");
    const char *defbe=cfg_str(root,"default_backend","sim");int64_t chip_base=512,v;
    int candidate_class=physical_backend_class(p->backend);
    if(cfg_i64(sysfs,"chip_base",&v)==CFG_OK)chip_base=v;
    for(size_t i=0;i<jlen(channels);i++){
        const jv_t *ch=jat(channels,i);const char *be=cfg_str(ch,"backend",defbe);
        int map_class=physical_backend_class(be);
        /* A physical line can be exposed by more than one Linux interface (for example,
         * sysfs and GPIO character-device ABI). Without a proven cross-interface mapping,
         * fail closed rather than assume the channels are distinct. */
        if(candidate_class && map_class && candidate_class!=map_class)return true;
        if((!strcmp(p->backend,"sysfs")&&(!strcmp(be,"sysfs_gpio")||!strcmp(be,"sysfs")))||
           (!strcmp(p->backend,"gpiod")&&!strcmp(be,"gpiod"))){
            int64_t line=-1;if(cfg_i64(ch,"line",&line)!=CFG_OK)continue;
            if(!strcmp(p->backend,"sysfs")&&p->has_number&&chip_base+line==p->number)return true;
            if(!strcmp(p->backend,"gpiod")&&p->has_number&&!strcmp(cfg_str(ch,"chip",""),p->chip)&&line==p->number)return true;
        }
        if(!strcmp(p->backend,"axi_gpio")&&!strcmp(be,"axi_gpio")&&p->has_address&&p->has_bit){
            const char *bid=cfg_str(ch,"axi","");int64_t chno=1;
            (void)cfg_i64(ch,"channel",&chno);
            for(size_t k=0;k<jlen(blocks);k++){const jv_t*blk=jat(blocks,k);int64_t base=-1;
                if(strcmp(cfg_str(blk,"id",""),bid)||cfg_i64(blk,"base",&base)!=CFG_OK)continue;
                // All pins in one AXI channel share a 32-bit data/direction register.
                // Refuse the entire channel if poultryd owns any bit in that register.
                const char *bdev=cfg_str(blk,"device","");
                if(((uint64_t)base==p->address&&chno==(p->has_channel?p->channel:1))||(bdev[0]&&!strcmp(bdev,p->axi_device)))return true;
            }
        }
    }
    return false;
}

static int make_pin_io(gpio_sync_t*g,gpio_pin_t*p,size_t index,bool readonly)
{
    if(!g->owner_map_ok){set_error(p,"owner_map_unavailable");return -1;}
    if(!strcmp(p->backend,"led")) {
        if(!p->led_name[0]) { set_error(p,"TODO_USER: LED class name not assigned"); return -1; }
    } else if(!p->has_number&&strcmp(p->backend,"axi_gpio")){set_error(p,"TODO_USER: line not assigned");return -1;}
    if(!strcmp(p->backend,"gpiod")&&!path_is_gpiochip(p->chip)){set_error(p,"invalid gpiochip path");return -1;}
    if(!strcmp(p->backend,"axi_gpio")&&(!p->has_address||!p->has_bit)){set_error(p,"TODO_USER: AXI address/bit not assigned");return -1;}
    if(!strcmp(p->backend,"axi_gpio")&&(!p->axi_device[0]||strncmp(p->axi_device,"/dev/",5)||strstr(p->axi_device,"..")|| (strcmp(p->axi_mode,"devmem")&&strcmp(p->axi_mode,"uio")))){set_error(p,"TODO_USER: AXI device/mode not assigned");return -1;}
    if(!strcmp(p->backend,"axi_gpio")&&!strcmp(p->axi_mode,"uio")&&(strncmp(p->axi_device,"/dev/uio",8)||!p->axi_device[8]||strspn(p->axi_device+8,"0123456789")!=strlen(p->axi_device+8))){set_error(p,"invalid UIO device path (expected /dev/uioN)");return -1;}
    if(!strcmp(p->backend,"axi_gpio")&&p->has_address&&p->address==0x41220000ULL){set_error(p,"field relay bank 0x41220000 reserved for poultryd");return -1;}
    if(!strcmp(p->backend,"sysfs")&&p->number<0){set_error(p,"invalid sysfs GPIO number");return -1;}
    if(!strcmp(p->backend,"gpiod")&&p->number<0){set_error(p,"invalid gpiochip line offset");return -1;}
    if(p->output&&!p->allow_effective&&!(readonly&&!strcmp(p->backend,"led"))){set_error(p,"write_disabled_or_pin_reserved");return -1;}

    char path[320];snprintf(path,sizeof path,"%s/gpio-pin-%zu-%ld.json",g->tmp_dir,index,(long)getpid());
    FILE*f=fopen(path,"w");if(!f){set_error(p,"cannot create temporary GPIO map");return -1;}chmod(path,0600);
    fprintf(f,"{\"default_backend\":\"sim\",\"sysfs_gpio\":{\"root\":\"");
    for(const char*q=g->sysfs_root;*q;q++){if(*q=='\\'||*q=='\"')fputc('\\',f);fputc(*q,f);}fprintf(f,"\",\"chip_base\":0},\"leds\":{\"root\":\""); for(const char*q=g->led_root;*q;q++){if(*q=='\\'||*q=='\"')fputc('\\',f);fputc(*q,f);} fprintf(f,"\"},\"axi_gpio\":[");
    if(!strcmp(p->backend,"axi_gpio")){fprintf(f,"{\"id\":\"ax0\",\"dual\":%s,\"device\":\"",(p->has_channel&&p->channel==2)?"true":"false");for(const char*q=p->axi_device;*q;q++){if(*q=='\\'||*q=='\"')fputc('\\',f);fputc(*q,f);}fprintf(f,"\",\"mode\":\"%s\",\"base\":\"0x%" PRIx64 "\",\"size\":4096}",p->axi_mode,p->address);}
    fprintf(f,"],\"channels\":[{\"name\":\"pin%zu\",\"dir\":\"%s\",\"safe\":%s,\"active_low\":%s,\"backend\":\"%s\"",index,(p->output&&!readonly)?"out":"in",p->boot_high?"true":"false",p->active_low?"true":"false",
        !strcmp(p->backend,"sysfs")?"sysfs_gpio":p->backend);
    if(!strcmp(p->backend,"led")) { fprintf(f,",\"led\":\""); for(const char*q=p->led_name;*q;q++){if(*q=='\\'||*q=='\"')fputc('\\',f);fputc(*q,f);} fprintf(f,"\""); }
    else if(!strcmp(p->backend,"sysfs"))fprintf(f,",\"line\":%d",p->number);
    else if(!strcmp(p->backend,"gpiod")){fprintf(f,",\"chip\":\"");for(const char*q=p->chip;*q;q++){if(*q=='\\'||*q=='\"')fputc('\\',f);fputc(*q,f);}fprintf(f,"\",\"line\":%d",p->number);}
    else fprintf(f,",\"axi\":\"ax0\",\"channel\":%d,\"bit\":%d",p->has_channel?p->channel:1,p->bit);
    fprintf(f,"}]}\n");if(fclose(f)!=0){unlink(path);set_error(p,"cannot close temporary GPIO map");return -1;}
    char err[192]="";p->io=io_open(path,NULL,err,sizeof err);unlink(path);
    if(!p->io){set_error(p,err[0]?err:"GPIO backend initialization failed");return -1;}
    p->actual_known=false;return 0;
}

static bool read_pin(gpio_pin_t*p)
{
    if(!p->io){p->actual_known=false;return false;}bool v=false;
    if(io_get(p->io,0,&v)!=0){p->actual_known=false;set_error(p,"readback_failed");return false;}
    p->actual=v;p->actual_known=true;
    if (!strcmp(p->backend,"led") && p->has_global && p->global_number >= 0 && p->global_number <= 1000000) {
        char consumer[96]=""; int out=0,low=0,raw=0;
        if (debug_gpio_lookup(p->map_path[0]?p->map_path:"/sys/kernel/debug/gpio",p->global_number,consumer,sizeof consumer,&out,&low,&raw)) {
            bool debug_logical = (raw != 0) ^ (low != 0);
            if (debug_logical != p->actual) set_error(p,"led_debug_mismatch");
            else if (!strcmp(p->error,"led_debug_mismatch")) set_error(p,"");
        }
    }
    return true;
}

gpio_sync_t *gpio_sync_open_ex(const char *pins_path,const char *map_path,const gpio_sync_options_t *options,char *err,size_t err_cap)
{
    if(!pins_path||!*pins_path)return NULL;
    jv_t *root=json_load(pins_path,err,err_cap);if(!root)return NULL;
    const jv_t *arr=jget(root,"pins");if(!arr||arr->t!=J_ARR||jlen(arr)>GPIO_SYNC_MAX){if(err&&err_cap)snprintf(err,err_cap,"gpio_pins.json: pins must be an array of at most %d entries",GPIO_SYNC_MAX);json_free(root);return NULL;}
    gpio_sync_t*g=calloc(1,sizeof *g);if(!g){json_free(root);return NULL;}
    const gpio_sync_options_t *o=options;
    snprintf(g->sysfs_root,sizeof g->sysfs_root,"%s",o&&o->sysfs_root&&*o->sysfs_root?o->sysfs_root:"/sys/class/gpio");
    snprintf(g->led_root,sizeof g->led_root,"%s",o&&o->led_root&&*o->led_root?o->led_root:"/sys/class/leds");
    snprintf(g->dev_root,sizeof g->dev_root,"%s",o&&o->dev_root&&*o->dev_root?o->dev_root:"/dev");
    snprintf(g->debug_gpio_file,sizeof g->debug_gpio_file,"%s",o&&o->debug_gpio_file&&*o->debug_gpio_file?o->debug_gpio_file:"/sys/kernel/debug/gpio");
    snprintf(g->legacy_conf,sizeof g->legacy_conf,"%s",o&&o->legacy_conf?o->legacy_conf:"/etc/gpio-agent.conf");
    snprintf(g->legacy_scripts_dir,sizeof g->legacy_scripts_dir,"%s",o&&o->legacy_scripts_dir?o->legacy_scripts_dir:"/usr/local/bin");
    snprintf(g->legacy_aux_dir,sizeof g->legacy_aux_dir,"%s",o&&o->legacy_aux_dir?o->legacy_aux_dir:"/root/gpio_control");
    snprintf(g->proc_root,sizeof g->proc_root,"%s",o&&o->proc_root&&*o->proc_root?o->proc_root:"/proc");
    g->gpio_only=o&&o->gpio_only;
    snprintf(g->tmp_dir,sizeof g->tmp_dir,"%s",o&&o->tmp_dir&&*o->tmp_dir?o->tmp_dir:"/tmp");(void)mkdir(g->tmp_dir,0700);
    jv_t *map=NULL;char maperr[160]="";
    if(map_path&&*map_path)map=json_load(map_path,maperr,sizeof maperr);
    if(map&&jget(map,"channels")&&jget(map,"channels")->t==J_ARR) {
        const jv_t *channels=jget(map,"channels");
        g->owner_map_ok = jlen(channels)>0 || (g->gpio_only && !proc_has_poultryd(g->proc_root));
    } else if ((!map_path || !*map_path || access(map_path,F_OK)!=0) && g->gpio_only && !proc_has_poultryd(g->proc_root)) {
        g->owner_map_ok=true;
    }
    for(size_t i=0;i<jlen(arr);i++){
        const jv_t*j=jat(arr,i);gpio_pin_t*p=&g->pins[g->count];
        const char*id=cfg_str(j,"id","");if(!id_valid(id)){if(err&&err_cap)snprintf(err,err_cap,"gpio_pins.json: invalid pin id at index %zu",i);goto bad;}
        for(size_t k=0;k<g->count;k++)if(!strcmp(g->pins[k].id,id)){if(err&&err_cap)snprintf(err,err_cap,"gpio_pins.json: duplicate pin id %s",id);goto bad;}
        snprintf(p->id,sizeof p->id,"%s",id);snprintf(p->label,sizeof p->label,"%s",cfg_str(j,"label",id));
        snprintf(p->map_path,sizeof p->map_path,"%s",g->debug_gpio_file);
        snprintf(p->backend,sizeof p->backend,"%s",cfg_str(j,"backend",""));snprintf(p->owner,sizeof p->owner,"%s",cfg_str(j,"owner","TODO_USER"));
        snprintf(p->chip,sizeof p->chip,"%s",cfg_str(j,"chip",""));
        snprintf(p->led_name,sizeof p->led_name,"%s",cfg_str(j,"led",""));
        snprintf(p->axi_device,sizeof p->axi_device,"%s",cfg_str(j,"device",""));
        snprintf(p->axi_mode,sizeof p->axi_mode,"%s",cfg_str(j,"mode",""));
        const char*dir=cfg_str(j,"dir","");if(strcmp(dir,"out")&&strcmp(dir,"in")){if(err&&err_cap)snprintf(err,err_cap,"gpio_pins.json: pin %s has invalid dir",id);goto bad;}
        p->output=!strcmp(dir,"out");
        const jv_t *al=jget(j,"active_low"), *aw=jget(j,"allow_write"), *lf=jget(j,"led_function_confirmed");
        if ((al && al->t!=J_BOOL) || (aw && aw->t!=J_BOOL) || (lf && lf->t!=J_BOOL)) { if(err&&err_cap)snprintf(err,err_cap,"gpio_pins.json: pin %s boolean fields must be JSON booleans",id); goto bad; }
        p->active_low=jbool(al,false); p->led_function_confirmed=jbool(lf,false);
        const char *boot=cfg_str(j,"boot_state","LOW");if(strcmp(boot,"LOW")&&strcmp(boot,"HIGH")){if(err&&err_cap)snprintf(err,err_cap,"gpio_pins.json: pin %s boot_state must be LOW or HIGH",id);goto bad;}
        p->boot_high=!strcmp(boot,"HIGH");
        p->allow_config=jbool(aw,false);
        int64_t n=0;p->has_number=cfg_i64(j,"number",&n)==CFG_OK;if(p->has_number){if(n<0||n>65535){set_error(p,"invalid pin number");p->has_number=false;}else p->number=(int)n;}
        p->has_bit=cfg_i64(j,"bit",&n)==CFG_OK;if(p->has_bit){if(n<0||n>31){set_error(p,"invalid AXI bit");p->has_bit=false;}else p->bit=(int)n;}
        p->has_channel=cfg_i64(j,"channel",&n)==CFG_OK;if(p->has_channel){if(n<1||n>2){set_error(p,"invalid AXI GPIO channel");p->has_channel=false;}else p->channel=(int)n;}
        p->has_address=cfg_i64(j,"address",&n)==CFG_OK;if(p->has_address){if(n<=0){set_error(p,"invalid AXI GPIO address");p->has_address=false;}else p->address=(uint64_t)n;}
        if(strcmp(p->backend,"sysfs")&&strcmp(p->backend,"gpiod")&&strcmp(p->backend,"axi_gpio")&&strcmp(p->backend,"led"))set_error(p,"unsupported GPIO backend");
        if (!strcmp(p->backend,"sysfs") && p->has_number) { p->global_number=p->number; p->has_global=true; }
        if (!strcmp(p->backend,"gpiod") && p->has_number) { int base=0; if(chip_global_base(g->sysfs_root,p->chip,&base)==0){p->global_number=base+p->number;p->has_global=true;} }
        if (!strcmp(p->backend,"led") && p->has_number) { p->global_number=p->number;p->has_global=true; }
        if(p->has_global){char consumer[96]="";int out=0,low=0,raw=0;
            if(debug_gpio_lookup(g->debug_gpio_file,p->global_number,consumer,sizeof consumer,&out,&low,&raw) && consumer[0]){
                p->kernel_owned=true;
                if (!strcmp(p->backend,"sysfs") || !strcmp(p->backend,"gpiod")) { snprintf(p->owner,sizeof p->owner,"kernel"); set_error(p,"kernel_line_claimed"); }
            }
        }
        if(!g->owner_map_ok)set_error(p,"owner_map_unavailable");
        else if(map && map_conflicts(map,p)){snprintf(p->owner,sizeof p->owner,"poultryd");set_error(p,"pin_in_use_by_poultryd");}
        if(p->output && legacy_line_conflict(g,p)) { if(g->legacy_unknown){snprintf(p->owner,sizeof p->owner,"legacy_unknown");set_error(p,"legacy_pin_ownership_unknown");} else {snprintf(p->owner,sizeof p->owner,"legacy");set_error(p,"pin_in_use_by_legacy_gpio_agent");} }
        if(!strcmp(p->backend,"axi_gpio")&&p->has_address&&p->address==0x41220000ULL){snprintf(p->owner,sizeof p->owner,"poultryd");set_error(p,"pin_in_use_by_poultryd");}
        if(!strcmp(p->backend,"axi_gpio")) {
            for(size_t k=0;k<g->count;k++) {
                const gpio_pin_t *q=&g->pins[k];
                if(!strcmp(q->backend,"axi_gpio") && (p->output || q->output) &&
                   ((p->has_address && q->has_address && p->address==q->address && (p->has_channel?p->channel:1)==(q->has_channel?q->channel:1)) ||
                    (p->axi_device[0] && !strcmp(p->axi_device,q->axi_device)))) { set_error(p,"axi_channel_shared_within_agent"); break; }
            }
        }
        bool reserved_led = !strcmp(p->backend,"led") &&
            (!strcmp(p->led_name,"mmc0::") || !strcmp(p->led_name,"mmc1::") ||
             (!strcmp(p->led_name,"usr_gpio") && !p->led_function_confirmed));
        p->allow_effective=p->output&&p->allow_config&&!strcasecmp(p->owner,"user")&&g->owner_map_ok&&
            !(p->kernel_owned && (!strcmp(p->backend,"sysfs") || !strcmp(p->backend,"gpiod")))&&!reserved_led&&!p->error[0];
        if(!p->output)p->allow_effective=false;
        g->count++;
        if(!p->error[0]){
            if (p->output) {
                // Disabled sysfs/gpiod/AXI outputs are never opened as inputs or outputs.
                // LED-class brightness is safe to read read-only without claiming its GPIO.
                if (p->allow_effective && make_pin_io(g,p,i,false) != 0) p->allow_effective=false;
                else if (!p->allow_effective && !strcmp(p->backend,"led")) {
                    /* Read-only LED-class access reports the LED driver state, never enables writes. */
                    p->error[0]=0;
                    (void)make_pin_io(g,p,i,true);
                }
            } else {
                (void)make_pin_io(g,p,i,false);
            }
        }
        if(p->io)(void)read_pin(p);
    }
    json_free(map);json_free(root);gpio_sync_discover_at(g->dev_root,g->sysfs_root);
    printf("GPIO sync: loaded %zu configured pin(s); poultry io_map %s; legacy guard %s\n",g->count,g->owner_map_ok?"verified":"NOT VERIFIED — outputs fail closed",g->legacy_unknown?"UNKNOWN — all outputs disabled":"checked");
    return g;
bad:
    json_free(map);json_free(root);gpio_sync_close(g);return NULL;
}

gpio_sync_t *gpio_sync_open(const char *pins_path,const char *map_path,const char *sysfs_root,const char *tmp_dir,char *err,size_t err_cap)
{
    gpio_sync_options_t o; memset(&o,0,sizeof o); o.sysfs_root=sysfs_root; o.tmp_dir=tmp_dir;
    return gpio_sync_open_ex(pins_path,map_path,&o,err,err_cap);
}

static int gpio_http(gpio_post_fn post,void*ctx,const char*key,const char*action,const char*extra,char*resp,size_t cap)
{
    char body[GPIO_BODY_CAP];sbuf_t b;sb_init(&b,body,sizeof body);sb_add(&b,"{\"key\":");sb_str(&b,key);sb_add(&b,",\"action\":");sb_str(&b,action);if(extra&&*extra){sb_add(&b,",");sb_add(&b,extra);}sb_add(&b,"}");
    if (b.failed) return -1;
    return post(ctx,body,b.n,resp,cap);
}
static int gpio_report(gpio_sync_t*g,const char*key,gpio_post_fn post,void*ctx)
{
    char *resp=malloc(GPIO_RESP_CAP);if(!resp)return -1;
    char extra[GPIO_BODY_CAP];sbuf_t b;sb_init(&b,extra,sizeof extra);struct timespec now; if(clock_gettime(CLOCK_REALTIME,&now)!=0){free(resp);return -1;}sb_add(&b,"\"report_ts_ms\":");sb_num(&b,(long long)now.tv_sec*1000LL+now.tv_nsec/1000000LL);sb_add(&b,",\"pins\":[");
    for(size_t i=0;i<g->count;i++){gpio_pin_t*p=&g->pins[i];if(i)sb_add(&b,",");sb_add(&b,"{\"id\":");sb_str(&b,p->id);sb_add(&b,",\"label\":");sb_str(&b,p->label);sb_add(&b,",\"backend\":");sb_str(&b,p->backend);
        sb_add(&b,",\"number\":");if(p->has_number)sb_num(&b,p->number);else sb_add(&b,"null");
        sb_add(&b,",\"address\":");if(p->has_address){char a[32];snprintf(a,sizeof a,"0x%" PRIx64,p->address);sb_str(&b,a);}else sb_add(&b,"null");
        sb_add(&b,",\"bit\":");if(p->has_bit)sb_num(&b,p->bit);else sb_add(&b,"null");
        sb_add(&b,",\"chip\":");if(p->chip[0])sb_str(&b,p->chip);else sb_add(&b,"null");
        sb_add(&b,",\"led\":");if(p->led_name[0])sb_str(&b,p->led_name);else sb_add(&b,"null");
        sb_add(&b,",\"dir\":");sb_str(&b,p->output?"out":"in");sb_add(&b,",\"active_low\":");sb_bool(&b,p->active_low);sb_add(&b,",\"boot_state\":");sb_str(&b,p->boot_high?"HIGH":"LOW");
        sb_add(&b,",\"allow_write\":");sb_bool(&b,p->allow_effective);sb_add(&b,",\"owner\":");sb_str(&b,p->owner);sb_add(&b,"}");
    }
    sb_add(&b,"],\"states\":[");
    for(size_t i=0;i<g->count;i++){gpio_pin_t*p=&g->pins[i];if(i)sb_add(&b,",");sb_add(&b,"{\"pin\":");sb_str(&b,p->id);sb_add(&b,",\"actual\":");if(p->actual_known)sb_bool(&b,p->actual);else sb_add(&b,"null");sb_add(&b,",\"request_id\":");sb_str(&b,p->request_id);sb_add(&b,",\"error\":");sb_str(&b,p->error);sb_add(&b,"}");}
    sb_add(&b,"]");if(b.failed){free(resp);return -1;}
    int rc=gpio_http(post,ctx,key,"gpio_report",extra,resp,GPIO_RESP_CAP);if(rc==0){jv_t*r=json_parse(resp,NULL,0);const jv_t*ok=jget(r,"ok"),*stale=jget(r,"stale");rc=ok&&ok->t==J_BOOL&&ok->b&&!(stale&&stale->t==J_BOOL&&stale->b)?0:-1;json_free(r);}
    free(resp);return rc;
}

int gpio_sync_boot_report(gpio_sync_t*g,const char*key,gpio_post_fn post,void*ctx)
{
    if (!g) return 0;
    int rc=gpio_report(g,key,post,ctx);
    if(rc){g->fail_streak++;fprintf(stderr,"GPIO sync: startup report failed; pins remain at boot state\n");}else g->fail_streak=0;
    return rc;
}

int gpio_sync_tick(gpio_sync_t*g,const char*key,gpio_post_fn post,void*ctx)
{
    if (!g) return 0;
    char*resp=malloc(GPIO_RESP_CAP);
    if(!resp)return -1;
    int rc=gpio_http(post,ctx,key,"gpio_poll",NULL,resp,GPIO_RESP_CAP);
    if(rc!=0){g->fail_streak++;free(resp);fprintf(stderr,"GPIO sync: poll failed; retaining last GPIO state\n");return -1;}
    jv_t*r=json_parse(resp,NULL,0);free(resp);const jv_t*ok=jget(r,"ok"),*pending=jget(r,"pending");
    if(!ok||ok->t!=J_BOOL||!ok->b||!pending||pending->t!=J_ARR){json_free(r);g->fail_streak++;fprintf(stderr,"GPIO sync: invalid/denied poll response\n");return -1;}
    g->pending_count=(int)jlen(pending);
    for(size_t i=0;i<jlen(pending);i++){
        const jv_t*x=jat(pending,i);const char*id=jstr(jget(x,"pin"),"");const char*val=jstr(jget(x,"value"),"");const char*rid=jstr(jget(x,"request_id"),"");
        gpio_pin_t*p=NULL;for(size_t k=0;k<g->count;k++)if(!strcmp(g->pins[k].id,id)){p=&g->pins[k];break;}
        if(!p||!p->output||!p->allow_effective||!p->io||!id_valid(id)||!rid[0]||strlen(rid)>=sizeof p->request_id|| (strcmp(val,"HIGH")&&strcmp(val,"LOW"))){fprintf(stderr,"GPIO sync: rejected unsafe or malformed pending entry for pin %s\n",id);continue;}
        snprintf(p->request_id,sizeof p->request_id,"%s",rid);bool desired=!strcmp(val,"HIGH");
        if(io_set(p->io,0,desired)!=0){set_error(p,"write_failed");p->actual_known=false;continue;}
        p->error[0]=0;
        if(!read_pin(p)){if(!p->error[0])set_error(p,"readback_failed");}
    }
    json_free(r);
    for(size_t i=0;i<g->count;i++)if(g->pins[i].io)(void)read_pin(&g->pins[i]);
    rc=gpio_report(g,key,post,ctx);if(rc){g->fail_streak++;fprintf(stderr,"GPIO sync: report failed; retaining last physical state\n");}else g->fail_streak=0;return rc;
}
int gpio_sync_interval_s(const gpio_sync_t*g,int idle_s,int pending_s){if(!g)return idle_s;int n=g->pending_count?pending_s:idle_s;if(n<2)n=2;if(n>10)n=10;return n;}
int gpio_sync_pending(const gpio_sync_t*g){return g?g->pending_count:0;}
void gpio_sync_close(gpio_sync_t*g){if(!g)return;for(size_t i=0;i<g->count;i++)if(g->pins[i].io)io_close(g->pins[i].io);free(g);}
