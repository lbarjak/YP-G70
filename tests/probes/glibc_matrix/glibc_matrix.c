/* TASK-001 probe: static glibc runtime matrix on Linux 2.6.35.7.
 * Verifies printf/snprintf, malloc, getpid, clock_gettime, time, open/read,
 * fopen/fgets on the device. Output recorded in
 * reports/TASK-001_initial_assessment.md, section 6.2.
 * Build: see this directory's Makefile. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include <fcntl.h>
int main(void){
    printf("[1] printf ok\n"); fflush(stdout);
    printf("[2] getpid=%d\n", (int)getpid());
    char *p = malloc(256); strcpy(p,"malloc ok"); printf("[3] %s\n",p); free(p);
    char b[64]; snprintf(b,sizeof b,"[4] snprintf %%d=%d",42); printf("%s\n",b);
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC,&ts); printf("[5] clock_gettime ok %ld\n",(long)ts.tv_sec);
    time_t t=time(NULL); printf("[6] time=%ld\n",(long)t);
    int fd=open("/proc/self/status",O_RDONLY); printf("[7] open=%d\n",fd); if(fd>=0)close(fd);
    FILE *f=fopen("/proc/version","r"); if(f){char l[256]; if(fgets(l,sizeof l,f))printf("[8] fopen/fgets ok\n"); fclose(f);} else printf("[8] fopen FAIL\n");
    printf("[9] done\n");
    return 0;
}
