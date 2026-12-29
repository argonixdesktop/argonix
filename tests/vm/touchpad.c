// a touchpad of 100 by 66 mm. For each file /out/swipe that appears, two fingers go 45 mm to the right. Runs as root
#include <fcntl.h>
#include <linux/uinput.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

static int fd;

static void put(int type, int code, int value)
{
	struct input_event e = { .type = type, .code = code, .value = value };
	if (write(fd, &e, sizeof(e)) != sizeof(e))
		perror("touchpad");
}

static void axis(int code, int max, int resolution)
{
	struct uinput_abs_setup a = { .code = code, .absinfo = { .maximum = max, .resolution = resolution } };
	ioctl(fd, UI_SET_ABSBIT, code);
	ioctl(fd, UI_ABS_SETUP, &a);
}

static void fingers(int x)
{
	for (int f = 0; f < 2; f++) {
		put(EV_ABS, ABS_MT_SLOT, f);
		put(EV_ABS, ABS_MT_POSITION_X, x + f * 250);
		put(EV_ABS, ABS_MT_POSITION_Y, 400);
	}
	put(EV_ABS, ABS_X, x);
	put(EV_ABS, ABS_Y, 400);
	put(EV_SYN, SYN_REPORT, 0);
	usleep(12000);
}

int main(void)
{
	struct uinput_setup s = { .id = { .bustype = BUS_I2C, .vendor = 0x1234, .product = 0x5678 }, .name = "Argon test touchpad" };
	int keys[] = { BTN_LEFT, BTN_TOUCH, BTN_TOOL_FINGER, BTN_TOOL_DOUBLETAP };

	if ((fd = open("/dev/uinput", O_RDWR)) < 0)
		return perror("/dev/uinput"), 1;
	ioctl(fd, UI_SET_EVBIT, EV_KEY);
	ioctl(fd, UI_SET_EVBIT, EV_ABS);
	for (int i = 0; i < 4; i++)
		ioctl(fd, UI_SET_KEYBIT, keys[i]);
	ioctl(fd, UI_SET_PROPBIT, INPUT_PROP_POINTER);
	ioctl(fd, UI_SET_PROPBIT, INPUT_PROP_BUTTONPAD);
	axis(ABS_X, 1200, 12); axis(ABS_Y, 800, 12);
	axis(ABS_MT_POSITION_X, 1200, 12); axis(ABS_MT_POSITION_Y, 800, 12);
	axis(ABS_MT_SLOT, 1, 0); axis(ABS_MT_TRACKING_ID, 65535, 0);
	if (ioctl(fd, UI_DEV_SETUP, &s) < 0 || ioctl(fd, UI_DEV_CREATE) < 0)
		return perror("uinput"), 1;
	for (int id = 1;; usleep(50000)) {
		if (unlink("/out/swipe") != 0)
			continue;
		for (int f = 0; f < 2; f++) {
			put(EV_ABS, ABS_MT_SLOT, f);
			put(EV_ABS, ABS_MT_TRACKING_ID, id++);
		}
		put(EV_KEY, BTN_TOUCH, 1);
		put(EV_KEY, BTN_TOOL_DOUBLETAP, 1);
		for (int x = 250; x <= 790; x += 18)
			fingers(x);
		for (int f = 0; f < 2; f++) {
			put(EV_ABS, ABS_MT_SLOT, f);
			put(EV_ABS, ABS_MT_TRACKING_ID, -1);
		}
		put(EV_KEY, BTN_TOUCH, 0);
		put(EV_KEY, BTN_TOOL_DOUBLETAP, 0);
		put(EV_SYN, SYN_REPORT, 0);
	}
}
