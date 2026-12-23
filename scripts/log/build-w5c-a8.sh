#!/bin/bash
# W5c image A8 (stage w5c-a8; owner 2026-12-23): A7 + [w5r] default-route rows (65536) + the default-route fallback (131072) = 260087.
# The A7 supplicant (70cef011, ~/unixnu/gpu-addon-g8d2-w7) as A7.
# Read by unixnu_build.py milestone/boot-cmd only (inert here; build-w5c.sh checks the real one = G8d2's + webkit-lc).
BASE="amethyst-ca-env=1 sheng-crash-export=10 amethyst-exit-reason=1 amethyst-corpses=30 offline-mobile-graphics-load=1 offline-legacy=1 offline-legacy-register=1 sheng-gpu-power=22 sheng-aks-nopasscode=1 amethyst-home-once=5 sheng-smp=1 armcpu-spi-ipi=1 armcpu-self-ipi=1 sheng-fb-scan=0 sheng-fb-wc=1 amethyst-home-widget=3 amethyst-touch=1 sheng-touch-hid=1 amethyst-buttons=1 amethyst-stage=g8d2 amethyst-present=fifo amethyst-wifi=7 sheng-fb-gpu=1 sheng-vsync=60 amethyst-wifi-lc=$WIFI_LC amethyst-webkit-lc=$W5C_MODE amethyst-log-preflush=1 amethyst-rt-normal=1 amethyst-gpu-guards=0 sheng-gpu-addon=1 sheng-gpu-irq=0 amethyst-gpu-live=1 amethyst-gpu-level=6 amethyst-gpu-clients=8 amethyst-gpu-hold=300 vm_compressor=2 amethyst-rtc-offset=0000000000-0000000000 amethyst-epoch=0000000000"
exec env W5C_IMG=a8 bash ~/unixnu/verify-w5c/build-w5c.sh
