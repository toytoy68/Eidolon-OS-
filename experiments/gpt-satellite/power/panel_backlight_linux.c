#define _POSIX_C_SOURCE 200809L
#include "panel_backlight.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/vfs.h>
#include <unistd.h>
#include <linux/magic.h>

static int fail(int e){errno=e;return -1;}
static const char *attr(PanelBlAttr a){
    switch(a){
    case PANEL_BL_MAX:return "max_brightness";
    case PANEL_BL_BRIGHTNESS:return "brightness";
    case PANEL_BL_POWER:return "bl_power";
    case PANEL_BL_ACTUAL:return "actual_brightness";
    }return NULL;
}
static int checked_sysfs(int fd,int dir){
    struct stat s;struct statfs fs;
    if(fstat(fd,&s)<0||fstatfs(fd,&fs)<0)return -1;
    if((dir?!S_ISDIR(s.st_mode):!S_ISREG(s.st_mode))||
       (unsigned long)fs.f_type!=(unsigned long)SYSFS_MAGIC)return fail(ENODEV);
    return 0;
}
static int close_error(int fd,int e){close(fd);return fail(e);}
int panel_bl_open_device(const char *name) {
    if(!name||!*name||strlen(name)>100||!strcmp(name,".")||!strcmp(name,".."))return fail(EINVAL);
    for(const char *p=name;*p;p++){
        char c=*p;
        if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||
             c=='_'||c=='-'||c=='.'||c==':'))return fail(EINVAL);
    }
    char path[128];int n=snprintf(path,sizeof path,"/sys/class/backlight/%s",name);
    if(n<0||(size_t)n>=sizeof path)return fail(EINVAL);
    /* Kernel class entry is often a symlink into /sys/devices. Verify the
     * resolved directory is sysfs and anchor later opens to its descriptor. */
    int fd=open(path,O_RDONLY|O_DIRECTORY|O_CLOEXEC);
    if(fd<0)return -1;
    if(checked_sysfs(fd,1)<0)return close_error(fd,errno);
    return fd;
}
static int open_attr(int dir,PanelBlAttr a,int flags){
    const char *name=attr(a);if(!name)return fail(EINVAL);
    if(checked_sysfs(dir,1)<0)return -1;
    int fd=openat(dir,name,flags|O_CLOEXEC|O_NOFOLLOW);
    if(fd<0)return -1;
    if(checked_sysfs(fd,0)<0)return close_error(fd,errno);
    return fd;
}
static int read_attr(void *ctx,PanelBlAttr a,uint32_t *out){
    int fd=open_attr(*(int *)ctx,a,O_RDONLY);
    if(fd<0)return -1;
    char buf[33];size_t used=0;
    while(used<sizeof buf){
        ssize_t n=read(fd,buf+used,sizeof buf-used);
        if(n<0)return close_error(fd,errno);
        if(!n)break;
        used+=(size_t)n;
    }
    if(close(fd)<0)return -1;
    return panel_bl_parse(buf,used,out);
}
static int write_attr(void *ctx,PanelBlAttr a,uint32_t v){
    if(a!=PANEL_BL_BRIGHTNESS&&a!=PANEL_BL_POWER)return fail(EACCES);
    if(a==PANEL_BL_POWER&&v!=0&&v!=4)return fail(EINVAL);
    int fd=open_attr(*(int *)ctx,a,O_WRONLY);
    if(fd<0)return -1;
    char buf[24];int n=snprintf(buf,sizeof buf,"%lu\n",(unsigned long)v);
    if(n<=0||(size_t)n>=sizeof buf)return close_error(fd,EINVAL);
    /* sysfs attribute store is ONE write. No retry or partial-write loop. */
    ssize_t written=write(fd,buf,(size_t)n);
    if(written<0)return close_error(fd,errno);
    if(written!=n)return close_error(fd,EIO);
    return close(fd);
}
const PanelBlOps panel_bl_linux_ops={read_attr,write_attr};
