// preloaded into the compositor by tests/vm/contain.sh: a client's protocol error is a crash then, in the middle of its request
#include <wayland-server.h>
#include <stdint.h>
void wl_resource_post_error(struct wl_resource *resource, uint32_t code, const char *message, ...) { *(volatile int *)8 = 0; }
