// notify_check still reports a post when the same process also has a dispatch registration, whose watcher runs
#include <notify.h>
#include <stdio.h>
#include <unistd.h>
#include <dispatch/dispatch.h>
int main(void)
{
    int polled, handled, posted = 0;
    __block int calls = 0;

    notify_register_dispatch("argon.test", &handled, dispatch_get_global_queue(0, 0), ^(int t) { (void)t; calls++; });
    notify_register_check("argon.test", &polled);
    notify_check(polled, &posted);
    usleep(200000);
    notify_post("argon.test");
    usleep(300000);
    notify_check(polled, &posted);
    int again = 1;
    notify_check(polled, &again);
    printf("handler %d, polled %d, polled again %d\n", calls, posted, again);
    return !(calls == 1 && posted == 1 && again == 0);
}
