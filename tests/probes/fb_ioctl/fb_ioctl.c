/* TASK-001 probe: framebuffer geometry via FBIOGET_VSCREENINFO /
 * FBIOGET_FSCREENINFO plus FBIOPAN_DISPLAY acceptance. Read/write, no
 * pattern is written, so it leaves the panel untouched.
 * Output recorded in reports/TASK-001_initial_assessment.md, section 5.1. */
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/fb.h>
int main(void){
    int fd=open("/dev/graphics/fb0",O_RDWR);
    struct fb_var_screeninfo vi; memset(&vi,0,sizeof vi);
    ioctl(fd,FBIOGET_VSCREENINFO,&vi);
    printf("visible: %ux%u  virtual: %ux%u  bpp=%u\n",vi.xres,vi.yres,vi.xres_virtual,vi.yres_virtual,vi.bits_per_pixel);
    printf("offset: x=%u y=%u  red:%u/%u green:%u/%u blue:%u/%u transp:%u/%u\n",
      vi.xoffset,vi.yoffset,vi.red.offset,vi.red.length,vi.green.offset,vi.green.length,
      vi.blue.offset,vi.blue.length,vi.transp.offset,vi.transp.length);
    printf("activate=%u  height=%u width=%u  pixclock=%u\n",vi.activate,vi.height,vi.width,vi.pixclock);
    struct fb_fix_screeninfo fi; memset(&fi,0,sizeof fi);
    ioctl(fd,FBIOGET_FSCREENINFO,&fi);
    printf("fix: id=%s smem_start=0x%lx smem_len=%u type=%u visual=%u line=%u mmio=0x%lx\n",
      fi.id,(unsigned long)fi.smem_start,fi.smem_len,fi.type,fi.visual,fi.line_length,(unsigned long)fi.mmio_start);
    printf("accel=%u\n",fi.accel);
    int r=ioctl(fd,FBIOPAN_DISPLAY,&vi);
    printf("FBIOPAN_DISPLAY(yoffset=%u) -> %d\n",vi.yoffset,r);
    vi.yoffset=0; int r2=ioctl(fd,FBIOPAN_DISPLAY,&vi);
    printf("FBIOPAN_DISPLAY(restore 0) -> %d\n",r2);
    close(fd);
    return 0;
}
