#define _POSIX_C_SOURCE 200809L
#include "panel_prefs.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

static int fail(int e){errno=e;return -1;}
static int close_error(int fd,int e){close(fd);return fail(e);}
static int private_dir(int fd){
    struct stat s;
    if(fstat(fd,&s)<0)return -1;
    if(!S_ISDIR(s.st_mode)||s.st_uid!=geteuid()||(s.st_mode&0777)!=0700)return fail(EACCES);
    return 0;
}
static int private_file(const struct stat *s){
    return S_ISREG(s->st_mode)&&s->st_uid==geteuid()&&s->st_nlink==1&&
           (s->st_mode&0777)==0600;
}
/* Returns 1 exact record bytes, 0 not present, -1 invalid/unsafe/IO.
 * O_NONBLOCK prevents waiting on a hostile FIFO before fstat. */
static int read_record(int dir,uint8_t buf[PANEL_PREFS_BYTES]){
    int fd=openat(dir,PANEL_PREFS_FILE,O_RDONLY|O_NONBLOCK|O_NOFOLLOW|O_CLOEXEC);
    if(fd<0)return errno==ENOENT?0:-1;
    struct stat s;
    if(fstat(fd,&s)<0)return close_error(fd,errno);
    if(!private_file(&s)||s.st_size!=PANEL_PREFS_BYTES)return close_error(fd,EBADMSG);
    size_t off=0;
    while(off<PANEL_PREFS_BYTES){
        ssize_t n=read(fd,buf+off,PANEL_PREFS_BYTES-off);
        if(n<0){if(errno==EINTR)continue;return close_error(fd,errno);}
        if(!n)return close_error(fd,EBADMSG);
        off+=(size_t)n;
    }
    uint8_t extra;ssize_t n;
    do{n=read(fd,&extra,1);}while(n<0&&errno==EINTR);
    if(n!=0)return close_error(fd,n<0?errno:EBADMSG);
    if(close(fd)<0)return -1;
    return 1;
}
int panel_prefs_store_open(PanelPrefsStore *st,PanelState *ui,const char *path){
    if(!st||!ui||!path||path[0]!='/'||path[strlen(path)-1]=='/')return fail(EINVAL);
    if(st->opened)return fail(EBUSY);
    ui->prefs_save_requested=0;
    int fd=open(path,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
    if(fd<0)goto bad;
    if(private_dir(fd)<0||flock(fd,LOCK_EX|LOCK_NB)<0){int e=errno;close(fd);errno=e;goto bad;}
    uint8_t bytes[PANEL_PREFS_BYTES];int found=read_record(fd,bytes);
    if(found<0){int e=errno;close(fd);errno=e;goto bad;}
    if(found&&panel_prefs_decode(ui,bytes,sizeof bytes)<0){close(fd);errno=EBADMSG;goto bad;}
    memset(st,0,sizeof *st);st->fd=fd;st->opened=1;
    if(found){memcpy(st->saved,bytes,sizeof bytes);st->have_saved=1;ui->prefs_status=PREFS_SAVED;}
    else {ui->prefs_dirty=1;ui->prefs_status=PREFS_PENDING;}
    return found;
bad:
    /* Do not replace unknown versions, corrupted or unsafe files. */
    ui->prefs_status=PREFS_ERROR;return -1;
}
static int current_matches(const PanelPrefsStore *st){
    uint8_t old[PANEL_PREFS_BYTES];int found=read_record(st->fd,old);
    if(found<0)return -1;
    if(found!=st->have_saved||(found&&memcmp(st->saved,old,sizeof old)))return fail(ESTALE);
    return 0;
}
static int clear_interrupted_temp(int dir){
    struct stat s;
    if(fstatat(dir,PANEL_PREFS_TEMP,&s,AT_SYMLINK_NOFOLLOW)<0)return errno==ENOENT?0:-1;
    /* Only a private regular single-link file in the exclusive data dir.
     * Never follow/replace an unexpected symlink/device/directory. */
    if(!private_file(&s))return fail(EACCES);
    return unlinkat(dir,PANEL_PREFS_TEMP,0);
}
static int durable_replace(PanelPrefsStore *st,const uint8_t bytes[PANEL_PREFS_BYTES]){
    if(clear_interrupted_temp(st->fd)<0)return -1;
    int fd=openat(st->fd,PANEL_PREFS_TEMP,O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0600);
    if(fd<0)return -1;
    int e=0;
    if(fchmod(fd,0600)<0)e=errno;
    size_t off=0;
    while(!e&&off<PANEL_PREFS_BYTES){
        ssize_t n=write(fd,bytes+off,PANEL_PREFS_BYTES-off);
        if(n<0){if(errno==EINTR)continue;e=errno;break;}
        if(!n){e=EIO;break;}off+=(size_t)n;
    }
    if(!e&&fsync(fd)<0)e=errno;
    if(close(fd)<0&&!e)e=errno;
    /* Check committed name again immediately before replacement. Directory
     * is private, lock held and all participating writers must respect it. */
    if(!e&&current_matches(st)<0)e=errno;
    if(!e&&renameat(st->fd,PANEL_PREFS_TEMP,st->fd,PANEL_PREFS_FILE)<0)e=errno;
    if(e){(void)unlinkat(st->fd,PANEL_PREFS_TEMP,0);return fail(e);}
    /* Rename succeeded: failure now means final durability is UNKNOWN.
     * Stop writes until reopen, rather than retrying from stale cached state. */
    if(fsync(st->fd)<0){st->uncertain=1;return -1;}
    memcpy(st->saved,bytes,PANEL_PREFS_BYTES);st->have_saved=1;return 0;
}
int panel_prefs_store_service(PanelPrefsStore *st,PanelState *ui){
    if(!st||!ui)return fail(EINVAL);
    if(!ui->prefs_save_requested)return 0;
    /* No saving inside DOWN, a PTT hold or an unfinished chat. Return to
     * caller, preserving pending request until the interaction is complete. */
    if(ui->pointer_down||ui->pressing||ui->chat_send_armed||ui->chat_phase==CHAT_BUSY)return 0;
    ui->prefs_save_requested=0;
    if(!st->opened||st->uncertain){errno=EIO;goto bad;}
    if(private_dir(st->fd)<0||current_matches(st)<0)goto bad;
    uint8_t bytes[PANEL_PREFS_BYTES];
    if(panel_prefs_encode(ui,bytes)<0){errno=EINVAL;goto bad;}
    if(!st->have_saved||memcmp(st->saved,bytes,sizeof bytes))
        if(durable_replace(st,bytes)<0)goto bad;
    ui->prefs_dirty=0;ui->prefs_status=PREFS_SAVED;return 1;
bad:
    ui->prefs_status=PREFS_ERROR;ui->prefs_dirty=1;return -1;
}
void panel_prefs_store_close(PanelPrefsStore *st){
    if(st&&st->opened){close(st->fd);memset(st,0,sizeof *st);}
}
