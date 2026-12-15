/* TASK-001 probe: evdev capabilities of the touchscreen.
 * Prints EVIOCGNAME, ABS bits, EVIOCGABS ranges and tests EVIOCGRAB.
 * Output recorded in reports/TASK-001_initial_assessment.md, section 5.2. */
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/input.h>
int main(void){
    int fd=open("/dev/input/event5",O_RDONLY|O_NONBLOCK);
    if(fd<0){printf("open FAIL errno=%d\n",errno);return 1;}
    char name[64]={0}; ioctl(fd,EVIOCGNAME(sizeof name),name);
    printf("device name=%s\n",name);
    unsigned char bits[8]={0}; ioctl(fd,EVIOCGBIT(EV_ABS,sizeof bits),bits);
    #define BIT(b) ((bits[(b)/8]>>((b)%8))&1)
    printf("EV_ABS bits: MT_X(0x35)=%d MT_Y(0x36)=%d TOUCH_MAJOR(0x30)=%d WIDTH_MAJOR(0x32)=%d PRESSURE(0x18)=%d\n",
      (int)BIT(0x35),(int)BIT(0x36),(int)BIT(0x30),(int)BIT(0x32),(int)BIT(0x18));
    struct input_absinfo ai; memset(&ai,0,sizeof ai);
    ioctl(fd,EVIOCGABS(0x35),&ai); printf("X abs: min=%d max=%d\n",ai.minimum,ai.maximum);
    memset(&ai,0,sizeof ai);
    ioctl(fd,EVIOCGABS(0x36),&ai); printf("Y abs: min=%d max=%d\n",ai.minimum,ai.maximum);
    int r=ioctl(fd,EVIOCGRAB,1);
    printf("EVIOCGRAB(1)=%d errno=%d\n",r,r?errno:0);
    int r2=ioctl(fd,EVIOCGRAB,0);
    printf("EVIOCGRAB(0)=%d errno=%d\n",r2,r2?errno:0);
    close(fd); return 0;
}
