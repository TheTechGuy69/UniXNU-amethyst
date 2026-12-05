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
    CHECK(ag7f2d_clients(1, 9) == 9 && ag7f2d_clients(0, 9) == 1 && ag7f2d_clients(1, 7) == 1);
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
    // G7f-2j: 8 = all but WidgetRenderer_Default (its process name: WidgetRenderer_D); its grant drops the renderer
    CHECK(ag7f2d_clients(1, 8) == 8 && ag7f2d_clients(0, 8) == 1 && ag7f2d_clients(1, 7) == 1);
    CHECK(ag7f2d_forwarded("MobileSafari", 8) && ag7f2d_forwarded("backboardd", 8) && ag7f2d_forwarded("SpringBoard", 8) && ag7f2d_forwarded("Preferences", 8));
    CHECK(!ag7f2d_forwarded("WidgetRenderer_D", 8) && ag7f2d_forwarded("WidgetRenderer_D", 9) && ag7f2d_forwarded("WidgetRenderer", 8));
    CHECK(!ag7f2d_forwarded("", 8) && !ag7f2d_forwarded(0, 8));
    CHECK(!strcmp(ag7f2d_grant(8), "backboardd,SpringBoard,iconservicesagent,Preferences,Spotlight,mediaserverd,CollectionsPoste,PhotosPosterProv"));
    // G7f-2j: the exit watch
    struct ag7f2j_watch w; memset(&w, 0, sizeof w);
    CHECK(ag7f2j_note_open(&w, "backboardd", 51) == 0 && ag7f2j_note_open(&w, "SpringBoard", 60) == 1 && ag7f2j_note_open(&w, "MobileSafari", 70) == -1);
    CHECK(ag7f2j_note_open(&w, "backboardd", 51) == 0 && w.seen[0] == 1 && w.exits[0] == 0);       // a second open of the same process: nothing new
    CHECK(ag7f2j_note_open(&w, "backboardd", 0) == -1 && ag7f2j_note_open(&w, 0, 5) == -1);
    CHECK(!ag7f2j_check(&w, 0, "backboardd") && w.pid[0] == 51);                                     // still alive
    CHECK(ag7f2j_check(&w, 0, "") && w.pid[0] == 0 && w.last_gone[0] == 51 && w.exits[0] == 1);      // gone
    CHECK(!ag7f2j_check(&w, 0, ""));                                                                  // nothing watched now
    CHECK(ag7f2j_check(&w, 1, "MobileSafari") && w.last_gone[1] == 60 && w.exits[1] == 1);           // pid reused by another process
    ag7f2j_note_open(&w, "backboardd", 239);
    CHECK(w.pid[0] == 239 && w.exits[0] == 1 && w.replaced[0] == 0);
    ag7f2j_note_open(&w, "backboardd", 300);                                                          // respawned before the probe looked
    CHECK(w.pid[0] == 300 && w.last_gone[0] == 239 && w.exits[0] == 2 && w.replaced[0] == 1 && w.seen[0] == 3);
    CHECK(!ag7f2j_check(&w, 2, "") && !ag7f2j_check(&w, 0, "backboardd"));
    printf("PASS check-gpu-g7f2d: the client list (1: backboardd; 2: + SpringBoard; 4: + iconservicesagent by 16 characters, Preferences; grants as the "
           "zzw list) and the refused-opener table (8 names, counts, other); 9 = all (grant: the system askers, no wildcard), openers (16 names); 8 = all but WidgetRenderer; the exit watch\n");
    return 0;
}
