# ERROR CODES

The only source. New error = next free number, always counting up. Never reuse, renumber or change a meaning; dead codes stay as `retired`.
`python3 scripts/errorcodes.py check` runs before every image build; boot tables come from `errorcodes.py table <codes>`.

- Ranges: -8xx GPU, screen, GR. -16xx 16 KB pages. -17xx battery. -18xx saving. -19xx page flips.
- **Next free: -899** (GPU, screen, GR).
- Kinds: failure, not judged, warning, planned (number taken, in no image yet), reserved (planned once, never used), retired.
- First cause wins; a follow-up is shown after it: `-861 (then -804)`.
- Old logs keep their old meaning: up to and including gr1b, and in images built from gr1b without a GR change (hb1, w6-fast), -851, -858
  and -863 mean "see step".

## GPU, screen, GR (-8xx)

| code | name | stage | step | meaning | what to do | kind | first image |
|---|---|---|---|---|---|---|---|
| -801 | no gpu frame | G8a | - | No GPU frame finished by 180 s | Finish the run, restart, pull the log | failure | g8a boot 1 |
| -802 | presenter off | G8a | - | Presenter off: after 3 failures the CPU copies the frames. Not a GPU fault (that is -804) | Finish the run, restart, pull the log | failure | g8a boot 1 |
| -803 | frame lost | G8a | - | A frame neither finished nor expired in 1000 ms (since g8a boot 4 also: expired and never finished) | Finish the run, restart, pull the log | failure | g8a boot 1 |
| -804 | gpu fault | G8a | - | The GPU touched memory it may not (SMMU fault) | Finish the run, restart, pull the log | failure | g8a boot 1 |
| -805 | stuck job | G8a | - | GPU work outstanding and nothing finished for 10 s | Finish the run, restart, pull the log | failure | g8a boot 1 |
| -806 | slow frames | G8a | - | Slowest 5 % of frames took over 100 ms in a 60 s window | Finish the run, restart, pull the log | failure | g8a boot 1 |
| -807 | coverage | G8a | - | By 600 s: fewer than 300 frames, or over 2 % copied by the CPU | Finish the run, restart, pull the log. Few frames = the phone was idle: use it more | failure | g8a boot 1 |
| -808 | any failure | G8a | - | At least one presenter failure by 600 s, presenter still on | Finish the run, restart, pull the log | failure | g8a boot 4 |
| -809 | fake finish | GR | - | GPU work was answered without the GPU, and no reset asked for it | Finish the run, restart, pull the log | failure | w5c-gr1a2 |
| -810 | device lost | G8b | - | A process reported DeviceLost | Finish the run, restart, pull the log. Say which app closed | failure | g8b3 |
| -811 | respring | G8b | - | Planned: a respring | - | reserved | never used |
| -812 | not smooth | G8b | - | 5 % or more of the 60 Hz periods skipped by 600 s (own line, never fails the stage) | Nothing | warning | g8b3 |
| -813 | planned | G8b | - | Planned: frame backlog over 1 | - | reserved | never used |
| -814 | planned | G8b | - | Planned: GPU fault or CPU-fallback crash | - | reserved | never used |
| -815 | planned | G8b | - | Planned: frame interval outside 15.7-17.7 ms | - | reserved | never used |
| -816 | ui frozen | G8b | - | No new frame and no GPU work for 20 s while the screen was pressed | Note what was on the screen, then finish the run and pull the log | failure | g8b2 |
| -820 | vsync binding | G8c | - | Builder: the display code is not the expected one. No image is made | Nothing to boot | failure | build only |
| -821 | vsync rate | G8c | - | Vsync outside 59-61 per second over 60 s | Finish the run, restart, pull the log | failure | g8c |
| -822 | vsync no client | G8c | - | Vsync sent with nobody registered | Finish the run, restart, pull the log | failure | g8c |
| -823 | vsync unused | G8c | - | Nobody registered for vsync by 300 s | Finish the run, restart, pull the log | failure | g8c |
| -824 | swipe not smooth | G8c | - | Swipe window: usual frame interval outside 15.75-17.75 ms, or 5 % or more skipped | Finish the run, restart, pull the log | failure | g8c |
| -825 | no swipe window | G8c | - | No Volume Up press, or fewer than 30 frames in the window | Do the swipe test next time | not judged | g8c |
| -830 | planned | G8e | - | Planned for 120 Hz | - | reserved | never used |
| -831 | planned | G8e | - | Planned for 120 Hz | - | reserved | never used |
| -832 | planned | G8e | - | Planned for 120 Hz | - | reserved | never used |
| -833 | planned | G8e | - | Planned for 120 Hz | - | reserved | never used |
| -834 | planned | G8e | - | Planned for 120 Hz | - | reserved | never used |
| -840 | bystander error | GR | after | Another app got a real GPU error while the hang was recovered | Finish the run, restart, pull the log | failure | w5c-gr1b |
| -841 | no hang | GR | inject | The injected job did not hang, or could not be armed | Finish the run, restart, pull the log | not judged | w5c-gr1b |
| -842 | bus not halted | GR | halt | The hung GPU's bus did not stop; nothing was powered off | GPU has stopped. Wait up to 22 s for the restart (else Volume Up + Power), pull the log | failure | w5c-gr1b |
| -843 | real hang first | GR | inject | A real hang came before the injection and was recovered; injection skipped | Good evidence: pull the log | not judged | w5c-gr1b |
| -844 | bystander lost | GR | after | An innocent app lost its GPU, or backboardd / SpringBoard exited | Finish the run, restart, pull the log | failure | w5c-gr1b |
| -845 | presenter off in GR | GR | any | The presenter switched itself off during the GR test | Finish the run, restart, pull the log | failure | w5c-gr1b |
| -846 | no webkit work | GR | inject | WebKit had no GPU work for 120 s; nothing injected | Open Safari next time | not judged | w5c-gr1b |
| -847 | wrong one blamed | GR | recover | The wrong process was blamed for the hang | Finish the run, restart, pull the log | failure | w5c-gr1b |
| -848 | no frame to judge | GR | 14 | No new iOS frame was sent in 60 s | Tap the screen when asked next time | not judged | w5c-gr1b |
| -849 | fourth hang | GR | any | A fourth hang in one boot; the driver gives up | GPU has stopped. Wait up to 22 s for the restart (else Volume Up + Power), pull the log | failure | w5c-gr1b |
| -850 | gpu not idle | GR | 1 | The GPU was not idle in 500 ms; nothing was touched | Finish the run, restart, pull the log | not judged | w5c-gr1a |
| -851 | two causes | GR | 2 or 3 | Two causes, see step: 2 = -868, 3 = -869 | GPU has stopped. Wait up to 22 s for the restart (else Volume Up + Power), pull the log | retired | w5c-gr1a |
| -852 | cx not off | GR | 4 | GPU main power did not switch off | GPU has stopped. Wait up to 22 s for the restart (else Volume Up + Power), pull the log | failure | w5c-gr1a |
| -853 | cx not on | GR | 5 | GPU main power did not come back | GPU has stopped. Wait up to 22 s for the restart (else Volume Up + Power), pull the log | failure | w5c-gr1a |
| -854 | smmu | GR | 6 | The GPU memory unit could not be set up again | GPU has stopped. Wait up to 22 s for the restart (else Volume Up + Power), pull the log | failure | w5c-gr1a |
| -855 | gmu start | GR | 7 | The GPU power controller did not start again | GPU has stopped. Wait up to 22 s for the restart (else Volume Up + Power), pull the log | failure | w5c-gr1a |
| -856 | gpu context | GR | 8 | The GPU's memory context could not be set up again | GPU has stopped. Wait up to 22 s for the restart (else Volume Up + Power), pull the log | failure | w5c-gr1a |
| -857 | hw init | GR | 9 | The GPU's basic setup failed | GPU has stopped. Wait up to 22 s for the restart (else Volume Up + Power), pull the log | failure | w5c-gr1a |
| -858 | two causes | GR | 10 or 12 | Two causes, see step: 10 = -870, 12 = -871 | GPU has stopped. Wait up to 22 s for the restart (else Volume Up + Power), pull the log | retired | w5c-gr1a |
| -859 | secure mode | GR | 11 | The GPU could not leave secure mode after the reset | GPU has stopped. Wait up to 22 s for the restart (else Volume Up + Power), pull the log | failure | w5c-gr1a |
| -860 | table | GR | 13 | The driver could not install its memory table after the reset | GPU has stopped. Wait up to 22 s for the restart (else Volume Up + Power), pull the log | failure | w5c-gr1a |
| -861 | frame not done | GR | 14 | A new iOS frame was sent and did not finish in 2 s (gr1a, gr1a2: also when no frame was sent) | GPU has stopped. Wait up to 22 s for the restart (else Volume Up + Power), pull the log | failure | w5c-gr1a |
| -862 | reset too slow | GR | total | The reset worked but took over 2 s | Finish the run, restart, pull the log | failure | w5c-gr1a |
| -863 | two causes | GR | 15 | Two causes, see the row: GPU service closed = -872, new presenter failure = -873 | Finish the run, restart, pull the log | retired | w5c-gr1a |
| -864 | cx came back | GR | 4 | GPU main power came back by itself while held off | GPU has stopped. Wait up to 22 s for the restart (else Volume Up + Power), pull the log | failure | w5c-gr1a2 |
| -865 | old values kept | GR | 5 | GPU registers kept old values, so power was never really off | GPU has stopped. Wait up to 22 s for the restart (else Volume Up + Power), pull the log | failure | w5c-gr1a2 |
| -866 | rsc asleep | GR | 7 | The GPU power sequencer did not wake | GPU has stopped. Wait up to 22 s for the restart (else Volume Up + Power), pull the log | failure | w5c-gr1a2 |
| -867 | own job failed | GR | 13 | Our own small GPU job failed after the reset | GPU has stopped. Wait up to 22 s for the restart (else Volume Up + Power), pull the log | failure | w5c-gr1b |
| -868 | release | GR | 2 | The GPU power request could not be withdrawn (was -851) | GPU has stopped. Wait up to 22 s for the restart (else Volume Up + Power), pull the log | planned | a later GR image (not gr2) |
| -869 | slumber | GR | 3 | The GPU power controller did not go to sleep (was -851) | GPU has stopped. Wait up to 22 s for the restart (else Volume Up + Power), pull the log | planned | a later GR image (not gr2) |
| -870 | cp start | GR | 10 | The GPU command processor did not start (was -858) | GPU has stopped. Wait up to 22 s for the restart (else Volume Up + Power), pull the log | planned | a later GR image (not gr2) |
| -871 | gmem protect | GR | 12 | GPU on-chip memory protection could not be set (was -858) | GPU has stopped. Wait up to 22 s for the restart (else Volume Up + Power), pull the log | planned | a later GR image (not gr2) |
| -872 | service closed | GR | any | The GPU service closed during the test: heat or a fault (was -863) | Finish the run, restart, pull the log | planned | a later GR image (not gr2) |
| -873 | late presenter fail | GR | 15 | A new presenter failure in the 120 s after the reset (was -863) | Finish the run, restart, pull the log | planned | a later GR image (not gr2) |
| -874 | capture missing | GR | - | A hang was recovered but the capture of the stuck job was not made | Finish the run, restart, pull the log | failure | gr2 |
| -875 | capture registers | GR | - | The one look at a healthy running job (t=780 s) was not inside its buffers: the capture reads the wrong registers | Finish the run, restart, pull the log. Do not trust the place in a capture | failure | gr2 |
| -876 | pipe choice left | GR | - | The capture could not put the register pipe choice back to its old value | Restart, pull the log. Next boot without the capture switch | failure | gr2 |
| -877 | copied twice | G8 | - | f0 switch on and the display still took a frame again while the GPU copied it | Finish the run, restart, pull the log | failure | gr2 |
| -878 | slow, not hung | GR | - | The new hang rule (log only) called a job hung that then finished by itself | Finish the run, restart, pull the log. The new rule must not be switched on as it is | warning | gr2 |
| -879 | job count | GR | - | Jobs sent are not finished + killed + running | Finish the run, restart, pull the log | failure | gr2 |
| -880 | capture | GR | - | A buffer of the hung job was mapped but could not be read: the capture's own fault, not the job's | Finish the run, restart, pull the log | failure | gr2b |
| -881 | early frame | G8 | - | sp1 switch on and a frame's GPU copy ended before the drawing it shows: the screen could show a half-drawn frame. The display stops sending frames early by itself | Finish the run, restart, pull the log | failure | sp1 |
| -884 | lost mapping | GPU | - | gr2f switch on and the GPU driver's list of mappings did not hold a buffer it was asked to free. Refused before the page tables changed, no memory given back; that app loses its GPU | Finish the run, restart, pull the log | failure | gr2f |
| -885 | fault record | GPU | - | gr2f-log switch on, a GPU fault came (-804), and its record is not complete: the row names what is missing. The fault itself is still -804 | Restart, pull the log: the steps before the gap are kept | failure | gr2f-log |
| -886 | no frame | G9 | - | NativeMetal: no finished frame 90 s after backboardd opened the GPU, back to Turnip (up to g9a-color 30 s: a false alarm there); the row "last step" says how far it got | Finish the run, restart, pull the log | failure | g9a |
| -887 | restarts | G9 | - | NativeMetal: backboardd or SpringBoard ended twice within 120 s, back to Turnip | Finish the run, restart, pull the log | failure | g9a |
| -888 | fault or hangs | G9 | - | NativeMetal: a GPU memory fault or three different stuck jobs, back to Turnip (after a fault the GPU stays closed until the next start) | Finish the run, restart, pull the log | failure | g9a |
| -889 | not loaded | G9 | - | NativeMetal: backboardd was told its name but never opened the GPU within 60 s, back to Turnip | Finish the run, restart, pull the log | failure | g9a |
| -890 | refused | G9 | - | NativeMetal refused a pipeline; the row says which number it did not know. The process that asked mostly ends right after it; if that happens twice, -887 follows | Finish the run, restart, pull the log | failure | g9a-color |
| -891 | picture held | G9 | - | The presenter is off (three late or failed frames in this start): the screen keeps one still picture until the restart, on purpose, so that nothing can flicker. Sound, power and volume go on | Hold the power button until the phone restarts, pull the log | failure | g9a-nm-fix-1 |
| -892 | wait ended wrongly | G9 | - | A GPU wait said "time up" before its caller's time, or its clock stood still; the row [nmw] counts them. NativeMetal may take that for a broken GPU | Finish the run, restart, pull the log | failure | g9a-nm-fix-1 |
| -893 | no video draw seen | G9 | - | Rows about video colours are on (bit 43), and until T=120 no video was drawn from two planes, or the plugin never told | Finish the run, restart, pull the log | not judged | g9a-nm-fix-2 |
| -894 | no aligned copy | G9 | - | Fix A is on (bit 44), and until T=120 no draw read an aligned copy of the 12 numbers, or a copy failed: the boot says nothing about A | Finish the run, restart, pull the log | not judged | g9a-nm-fix-3 |
| -895 | no fresh buffer | G9 | - | Fix B is on (bit 45), and until T=120 no draw read a buffer of its own, or making one failed: the boot says nothing about B | Finish the run, restart, pull the log | not judged | g9a-nm-fix-4 |
| -896 | no built-in numbers | G9 | - | Proof C is on (bit 46), and until T=120 no shader was built with BT.709's own numbers, or one could not be: the boot proves nothing | Finish the run, restart, pull the log | not judged | g9a-nm-fix-5 |
| -897 | no maker seen | G9 | - | Rows about who made the pictures are on (bit 49), and until T=120 backboardd took no large or video picture whose maker we saw: made inside the kernel, or none came | Finish the run, restart, pull the log | not judged | g9a-nm-fix-2 |
| -898 | no RGB copy | G9 | - | Fix D is on (bit 48), and until T=120 no video surface was turned into an RGB copy, or one could not be (the row says why: shader, memory, limit, GPU): that picture is drawn raw, with wrong colours, as before | Finish the run, restart, pull the log | not judged | g9a-nm-fix-6 |

## Planned on other branches

| code | name | stage | step | meaning | what to do | kind | first image |
|---|---|---|---|---|---|---|---|
| -882 | planned | log1 | - | The start of the log could not be kept | - | planned | none (log1-sp2-ask) |
| -883 | planned | sp2 | - | Safari's GPU process was still refused a question about itself | - | planned | none (log1-sp2-ask) |
| -1601 | planned | 16 KB | - | A CPU has no 16 KB pages | - | planned | none (plan-16k) |
| -1610 | planned | 16 KB | - | Pass marker: planned stop reached | - | planned | none (plan-16k) |
| -1611 | planned | 16 KB | - | Page setup is not 16 KB | - | planned | none (plan-16k) |
| -1612 | planned | 16 KB | - | Boot log write failed | - | planned | none (plan-16k) |
| -1620 | planned | 16 KB | - | No SpringBoard by 300 s | - | planned | none (plan-16k) |
| -1621 | planned | 16 KB | - | A program signed for 4 KB was refused | - | planned | none (plan-16k) |
| -1622 | planned | 16 KB | - | Kernel panic | - | planned | none (plan-16k) |
| -1630 | planned | 16 KB | - | GPU driver refused the page size | - | planned | none (plan-16k) |
| -1631 | planned | 16 KB | - | GPU memory fault | - | planned | none (plan-16k) |
| -1632 | planned | 16 KB | - | DeviceLost | - | planned | none (plan-16k) |
| -1633 | planned | 16 KB | - | Respring | - | planned | none (plan-16k) |
| -1640 | planned | 16 KB | - | Fails only on 16 KB | - | planned | none (plan-16k) |
| -1650 | planned | 16 KB | - | Page-hash table does not match; eager read used | - | planned | none (plan-16k) |
| -1651 | planned | 16 KB | - | Damaged page found (expected in the test) | - | planned | none (plan-16k) |
| -1701 | planned | battery | - | ADSP firmware not found | - | planned | none (plan-persist-battery) |
| -1702 | planned | battery | - | Memory window overlaps ours | - | planned | none (plan-persist-battery) |
| -1710 | planned | battery | - | ADSP not ready in 5 s | - | planned | none (plan-persist-battery) |
| -1711 | planned | battery | - | Battery channel never opened | - | planned | none (plan-persist-battery) |
| -1712 | planned | battery | - | A reading outside its sane range | - | planned | none (plan-persist-battery) |
| -1713 | planned | battery | - | Wi-Fi got worse | - | planned | none (plan-persist-battery) |
| -1720 | planned | battery | - | No level in iOS after 120 s | - | planned | none (plan-persist-battery) |
| -1721 | planned | battery | - | Charging bolt wrong | - | planned | none (plan-persist-battery) |
| -1730 | planned | battery | - | No shutdown 60 s after the trigger | - | planned | none (plan-persist-battery) |
| -1731 | planned | battery | - | Hard off instead of a clean one | - | planned | none (plan-persist-battery) |
| -1732 | planned | battery | - | Too hot or unknown while plugged in: shutdown | - | planned | none (plan-persist-battery) |
| -1801 | planned | saving | - | Partition table is not the expected one: never write | - | planned | none (plan-persist-battery) |
| -1802 | planned | saving | - | Save refused | - | planned | none (plan-persist-battery) |
| -1803 | planned | saving | - | Header checksum bad after a write | - | planned | none (plan-persist-battery) |
| -1804 | planned | saving | - | Restore found no valid slot | - | planned | none (plan-persist-battery) |
| -1805 | planned | saving | - | A restored file broke a daemon | - | planned | none (plan-persist-battery) |
| -1810 | planned | saving | - | Saved data ignored after 2 failed boots | - | planned | none (plan-persist-battery) |
| -1811 | planned | saving | - | Wrong slot used | - | planned | none (plan-persist-battery) |
| -1820 | planned | saving | - | Shader cache loaded under the wrong driver | - | planned | none (plan-persist-battery) |
| -1901 | planned | page flip | - | Frame copied before its fence | - | planned | none (plan-pageflip) |
| -1902 | planned | page flip | - | Slowest frames over 10 % worse | - | planned | none (plan-pageflip) |
| -1903 | planned | page flip | - | A frame held over 1 s | - | planned | none (plan-pageflip) |
| -1904 | planned | page flip | - | Display memory unit unreadable | - | planned | none (plan-pageflip) |
| -1905 | planned | page flip | - | -803 or -816 during a hold | - | planned | none (plan-pageflip) |
| -1910 | planned | page flip | - | Flip took over 50 ms | - | planned | none (plan-pageflip) |
| -1911 | planned | page flip | - | Flip machinery hung | - | planned | none (plan-pageflip) |
| -1912 | planned | page flip | - | Read-back mismatch | - | planned | none (plan-pageflip) |
| -1913 | planned | page flip | - | Fallback did not restore the copy | - | planned | none (plan-pageflip) |
| -1920 | planned | page flip | - | Display mapping refused | - | planned | none (plan-pageflip) |
| -1921 | planned | page flip | - | Display memory fault | - | planned | none (plan-pageflip) |
| -1922 | planned | page flip | - | See-through areas | - | planned | none (plan-pageflip) |
| -1923 | planned | page flip | - | Surface freed while on screen | - | planned | none (plan-pageflip) |

## Found while filling this in

- **Defined twice:** none.
- **Two meanings over time:** -861 (gr1a and gr1a2 also gave it when no frame was sent; that is -848 since gr1b). -803 grew in g8a boot 4,
  the -807 limits changed in g8a boot 3.
- **Two causes under one number, still open (owner decides):** -803, -807, -841 (did not hang / could not be armed), -844 (lost GPU / process
  exited), -860 (table refused / any other driver error).
- **Same event, two numbers:** presenter off = -802, or -845 in the GR test. Lost GPU = -810, or -844 in the GR test.
- **Codes the judge prints that no source defines:** none.
- **Were in no document:** -864, -865, -866, -867 (only named inside a range in PLAN-gpu-GR.md).
- **-840, -841, -844, -845:** PLAN-gpu-GR.md section 7 first planned slightly different meanings; no image used those. The meanings here count.
