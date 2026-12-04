#define _BSD_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <time.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <pthread.h>
#include "auto100.h"
#include "auto100_blob.h"
#include "auto100_slots.h"
#include "sha256.h"

extern int sceUserServiceGetForegroundUser(int *user_id);
extern void notify(const char *fmt, ...);

#define FLAG "/data/garlic/auto100.flag"
#define LOGF "/data/garlic/auto100.log"
#define HDR 0x170

static void alog(const char *m){ int f=open(LOGF,O_CREAT|O_WRONLY|O_APPEND,0644); if(f>=0){ write(f,m,strlen(m)); write(f,"\n",1); close(f);} }

static int request(int port, const char *method, const char *path, const void *body, size_t len, const char *ctype, char *out, size_t outlen)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0); if (fd < 0) return -1;
    struct sockaddr_in sa; memset(&sa,0,sizeof sa);
    sa.sin_family=AF_INET; sa.sin_port=htons((unsigned short)port); sa.sin_addr.s_addr=htonl(0x7f000001u);
    if (connect(fd,(struct sockaddr*)&sa,sizeof sa)!=0){ close(fd); return -1; }
    char h[512]; int n=snprintf(h,sizeof h,"%s %s HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\nContent-Length: %zu\r\nContent-Type: %s\r\n\r\n",method,path,len,ctype?ctype:"application/octet-stream");
    if (send(fd,h,(size_t)n,0)!=n){ close(fd); return -1; }
    const unsigned char *p=body; size_t off=0;
    while (off<len){ ssize_t w=send(fd,p+off,len-off,0); if(w<=0){close(fd);return -1;} off+=(size_t)w; }
    char buf[8192]; size_t got=0;
    for(;;){ ssize_t r=recv(fd,buf+got,sizeof buf-1-got,0); if(r<=0)break; got+=(size_t)r; if(got>=sizeof buf-1)break; }
    close(fd); buf[got]=0;
    if (out&&outlen){ strncpy(out,buf,outlen-1); out[outlen-1]=0; }
    int http_ok = strstr(buf," 200 ") != NULL;
    int err = strstr(buf,"\"error\"") != NULL;
    return (http_ok && !err) ? 0 : -1;
}

/* Jenkins one-at-a-time over SIGNED bytes, seed 0x4BF672ED (header checksum). */
static uint32_t jenkins(const uint8_t *p, size_t n){
    uint32_t h=0x4BF672EDu;
    for(size_t i=0;i<n;i++){ h+=(uint32_t)(int32_t)(int8_t)p[i]; h+=h<<10; h^=h>>6; }
    h+=h<<3; h^=h>>11; h+=h<<15; return h;
}
static void put32(uint8_t *p,uint32_t v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);p[2]=(uint8_t)(v>>16);p[3]=(uint8_t)(v>>24);}
static void put64(uint8_t *p,uint64_t v){for(int i=0;i<8;i++)p[i]=(uint8_t)(v>>(8*i));}


static uint32_t rd32(const uint8_t *p){return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);}
static void wr32(uint8_t *p,uint32_t v){p[0]=v;p[1]=v>>8;p[2]=v>>16;p[3]=v>>24;}
static int sfo_set_blocks(uint8_t *sfo, size_t size, uint64_t blocks)
{
    if (size < 20 || memcmp(sfo,"\0PSF",4)) return -1;
    uint32_t ko=rd32(sfo+8), dof=rd32(sfo+12), n=rd32(sfo+16);
    if (!n || n > (size-20)/16 || ko < 20 + n*16 || ko >= dof || dof > size) return -1;
    int sd=0, sy=0;
    for (uint32_t i=0;i<n;i++) {
        const uint8_t *e=sfo+20+i*16;
        uint16_t kr=(uint16_t)(e[0]|(e[1]<<8)), fmt=(uint16_t)(e[2]|(e[3]<<8));
        uint32_t len=rd32(e+4), cap=rd32(e+8), vr=rd32(e+12);
        if (kr >= dof-ko || vr > size-dof) continue;
        const char *key=(const char*)(sfo+ko+kr);
        uint8_t *val=sfo+dof+vr;
        if (!strcmp(key,"SAVEDATA_BLOCKS")) { if ((fmt==0x0404||fmt==0x0004)&&(len==4||len==8)&&cap>=len){ if(len==8){ wr32(val,(uint32_t)blocks); wr32(val+4,0);} else wr32(val,(uint32_t)blocks); sd=1; } }
        else if (!strcmp(key,"SYSTEM_BLOCKS")) { if ((fmt==0x0404||fmt==0x0004)&&(len==4||len==8)&&cap>=len){ if(len==8){ wr32(val,0); wr32(val+4,0);} else wr32(val,0); sy=1; } }
    }
    return (sd&&sy)?0:-1;
}
static int upload(int port, const char *name, const void *data, size_t len)
{
    char path[128]; snprintf(path, sizeof path, "/api/upload_file?name=%s", name);
    return request(port, "POST", path, data, len, NULL, NULL, 0);
}

static size_t chives_total(void)
{
    const char *json=(const char*)auto100_chives; size_t n=auto100_chives_len; char tmp[4096];
    if (n>=sizeof tmp) n=sizeof tmp-1; memcpy(tmp,json,n); tmp[n]=0;
    unsigned long long bs=0,bc=0; char *v;
    if ((v=strstr(tmp,"\"block_size_bytes\":"))) bs=strtoull(v+18,NULL,10);
    if ((v=strstr(tmp,"\"block_count\":"))) bc=strtoull(v+14,NULL,10);
    size_t t=(size_t)(bs*bc); if (t<2u<<20) t=2u<<20; return t;
}

static void *worker(void *arg)
{
    int port=(int)(long)arg;
    sleep(2);
    int uid=0;
    if (sceUserServiceGetForegroundUser(&uid)!=0 || uid<=0){ alog("no uid"); return NULL; }
    char *savesbuf=calloc(1,262144); if(!savesbuf){alog("oom");return NULL;}
    if (request(port,"GET","/api/saves",NULL,0,NULL,savesbuf,262144)!=0){ alog("saves query failed"); free(savesbuf); return NULL; }

    int slot=-1;
    for(int n=0;n<15;n++){ if(!slot_in_use(savesbuf,n)){ slot=n; break; } }
    free(savesbuf);
    if(slot<0){ alog("all slots full"); notify("auto100: all save slots full; free one and resend"); return NULL; }
    char msg[64]; snprintf(msg,sizeof msg,"using slot %04d",slot); alog(msg);
    notify("auto100: preparing 100%% save into slot %04d",slot);

    size_t ct_len=auto100_ct_len, asav_len=HDR+ct_len+32;
    uint8_t *asav=malloc(asav_len); if(!asav){alog("oom");return NULL;}
    memcpy(asav,auto100_hdr,HDR); memcpy(asav+HDR,auto100_ct,ct_len);
    char name[16]; snprintf(name,sizeof name,"SARC%04d",slot);
    memset(asav+0x128,0,0x28); memcpy(asav+0x128,name,strlen(name));
    put64(asav+0x20,(uint64_t)time(NULL)); put32(asav+0x15C,(uint32_t)slot);
    put32(asav+0x160,0); put32(asav+0x160,jenkins(asav,HDR));
    uint8_t d1[32],d2[32];
    sha256_state(auto100_inner,64,asav,HDR+ct_len,d1);
    sha256_state(auto100_outer,64,d1,32,d2);
    memcpy(asav+HDR+ct_len,d2,32);

    size_t total=chives_total();
    char path[192]; snprintf(path,sizeof path,"/api/create_pfs?size=%zu",total);
    uint64_t img_blocks=0;
    { char *rb=calloc(1,2048); if(!rb){alog("oom");return NULL;}
      /* Historical manager path: size-based GET create (no chives POST). */
      if(request(port,"GET",path,NULL,0,NULL,rb,2048)!=0){ alog("GET create_pfs failed"); alog(rb); free(rb); return NULL; }
      char *gb=strstr(rb,"\"blocks\":"); if(gb) img_blocks=strtoull(gb+9,NULL,10);
      { char *pb=strstr(rb,"\"profile\":"); if(pb) snprintf(msg,sizeof msg,"created blocks=%llu profile=%d",(unsigned long long)img_blocks,atoi(pb+10)); else snprintf(msg,sizeof msg,"created blocks=%llu",(unsigned long long)img_blocks); alog(msg); }
      alog(rb); free(rb); }
    alog("create_pfs ok");

    uint8_t sfo[auto100_sfo_len]; memcpy(sfo,auto100_sfo,auto100_sfo_len);
    char old_dir[24]="SAVEDATASARC0000", new_dir[24]; snprintf(new_dir,sizeof new_dir,"SAVEDATASARC%04d",slot);
    size_t odl=strlen(old_dir);
    for(size_t i=0;i+odl<=auto100_sfo_len;i++) if(!memcmp(sfo+i,old_dir,odl)) memcpy(sfo+i,new_dir,odl);

    if(upload(port,name,asav,asav_len)!=0){ alog("upload asav failed"); return NULL; }
    if(img_blocks && sfo_set_blocks(sfo,auto100_sfo_len,img_blocks)!=0){ alog("sfo block patch failed"); return NULL; }
    if(upload(port,"sce_sys/param.sfo",sfo,auto100_sfo_len)!=0){ alog("upload sfo failed"); return NULL; }
    if(upload(port,"sce_sys/keystone",auto100_keystone,auto100_keystone_len)!=0){ alog("upload keystone failed"); return NULL; }
    if(upload(port,"sce_sys/icon0.png",auto100_icon,auto100_icon_len)!=0){ alog("upload icon failed"); return NULL; }
    alog("uploads ok");

    char chk[4096]; memset(chk,0,sizeof chk);
    snprintf(path,sizeof path,"/api/import_check?uid=%x",(unsigned)uid);
    if(request(port,"GET",path,NULL,0,NULL,chk,sizeof chk)!=0){ alog("import_check failed"); return NULL; }
    alog(chk);
    if(strstr(chk,"\"exists\":true")){ alog("slot busy; refusing"); notify("auto100: slot busy, nothing installed"); return NULL; }
    snprintf(path,sizeof path,"/api/import_finish?uid=%x",(unsigned)uid);
    { char rb[2048]; memset(rb,0,sizeof rb);
      if(request(port,"GET",path,NULL,0,NULL,rb,sizeof rb)!=0){ alog("import_finish failed"); alog(rb); return NULL; }
      alog(rb); }
    snprintf(msg,sizeof msg,"installed 100%% save into slot %04d",slot); alog(msg);
    notify("auto100: installed 100%% save into slot %04d",slot);
    return NULL;
}

int auto100_requested(void)
{
#ifdef AUTO100_ALWAYS
    return 1;
#else
    return access(FLAG, F_OK) == 0;
#endif
}

int auto100_start(int port)
{
    alog("start called");
    pthread_t t; pthread_attr_t a; pthread_attr_init(&a);
    pthread_attr_setdetachstate(&a,PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&a, 1024*1024);
    int rc=pthread_create(&t,&a,worker,(void*)(long)port); pthread_attr_destroy(&a);
    { char m[48]; snprintf(m,sizeof m,"pthread_create rc=%d",rc); alog(m); }
    return rc;
}
