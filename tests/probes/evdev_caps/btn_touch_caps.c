/* TASK-001 probe: checks whether the touchscreen advertises BTN_TOUCH.
 * Note the 96-byte EVIOCGBIT buffer: BTN_TOUCH is bit 330, so a 16-byte
 * buffer reads out of bounds and reports a false negative. */
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/input.h>
int main(void){
    int fd=open("/dev/input/event5",O_RDONLY);
    unsigned char kb[96]={0};
    if(ioctl(fd,EVIOCGBIT(EV_KEY,sizeof kb),kb)<0){printf("EVIOCGBIT(EV_KEY) failed\n");}
    printf("BTN_TOUCH(0x14a=330)=%d BTN_TOOL_FINGER(0x145=325)=%d\n",
      (int)((kb[330/8]>>(330%8))&1),(int)((kb[325/8]>>(325%8))&1));
    /* EV_SYN never queried; print EV_KEY spread */
    int any=0; for(int i=0;i<96;i++) if(kb[i]) any=1;
    printf("EV_KEY any bits: %s\n", any?"yes":"NO (device reports no key events)");
    close(fd); return 0;
}
