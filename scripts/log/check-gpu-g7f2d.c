// G7f-2d/2h (PLAN-gpu-G7f.md sections 41-42, 50-52): host test of the client list and the refused-opener table (AmethystGpuG7d.h).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "AmethystGpuG7d.h"
#define CHECK(x) do {if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);exit(1);}}while(0)
int main(void) {
    CHECK(ag7f2d_clients(0, 2) == 1 && ag7f2d_clients(0, 4) == 1 && ag7f2d_clients(1, 1) == 1 && ag7f2d_clients(1, 2) == 2 && ag7f2d_clients(1, 3) == 1);
    CHECK(ag7f2d_clients(1, 4) == 4 && ag7f2d_clients(1, 5) == 1 && ag7f2d_clients(1, 0) == 1);
    CHECK(!strcmp(ag7f2d_grant(1), "backboardd") && !strcmp(ag7f2d_grant(2), "backboardd,SpringBoard"));
    CHECK(!strcmp(ag7f2d_grant(4), "backboardd,SpringBoard,iconservicesagent,Preferences"));
    for (unsigned c = 1; c <= 4; c *= 2) CHECK(ag7f2d_forwarded("backboardd", c));
    CHECK(!ag7f2d_forwarded("SpringBoard", 1) && ag7f2d_forwarded("SpringBoard", 2) && ag7f2d_forwarded("SpringBoard", 4));
    // proc_selfname gives 16 characters: iconservicesagent arrives as iconservicesagen
    CHECK(ag7f2d_forwarded("iconservicesagen", 4) && !ag7f2d_forwarded("iconservicesagen", 2) && !ag7f2d_forwarded("iconservicesagen", 1));
    CHECK(ag7f2d_forwarded("Preferences", 4) && !ag7f2d_forwarded("Preferences", 2));
    const char *never[] = {"springboard", "SpringBoar", "SpringBoard2", "backboard", "backboardd ", "Preferences2", "Preference", "iconservicesage",
                           "iconservices", "Iconservicesagen", "", "*", "PreferencesX"};
    for (unsigned i = 0; i < sizeof never / sizeof *never; ++i)
        for (unsigned c = 1; c <= 4; c *= 2) CHECK(!ag7f2d_forwarded(never[i], c));
    CHECK(!ag7f2d_forwarded(0, 4));
    struct ag7f2h_refused r; memset(&r, 0, sizeof r);
    ag7f2h_note(&r, "MobileSafari"); ag7f2h_note(&r, "MobileSafari"); ag7f2h_note(&r, "lsd"); ag7f2h_note(&r, ""); ag7f2h_note(&r, 0);
    CHECK(!strcmp(r.name[0], "MobileSafari") && r.count[0] == 2 && !strcmp(r.name[1], "lsd") && r.count[1] == 1 && !strcmp(r.name[2], "?") && r.count[2] == 2);
    ag7f2h_note(&r, "abcdefghijklmnopqrstuvwxyz");
    CHECK(strlen(r.name[3]) == 16 && !strncmp(r.name[3], "abcdefghijklmnop", 16));
    const char *more[] = {"a", "b", "c", "d"};
    for (unsigned i = 0; i < 4; ++i) ag7f2h_note(&r, more[i]);
    CHECK(!strcmp(r.name[7], "d") && r.other == 0);
    ag7f2h_note(&r, "e"); ag7f2h_note(&r, "f"); ag7f2h_note(&r, "a");
    CHECK(r.other == 2 && r.count[4] == 2);
    // G7f-2i: 9 = every named process; the grant lists the system askers by their 16-character names
    CHECK(ag7f2d_clients(1, 9) == 9 && ag7f2d_clients(0, 9) == 1 && ag7f2d_clients(1, 8) == 1);
    CHECK(ag7f2d_forwarded("MobileSafari", 9) && ag7f2d_forwarded("Preferences", 9) && ag7f2d_forwarded("x", 9) && !ag7f2d_forwarded("", 9) && !ag7f2d_forwarded(0, 9));
    CHECK(!ag7f2d_forwarded("MobileSafari", 4));
    CHECK(!strcmp(ag7f2d_grant(9), "backboardd,SpringBoard,iconservicesagent,Preferences,Spotlight,mediaserverd,WidgetRenderer_D,CollectionsPoste,PhotosPosterProv"));
    CHECK(!strchr(ag7f2d_grant(9), '*'));
    {   // every grant entry is short (16 characters, or iconservicesagent at 17, which the zzw patch matches by its first 16)
        const char *g = ag7f2d_grant(9); unsigned len = 0;
        for (; *g; ++g) {if (*g == ',') {CHECK(len && len <= 17); len = 0;} else ++len;}
        CHECK(len && len <= 17);
    }
    struct ag7f2i_openers o; memset(&o, 0, sizeof o);
    ag7f2i_note(&o, "backboardd", 0); ag7f2i_note(&o, "backboardd", 1); ag7f2i_note(&o, "MobileSafari", 1); ag7f2i_note(&o, 0, 0);
    CHECK(!strcmp(o.name[0], "backboardd") && o.opens[0] == 2 && o.refused[0] == 1 && o.opens[1] == 1 && o.refused[1] == 1 && !strcmp(o.name[2], "?"));
    ag7f2i_note(&o, "abcdefghijklmnopqrstuvwxyz", 0);
    CHECK(strlen(o.name[3]) == 16);
    char nm[4] = "n00";
    for (unsigned i = 0; i < 12; ++i) {nm[1] = (char)('a' + i); ag7f2i_note(&o, nm, 0);}
    CHECK(o.name[15][0] && o.other == 0);
    ag7f2i_note(&o, "late", 1); ag7f2i_note(&o, "backboardd", 0);
    CHECK(o.other == 1 && o.opens[0] == 3);
    printf("PASS check-gpu-g7f2d: the client list (1: backboardd; 2: + SpringBoard; 4: + iconservicesagent by 16 characters, Preferences; grants as the "
           "zzw list) and the refused-opener table (8 names, counts, other); 9 = all (grant: the system askers, no wildcard), openers (16 names)\n");
    return 0;
}
