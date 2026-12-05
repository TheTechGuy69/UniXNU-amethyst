// G7f-2d (PLAN-gpu-G7f.md sections 41-42, 50): host test of the client list (AmethystGpuG7d.h ag7f2d_clients, ag7f2d_grant, ag7f2d_forwarded).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "AmethystGpuG7d.h"
#define CHECK(x) do {if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);exit(1);}}while(0)
int main(void) {
    CHECK(ag7f2d_clients(0, 2) == 1 && ag7f2d_clients(1, 1) == 1 && ag7f2d_clients(1, 2) == 2 && ag7f2d_clients(1, 3) == 1 && ag7f2d_clients(1, 0) == 1);
    CHECK(!strcmp(ag7f2d_grant(1), "backboardd") && !strcmp(ag7f2d_grant(2), "backboardd,SpringBoard"));
    CHECK(ag7f2d_forwarded("backboardd", 1) && ag7f2d_forwarded("backboardd", 2));
    CHECK(!ag7f2d_forwarded("SpringBoard", 1) && ag7f2d_forwarded("SpringBoard", 2));
    const char *never[] = {"springboard", "SpringBoar", "SpringBoard2", "backboard", "backboardd ", "Preferences", "", "*"};
    for (unsigned i = 0; i < sizeof never / sizeof *never; ++i) CHECK(!ag7f2d_forwarded(never[i], 2) && !ag7f2d_forwarded(never[i], 1));
    CHECK(!ag7f2d_forwarded(0, 2));
    printf("PASS check-gpu-g7f2d: the client list (default backboardd; amethyst-gpu-clients=2 adds exactly SpringBoard; grant \"backboardd,SpringBoard\")\n");
    return 0;
}
