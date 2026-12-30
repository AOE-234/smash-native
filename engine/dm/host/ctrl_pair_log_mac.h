// A bounded history beside last run.log. Only fixed event and family tokens,
// screen-relative times, sequence numbers and numeric results reach the file.
#pragma once
#import <Foundation/Foundation.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include "save_sync.h"
static void pair_append(NSString *root,NSData *line) {
    enum { limit=32768, keep=16384 };
    if(!root.length || !line.length || line.length>256)return;
    NSString *path=[root stringByAppendingPathComponent:@"controller pairing.log"];
    const char *file=path.fileSystemRepresentation;
    const int flags=O_RDWR|O_APPEND|O_NOFOLLOW|O_NONBLOCK|O_CLOEXEC;
    int fd=open(file,flags|O_CREAT|O_EXCL,0600);
    if(fd>=0) {
        if(ss_mark(fd)) { close(fd); return; }
    } else if(errno==EEXIST && ss_marked(file))fd=open(file,flags);
    if(fd<0)return;
    struct stat st,marked;
    if(!flock(fd,LOCK_EX|LOCK_NB) && !fstat(fd,&st) && S_ISREG(st.st_mode) &&
       st.st_nlink==1 && st.st_uid==getuid() && st.st_size<=limit &&
       ss_marked(file) && !lstat(file,&marked) && st.st_dev==marked.st_dev && st.st_ino==marked.st_ino) {
        // Never rotate an unrelated file with the same name.
        static const char header[]="Smash controller pairing\n";
        char prefix[sizeof(header)-1];
        if(st.st_size==0) {
            if(write(fd,header,sizeof prefix)!=sizeof prefix) { close(fd); return; }
        } else if(pread(fd,prefix,sizeof prefix,0)!=sizeof prefix || memcmp(prefix,header,sizeof prefix)) {
            close(fd); return;
        }
        BOOL ok=YES;
        if(st.st_size+(off_t)line.length>limit) {
            NSMutableData *tail=[NSMutableData dataWithLength:keep];
            ok=pread(fd,tail.mutableBytes,keep,st.st_size-keep)==keep;
            const char *end=ok?memchr(tail.bytes,'\n',keep):NULL;
            if(!end)ok=NO;
            if(ok) {
                size_t skip=end+1-(const char *)tail.bytes;
                ok=ftruncate(fd,sizeof prefix)==0 && write(fd,end+1,keep-skip)==(ssize_t)(keep-skip);
            }
        }
        if(ok)(void)write(fd,line.bytes,line.length);
    }
    close(fd);
}
static void pair_trace(NSString *line) {
    const char *path=getenv("DM_ROOT");
    if(!path || !*path)return;
    NSString *root=@(path);
    static dispatch_queue_t queue;
    static dispatch_once_t once;
    dispatch_once(&once,^{ queue=dispatch_queue_create("local.smash.controller-log",DISPATCH_QUEUE_SERIAL); });
    dispatch_async(queue,^{ pair_append(root,[line dataUsingEncoding:NSUTF8StringEncoding]); });
}
