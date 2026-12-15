/* TASK-001 probe: reads the first pixels of a given visible row of
 * /dev/graphics/fb0 (read-only). Used to confirm framebuffer write/read
 * round-trips without any drawing. */
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/fb.h>
int main(int argc,char**argv){
    int fd=open("/dev/graphics/fb0",O_RDONLY);
    struct fb_var_screeninfo vi; memset(&vi,0,sizeof vi); ioctl(fd,FBIOGET_VSCREENINFO,&vi);
    printf("PAN yoffset=%u xoffset=%u yres=%u yres_virtual=%u\n",vi.yoffset,vi.xoffset,vi.yres,vi.yres_virtual);
    unsigned int buf[480]; int y0 = argc>1?atoi(argv[1]):0;
    lseek(fd,(off_t)y0*480*4,SEEK_SET);
    int n=read(fd,buf,sizeof buf);
    printf("read=%d row=%d:",n,y0);
    for(int i=0;i<8;i++) printf(" %08x",buf[i]);
    printf("\n");
    close(fd); return 0;
}
