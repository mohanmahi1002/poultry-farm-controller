#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define BODY_MAX 2048
#define HEAD_MAX 4096
#define CLIENTS 64
#define IP_BUCKETS 32
#define ROLES 2

typedef struct { char ip[INET_ADDRSTRLEN]; time_t window; unsigned bad; time_t locked_until; time_t rate_sec; unsigned rate_count; unsigned write_count; } ip_state_t;
static ip_state_t ips[IP_BUCKETS];
static volatile sig_atomic_t stop_flag;
static char bind_ip[INET_ADDRSTRLEN] = "127.0.0.1";
static int listen_port = 8081;
static char ro_key[129], rw_key[129], daemon_token[129];
static const char *daemon_host = "127.0.0.1";
static int daemon_port = 8080;

static void on_signal(int s) { (void)s; stop_flag = 1; }
static int write_all(int fd, const void *data, size_t len) {
    const char *p = (const char *)data;
    while (len) {
        ssize_t n = send(fd, p, len, MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        p += (size_t)n;
        len -= (size_t)n;
    }
    return 0;
}
static int ct_equal(const char *a, const char *b) {
    size_t i, na = strlen(a), nb = strlen(b), n = na > nb ? na : nb;
    unsigned char d = (unsigned char)(na ^ nb);
    for (i=0; i<n; i++) d |= (unsigned char)((i<na?a[i]:0) ^ (i<nb?b[i]:0));
    return d == 0;
}
static int read_config(const char *path) {
    struct stat st; FILE *f; char line[512];
    if (stat(path,&st) || !S_ISREG(st.st_mode) || (st.st_mode & 077) != 0) return -1;
    f=fopen(path,"r"); if(!f) return -1;
    while(fgets(line,sizeof line,f)) {
        char *p=line,*eq,*end;
        while(*p==' '||*p=='\t')p++;
        if(!*p||*p=='#'||*p=='\n')continue;
        end=strpbrk(p,"\r\n"); if(end)*end=0;
        eq=strchr(p,'='); if(!eq) { fclose(f); return -1; } *eq++=0;
        if(!strcmp(p,"bind")) snprintf(bind_ip,sizeof bind_ip,"%s",eq);
        else if(!strcmp(p,"port")) listen_port=atoi(eq);
        else if(!strcmp(p,"daemon_port")) daemon_port=atoi(eq);
        else if(!strcmp(p,"ro_key")) snprintf(ro_key,sizeof ro_key,"%s",eq);
        else if(!strcmp(p,"rw_key")) snprintf(rw_key,sizeof rw_key,"%s",eq);
        else if(!strcmp(p,"daemon_token_eth")) snprintf(daemon_token,sizeof daemon_token,"%s",eq);
        else { fclose(f); return -1; }
    }
    fclose(f);
    if(strlen(ro_key)<32 || strlen(rw_key)<32 || strlen(daemon_token)<32 ||
       ct_equal(ro_key,rw_key) || listen_port<1024 || listen_port>65535 || daemon_port<1 || daemon_port>65535) return -1;
    struct in_addr a; return inet_pton(AF_INET,bind_ip,&a)==1 ? 0 : -1;
}
static void send_error(int fd,int code,const char *error,const char *msg) {
    char body[384],head[512]; int bl,hl;
    bl=snprintf(body,sizeof body,"{\"ok\":false,\"error\":\"%s\",\"msg\":\"%s\"}",error,msg);
    hl=snprintf(head,sizeof head,"HTTP/1.1 %d %s\r\nContent-Type: application/json\r\nContent-Length: %d\r\nConnection: close\r\n\r\n",code,
        code==400?"Bad Request":code==401?"Unauthorized":code==403?"Forbidden":code==404?"Not Found":code==405?"Method Not Allowed":code==413?"Payload Too Large":code==429?"Too Many Requests":"Bad Gateway",bl);
    (void)write_all(fd,head,(size_t)hl); (void)write_all(fd,body,(size_t)bl);
}
static ip_state_t *ip_get(const char *ip) {
    unsigned i; ip_state_t *empty=NULL;
    for(i=0;i<IP_BUCKETS;i++) { if(!strcmp(ips[i].ip,ip)) return &ips[i]; if(!ips[i].ip[0]&&!empty)empty=&ips[i]; }
    if(!empty) empty=&ips[(unsigned)time(NULL)%IP_BUCKETS];
    memset(empty,0,sizeof *empty); snprintf(empty->ip,sizeof empty->ip,"%s",ip); return empty;
}
static int read_request(int fd,char *buf,size_t cap,size_t *head_len,size_t *body_len) {
    size_t n=0; char *sep; ssize_t r;
    while(n+1<cap && !(sep=strstr(buf,"\r\n\r\n"))) {
        r=recv(fd,buf+n,cap-n-1,0); if(r<=0)return -1; n+=(size_t)r; buf[n]=0;
    }
    sep=strstr(buf,"\r\n\r\n"); if(!sep)return -1;
    *head_len=(size_t)(sep+4-buf);
    long cl=0;
    char *p = strstr(buf, "\r\n");
    if (p) p += 2;
    while (p && p < sep) {
        char *e = strstr(p, "\r\n");
        if (!e || e == p) break;
        if (!strncasecmp(p, "Content-Length:", 15)) {
            char tmp[32]; size_t z = (size_t)(e - (p + 15));
            char *v = p + 15;
            while (v < e && (*v == ' ' || *v == '\t')) v++;
            z = (size_t)(e - v);
            if (!z || z >= sizeof tmp) return -1;
            memcpy(tmp, v, z); tmp[z] = 0;
            char *endp = NULL; errno = 0; cl = strtol(tmp, &endp, 10);
            if (errno || !endp || *endp) return -1;
            break;
        }
        p = e + 2;
    }
    if(cl<0 || cl>BODY_MAX)return -2;
    while(n<*head_len+(size_t)cl && n+1<cap) { r=recv(fd,buf+n,cap-n-1,0); if(r<=0)return -1; n+=(size_t)r; }
    if(n<*head_len+(size_t)cl)return -1;
    buf[n]=0; *body_len=(size_t)cl; return 0;
}
static int daemon_proxy(const char *method,const char *path,const char *body,size_t bl,char *response,size_t cap,size_t *resp_len) {
    int s; struct sockaddr_in a; char req[HEAD_MAX+BODY_MAX+1]; int n; size_t used=0; ssize_t r;
    s=socket(AF_INET,SOCK_STREAM,0); if(s<0)return -1;
    memset(&a,0,sizeof a); a.sin_family=AF_INET; a.sin_port=htons((uint16_t)daemon_port); inet_pton(AF_INET,daemon_host,&a.sin_addr);
    struct timeval tv={3,0}; setsockopt(s,SOL_SOCKET,SO_RCVTIMEO,&tv,sizeof tv); setsockopt(s,SOL_SOCKET,SO_SNDTIMEO,&tv,sizeof tv);
    if(connect(s,(struct sockaddr*)&a,sizeof a)<0){close(s);return -1;}
    n=snprintf(req,sizeof req,"%s %s HTTP/1.0\r\nHost: %s\r\nX-Auth-Token: %s\r\nContent-Type: application/json\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n%s",method,path,daemon_host,daemon_token,bl,body?body:"");
    if(n<0||(size_t)n>=sizeof req){close(s);return -1;}
    if(write_all(s,req,(size_t)n)){close(s);return -1;}
    while(used+1<cap && (r=recv(s,response+used,cap-used-1,0))>0)used+=(size_t)r;
    close(s); if(!used)return -1; response[used]=0; *resp_len=used; return 0;
}
static void serve(int fd,const char *ip) {
    char req[HEAD_MAX+BODY_MAX+1]={0}, method[8]={0}, path[128]={0}, key[160]={0};
    char body[BODY_MAX+1]={0}, resp[HEAD_MAX+BODY_MAX+1]; size_t hl=0,bl=0,rl=0; int rc,role=0; char *p,*line;
    ip_state_t *st=ip_get(ip); time_t now=time(NULL);
    rc=read_request(fd,req,sizeof req,&hl,&bl);
    if(rc==-2){send_error(fd,413,"body_too_large","maximum body is 2048 bytes");return;}
    if(rc){send_error(fd,400,"bad_request","incomplete or malformed HTTP request");return;}
    if(st->locked_until>now){send_error(fd,429,"auth_lockout","temporarily locked after failed authentication");return;}
    if(sscanf(req,"%7s %127s",method,path)!=2){send_error(fd,400,"bad_request","invalid request line");return;}
    if(!strcmp(method,"GET")&&!strcmp(path,"/health")){
        const char *hb="HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: 32\r\nConnection: close\r\n\r\n{\"ok\":true,\"service\":\"ETH_CTRL\"}";
        (void)write_all(fd,hb,strlen(hb)); return;
    }
    p = strstr(req, "\r\n");
    if (p) p += 2;
    while (p && p < req + hl - 2) {
        line = strstr(p, "\r\n");
        if (!line || line == p) break;
        if (!strncasecmp(p, "X-API-Key:", 10)) {
            char *v = p + 10; while (*v == ' ' || *v == '\t') v++;
            size_t n = (size_t)(line - v);
            if (n < sizeof key) { memcpy(key, v, n); key[n] = 0; }
            break;
        }
        p = line + 2;
    }
    if(ct_equal(key,ro_key))role=1; else if(ct_equal(key,rw_key))role=2;
    else { if(st->window!=now){if(now-st->window>=60){st->window=now;st->bad=0;}} if(!st->window)st->window=now; if(++st->bad>=5)st->locked_until=now+60; send_error(fd,401,"unauthorized","valid X-API-Key required");return; }
    if(now-st->rate_sec>=1){st->rate_sec=now;st->rate_count=0;st->write_count=0;}
    if(++st->rate_count>20){send_error(fd,429,"rate_limited","maximum 20 requests per second");return;}
    const char *dm=NULL,*dp=NULL; int writing=0;
    if(!strcmp(method,"GET")&&!strcmp(path,"/api/state")){dm="GET";dp="/api/state";}
    else if(!strcmp(method,"GET")&&!strcmp(path,"/api/settings")){dm="GET";dp="/api/settings";}
    else if(!strcmp(method,"PUT")&&!strcmp(path,"/api/settings")){dm="PUT";dp="/api/settings";writing=1;}
    else if(!strcmp(method,"POST")&&!strcmp(path,"/api/command")){dm="POST";dp="/api/command";writing=1;}
    else if(!strcmp(method,"POST")&&!strcmp(path,"/api/ack")){dm="POST";dp="/api/ack";writing=1;}
    else {send_error(fd,404,"not_found","unsupported ETH_CTRL route");return;}
    if(writing && role!=2){send_error(fd,403,"forbidden","read-only key cannot write");return;}
    if(writing && ++st->write_count>5){send_error(fd,429,"write_rate_limited","maximum 5 writes per second");return;}
    if(bl && strstr(req+hl,"\"source\"")){send_error(fd,400,"source_forbidden","source is bound to the daemon token");return;}
    memcpy(body,req+hl,bl); body[bl]=0;
    if(daemon_proxy(dm,dp,body,bl,resp,sizeof resp,&rl)){send_error(fd,502,"daemon_unreachable","loopback daemon did not respond");return;}
    (void)write_all(fd,resp,rl);
}
int main(int argc,char **argv) {
    const char *cfg="/etc/poultryd/eth_ctrl.conf"; int s,opt; struct sockaddr_in a;
    while((opt=getopt(argc,argv,"c:h"))!=-1){if(opt=='c')cfg=optarg;else {fprintf(stderr,"usage: %s [-c config]\n",argv[0]);return 2;}}
    if(read_config(cfg)){fprintf(stderr,"eth_ctrl: invalid config or permissions; require mode 0600 and 32+ char keys\n");return 2;}
    s=socket(AF_INET,SOCK_STREAM,0); if(s<0){perror("socket");return 1;} int yes=1; setsockopt(s,SOL_SOCKET,SO_REUSEADDR,&yes,sizeof yes);
    memset(&a,0,sizeof a); a.sin_family=AF_INET; a.sin_port=htons((uint16_t)listen_port); inet_pton(AF_INET,bind_ip,&a.sin_addr);
    if(bind(s,(struct sockaddr*)&a,sizeof a)||listen(s,16)){perror("bind/listen");close(s);return 1;}
    signal(SIGINT,on_signal);signal(SIGTERM,on_signal);signal(SIGPIPE,SIG_IGN);
    fprintf(stderr,"eth_ctrl listening on %s:%d; daemon source is token-bound ETH_CTRL\n",bind_ip,listen_port);
    while(!stop_flag){struct sockaddr_in peer; socklen_t n=sizeof peer; int c=accept(s,(struct sockaddr*)&peer,&n); if(c<0){if(errno==EINTR)continue;break;} char ip[INET_ADDRSTRLEN]; inet_ntop(AF_INET,&peer.sin_addr,ip,sizeof ip); struct timeval tv={4,0};setsockopt(c,SOL_SOCKET,SO_RCVTIMEO,&tv,sizeof tv);serve(c,ip);close(c);}
    close(s); return 0;
}
