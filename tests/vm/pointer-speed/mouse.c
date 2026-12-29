// mouse.c - a mouse of its own that moves 100 counts to the right, slowly enough that acceleration stays out of it
#include <fcntl.h>
#include <linux/uinput.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
int main(void)
{
    int fd = open("/dev/uinput", O_WRONLY);
    struct uinput_setup s = { .id = { BUS_USB, 1, 1, 1 }, .name = "Test Mouse" };
    ioctl(fd, UI_SET_EVBIT, EV_KEY); ioctl(fd, UI_SET_KEYBIT, BTN_LEFT); ioctl(fd, UI_SET_EVBIT, EV_REL); ioctl(fd, UI_SET_RELBIT, REL_X); ioctl(fd, UI_SET_RELBIT, REL_Y);
    if (ioctl(fd, UI_DEV_SETUP, &s) || ioctl(fd, UI_DEV_CREATE)) return 1;
    sleep(2);
    for (int i = 0; i < 100; i++) {
        struct input_event e[2] = { { .type = EV_REL, .code = REL_X, .value = 1 }, { .type = EV_SYN } };
        write(fd, e, sizeof(e)); usleep(12000);
    }
    sleep(1);
    return 0;
}
