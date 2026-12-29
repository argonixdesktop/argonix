// joins the simulated access point through the code Settings and the menu bar use
#include "pdwifi.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>
int main(int argc, char **argv)
{
    pdwifi_network n[16], now;
    int count = 0, seen = 0;

    setvbuf(stdout, NULL, _IOLBF, 0);
    pdwifi_set_interface("wlan1");
    for (int i = 0; i < 10 && !seen; i++, sleep(1)) {
        count = pdwifi_scan(n, 16);
        for (int k = 0; k < count; k++) seen |= strcmp(n[k].ssid, argv[1]) == 0;
    }
    printf("scan: %d networks, test network %s\n", count, seen ? "seen" : "missing");
    printf("join: %d\n", pdwifi_join(argv[1], argv[2], 1));
    memset(&now, 0, sizeof(now));
    int state = pdwifi_current(&now);
    printf("current: %d '%s'\n", state, now.ssid);
    return strcmp(now.ssid, argv[1]) != 0;
}
