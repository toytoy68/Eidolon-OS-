#define _POSIX_C_SOURCE 200809L
#include "panel_battery.h"
#include <errno.h>
#include <fcntl.h>
#include <linux/magic.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/vfs.h>
#include <unistd.h>

static int fail(int e){errno=e;return -1;}
static int close_error(int fd,int e){close(fd);return fail(e);}
static int checked_sysfs(int fd,int dir){
    struct stat s; struct statfs fs;
    if(fstat(fd,&s)<0||fstatfs(fd,&fs)<0)return -1;
    if((dir?!S_ISDIR(s.st_mode):!S_ISREG(s.st_mode))||
       (unsigned long)fs.f_type!=(unsigned long)SYSFS_MAGIC)return fail(ENODEV);
    return 0;
}
static int valid_device(const char *s){
    if(!s||!*s||strlen(s)>100||!strcmp(s,".")||!strcmp(s,".."))return 0;
    for(;*s;s++){
        char c=*s;
        if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||
             c=='_'||c=='-'||c=='.'||c==':'))return 0;
    }
    return 1;
}
/* Only constant, known attribute names reach here. 33-byte bound detects
 * oversized values; no dynamic memory and never opens attrs for writing. */
static int attr(int dir,const char *name,char buf[33]){
    int fd=openat(dir,name,O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
    if(fd<0)return -1;
    if(checked_sysfs(fd,0)<0)return close_error(fd,errno);
    size_t used=0;
    while(used<33){
        ssize_t n=read(fd,buf+used,33-used);
        if(n<0)return close_error(fd,errno);
        if(!n)break;
        used+=(size_t)n;
    }
    if(close(fd)<0)return -1;
    if(used==33)return fail(EOVERFLOW);
    return (int)used;
}
static int equals(const char *b,int n,const char *str){
    if(n>0&&b[n-1]=='\n')n--;
    return n>=0&&(size_t)n==strlen(str)&&!memcmp(b,str,(size_t)n);
}
int panel_battery_linux_read(const char *device,PanelLocalBattery *out){
    if(!out)return fail(EINVAL);
    *out=(PanelLocalBattery){-1,PANEL_CHARGE_UNKNOWN};
    if(!valid_device(device))return fail(EINVAL);
    char path[128],buf[33];
    int n=snprintf(path,sizeof path,"/sys/class/power_supply/%s",device);
    if(n<0||(size_t)n>=sizeof path)return fail(EINVAL);
    int dir=open(path,O_RDONLY|O_DIRECTORY|O_CLOEXEC);
    if(dir<0)return -1;
    if(checked_sysfs(dir,1)<0)return close_error(dir,errno);
    n=attr(dir,"type",buf);
    if(n<0)return close_error(dir,errno);
    if(!equals(buf,n,"Battery"))return close_error(dir,ENODEV);
    n=attr(dir,"present",buf);
    if(n<0&&errno!=ENOENT)return close_error(dir,errno);
    if(n>=0&&!equals(buf,n,"1"))return close_error(dir,ENODEV);
    n=attr(dir,"capacity",buf);
    if(n<0)return close_error(dir,errno);
    int percent=panel_battery_percent(buf,(size_t)n);
    if(percent<0)return close_error(dir,EINVAL);
    n=attr(dir,"status",buf);
    PanelChargeState charge=n<0?PANEL_CHARGE_UNKNOWN:panel_battery_charge(buf,(size_t)n);
    if(close(dir)<0)return -1;
    *out=(PanelLocalBattery){percent,charge};
    return 0;
}
